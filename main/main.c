#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "app_config.h"
#include "lvgl_port.h"
#include "watch_ui.h"

static const char *TAG = "aiwatch.app";
static EventGroupHandle_t s_wifi_events;
static const int WIFI_READY_BIT = BIT0;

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

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, WIFI_READY_BIT);
        esp_wifi_connect();
        ESP_LOGI(TAG, "Wi-Fi disconnected, retrying");
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi ready, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_wifi_events, WIFI_READY_BIT);
    }
}

static void wifi_init(void)
{
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               &wifi_event_handler, NULL));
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

static void watch_refresh_task(void *arg)
{
    (void)arg;
    watch_state_t state = {
        .time = "--:--",
        .date = "Waiting for Wi-Fi",
        .weather = "offline",
        .ai_message = "Connect Wi-Fi to get your daily brief.",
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

    while (true) {
        // Do not touch DNS/HTTP until the station has an IP address. With no
        // Wi-Fi (e.g. the QEMU virtual board) this blocks forever and leaves
        // the UI on its offline screen instead of driving lwIP into an assert.
        xEventGroupWaitBits(s_wifi_events, WIFI_READY_BIT,
                            pdFALSE, pdTRUE, portMAX_DELAY);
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

    // The event group and lwIP/netif stack exist even when Wi-Fi is not
    // configured, so the refresh task can wait on WIFI_READY_BIT safely.
    s_wifi_events = xEventGroupCreate();
    if (s_wifi_events == NULL) {
        ESP_LOGE(TAG, "failed to create Wi-Fi event group");
        abort();
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    if (strlen(CONFIG_AIWATCH_WIFI_SSID) > 0) {
        wifi_init();
    } else {
        ESP_LOGW(TAG, "AIWATCH_WIFI_SSID is empty; HTTP refresh will remain offline");
    }
    xTaskCreate(watch_refresh_task, "watch_refresh", 6144, NULL, 3, NULL);
    ESP_LOGI(TAG, "AIWatch firmware started, endpoint=%s", AIWATCH_BACKEND_URL);
}
