#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_eth_netif_glue.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_defaults.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "app_config.h"
#include "button_input.h"
#include "input_manager.h"
#include "input_remote.h"
#include "lvgl_port.h"
#include "navigator.h"
#include "touch_input.h"
#include "watch_ui.h"

static const char *TAG = "aiwatch.app";

#define WIFI_READY_BIT BIT0
#define ETH_READY_BIT  BIT1

static EventGroupHandle_t s_net_events;
static esp_netif_t *s_wifi_netif;
static esp_netif_t *s_eth_netif;
static esp_netif_t *s_default_netif;

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} http_response_t;

static esp_err_t http_event_handler(esp_http_client_event_t *event)
{
    http_response_t *response = (http_response_t *)event->user_data;
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0 && response != NULL) {
        size_t required = response->length + (size_t)event->data_len + 1;
        if (required > response->capacity) {
            size_t next_capacity = response->capacity == 0 ? 512 : response->capacity * 2;
            while (next_capacity < required) {
                next_capacity *= 2;
            }
            char *next = realloc(response->data, next_capacity);
            if (next == NULL) {
                return ESP_ERR_NO_MEM;
            }
            response->data = next;
            response->capacity = next_capacity;
        }
        memcpy(response->data + response->length, event->data, (size_t)event->data_len);
        response->length += (size_t)event->data_len;
        response->data[response->length] = '\0';
    }
    return ESP_OK;
}

static bool json_string(cJSON *object, const char *name, char *out, size_t out_size)
{
    cJSON *value = cJSON_GetObjectItemCaseSensitive(object, name);
    if (!cJSON_IsString(value) || value->valuestring == NULL) {
        return false;
    }
    snprintf(out, out_size, "%s", value->valuestring);
    return true;
}

static bool parse_watch_state(const char *payload, watch_state_t *state)
{
    cJSON *root = cJSON_Parse(payload);
    if (root == NULL) {
        return false;
    }
    cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsObject(data)) {
        data = root;
    }
    cJSON *steps = cJSON_GetObjectItemCaseSensitive(data, "steps");
    cJSON *heart = cJSON_GetObjectItemCaseSensitive(data, "heart_rate");
    cJSON *battery = cJSON_GetObjectItemCaseSensitive(data, "battery");
    cJSON *temperature = cJSON_GetObjectItemCaseSensitive(data, "temperature_c");
    bool valid = cJSON_IsNumber(steps) && cJSON_IsNumber(heart) &&
                 cJSON_IsNumber(battery) && cJSON_IsNumber(temperature);
    if (valid) {
        state->steps = (uint32_t)steps->valuedouble;
        state->heart_rate = (uint8_t)heart->valuedouble;
        state->battery = (uint8_t)battery->valuedouble;
        state->temperature_c = (int8_t)temperature->valuedouble;
        json_string(data, "time", state->time, sizeof(state->time));
        json_string(data, "date", state->date, sizeof(state->date));
        json_string(data, "weather", state->weather, sizeof(state->weather));
        json_string(data, "ai_message", state->ai_message, sizeof(state->ai_message));
    }
    cJSON_Delete(root);
    return valid;
}

static bool fetch_state(watch_state_t *state)
{
    http_response_t response = {0};
    esp_http_client_config_t config = {
        .url = AIWATCH_BACKEND_URL,
        .event_handler = http_event_handler,
        .user_data = &response,
        .timeout_ms = 3000,
        .disable_auto_redirect = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return false;
    }
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    bool ok = err == ESP_OK && status >= 200 && status < 300 &&
              response.data != NULL && parse_watch_state(response.data, state);
    if (!ok) {
        ESP_LOGW(TAG, "state refresh failed: %s (HTTP %d)", esp_err_to_name(err), status);
    }
    esp_http_client_cleanup(client);
    free(response.data);
    return ok;
}

static EventBits_t net_ready_mask(void)
{
    EventBits_t mask = 0;
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    mask |= WIFI_READY_BIT;
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    mask |= ETH_READY_BIT;
#endif
    return mask;
}

static int net_uplink_priority(EventBits_t ready_bit)
{
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (ready_bit == WIFI_READY_BIT) {
        return CONFIG_AIWATCH_NET_WIFI_PRIORITY;
    }
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (ready_bit == ETH_READY_BIT) {
        return CONFIG_AIWATCH_NET_ETH_PRIORITY;
    }
#endif
    return -1;
}

static esp_netif_t *net_uplink_netif(EventBits_t ready_bit)
{
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (ready_bit == WIFI_READY_BIT) {
        return s_wifi_netif;
    }
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (ready_bit == ETH_READY_BIT) {
        return s_eth_netif;
    }
#endif
    return NULL;
}

static const char *net_uplink_name(EventBits_t ready_bit)
{
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (ready_bit == WIFI_READY_BIT) {
        return "Wi-Fi";
    }
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (ready_bit == ETH_READY_BIT) {
        return "Ethernet";
    }
#endif
    return "unknown";
}

// Pick the highest-priority uplink that currently has an IP address. This is
// called from IP/link events, so fail softly and leave the previous default
// netif untouched if the stack rejects the switch.
static void net_update_default_uplink(void)
{
    EventBits_t ready = xEventGroupGetBits(s_net_events);
    const EventBits_t candidates[] = {
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
        WIFI_READY_BIT,
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
        ETH_READY_BIT,
#endif
        0,
    };

    EventBits_t best_bit = 0;
    int best_priority = -1;
    for (size_t i = 0; candidates[i] != 0; ++i) {
        EventBits_t bit = candidates[i];
        if ((ready & bit) == 0) {
            continue;
        }
        int priority = net_uplink_priority(bit);
        if (priority > best_priority) {
            best_priority = priority;
            best_bit = bit;
        }
    }

    if (best_bit == 0) {
        return;
    }

    esp_netif_t *target = net_uplink_netif(best_bit);
    if (target == NULL || target == s_default_netif) {
        return;
    }

    esp_err_t err = esp_netif_set_default_netif(target);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "failed to select %s as default netif: %s",
                 net_uplink_name(best_bit), esp_err_to_name(err));
        return;
    }

    s_default_netif = target;
    ESP_LOGI(TAG, "Default uplink: %s (priority %d)",
             net_uplink_name(best_bit), best_priority);
}

static void net_event_handler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_id;
    (void)event_data;

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (event_base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_START) {
            esp_wifi_connect();
        } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            xEventGroupClearBits(s_net_events, WIFI_READY_BIT);
            net_update_default_uplink();
            ESP_LOGW(TAG, "Wi-Fi disconnected, retrying");
            esp_wifi_connect();
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        xEventGroupSetBits(s_net_events, WIFI_READY_BIT);
        ESP_LOGI(TAG, "Wi-Fi ready, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        net_update_default_uplink();
        return;
    }
#endif // CONFIG_AIWATCH_NET_WIFI_ENABLE

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (event_base == ETH_EVENT && event_id == ETHERNET_EVENT_DISCONNECTED) {
        xEventGroupClearBits(s_net_events, ETH_READY_BIT);
        net_update_default_uplink();
        ESP_LOGW(TAG, "Ethernet link down");
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_ETH_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        xEventGroupSetBits(s_net_events, ETH_READY_BIT);
        ESP_LOGI(TAG, "Ethernet ready, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        net_update_default_uplink();
    }
#endif // QEMU Ethernet
}

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
static void wifi_init(void)
{
    s_wifi_netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &net_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               &net_event_handler, NULL));
    wifi_config_t wifi_config = {0};
    snprintf((char *)wifi_config.sta.ssid, sizeof(wifi_config.sta.ssid), "%s",
             CONFIG_AIWATCH_WIFI_SSID);
    snprintf((char *)wifi_config.sta.password, sizeof(wifi_config.sta.password), "%s",
             CONFIG_AIWATCH_WIFI_PASSWORD);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
}
#endif // CONFIG_AIWATCH_NET_WIFI_ENABLE

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
static void eth_qemu_init(void)
{
    // QEMU user-mode networking provides DHCP and reaches the host via
    // 10.0.2.2; the emulated PHY is a DP83848-compatible IEEE 802.3 device.
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    s_eth_netif = esp_netif_new(&netif_cfg);
    configASSERT(s_eth_netif != NULL);

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mac_config);
    configASSERT(mac != NULL);

    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.reset_gpio_num = -1;  // no physical reset line in QEMU
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_config);
    configASSERT(phy != NULL);

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_config, &eth_handle));

    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(eth_handle);
    configASSERT(glue != NULL);
    ESP_ERROR_CHECK(esp_netif_attach(s_eth_netif, glue));

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP,
                                               &net_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT,
                                               ETHERNET_EVENT_DISCONNECTED,
                                               &net_event_handler, NULL));
    ESP_ERROR_CHECK(esp_eth_start(eth_handle));
    ESP_LOGI(TAG, "QEMU open_eth started, waiting for DHCP");
}
#endif

static void watch_refresh_task(void *arg)
{
    (void)arg;
    watch_state_t state = {
        .time = "--:--",
        .date = "Waiting for network",
        .weather = "offline",
        .ai_message = "Connect to the network to get your daily brief.",
        .steps = 0,
        .heart_rate = 0,
        .battery = 0,
        .temperature_c = WATCH_TEMP_UNKNOWN,
    };
    if (lvgl_port_lock(1000)) {
        watch_ui_set_connection(false);
        watch_ui_set_state(&state);
        lvgl_port_unlock();
    }

    EventBits_t ready_mask = net_ready_mask();
    if (ready_mask == 0) {
        ESP_LOGW(TAG, "No network uplink enabled; staying offline");
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(60000));
        }
    }

    while (true) {
        // Wait for any enabled uplink to obtain an IP. Event bits are not
        // cleared here: they represent current link state and are cleared by
        // disconnect events, so a still-connected second uplink keeps working.
        xEventGroupWaitBits(s_net_events, ready_mask,
                            pdFALSE, pdFALSE, portMAX_DELAY);
        bool connected = fetch_state(&state);
        if (lvgl_port_lock(100)) {
            watch_ui_set_connection(connected);
            if (connected) {
                watch_ui_set_state(&state);
            }
            lvgl_port_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(AIWATCH_REFRESH_PERIOD_MS));
    }
}

void app_main(void)
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    lvgl_port_init();
    if (lvgl_port_lock(1000)) {
        watch_ui_init();
        lvgl_port_unlock();
    }

    if (!input_manager_init() || !navigator_start()) {
        ESP_LOGE(TAG, "input/navigation initialization failed");
    }
    touch_input_init();
    button_input_init();

    // The event group and lwIP/netif stack exist regardless of which uplinks
    // are enabled, so the refresh task can wait on their IP-ready bits safely.
    s_net_events = xEventGroupCreate();
    if (s_net_events == NULL) {
        ESP_LOGE(TAG, "failed to create network event group");
        abort();
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (strlen(CONFIG_AIWATCH_WIFI_SSID) > 0) {
        wifi_init();
    } else {
        ESP_LOGW(TAG, "AIWATCH_WIFI_SSID is empty; Wi-Fi uplink is not started");
    }
#endif

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE
  #if CONFIG_ETH_USE_OPENETH
    eth_qemu_init();
  #else
    ESP_LOGE(TAG, "QEMU Ethernet enabled but CONFIG_ETH_USE_OPENETH is disabled");
  #endif
#endif

#if !CONFIG_AIWATCH_NET_WIFI_ENABLE && \
    !(CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH)
    ESP_LOGW(TAG, "No usable network uplink enabled; HTTP refresh will remain offline");
#endif

    input_remote_start();
    xTaskCreate(watch_refresh_task, "watch_refresh", 6144, NULL, 3, NULL);
    ESP_LOGI(TAG, "AIWatch firmware started, endpoint=%s", AIWATCH_BACKEND_URL);
}
