#include "network/network_manager.hpp"
#include "app_config.hpp"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_eth_netif_glue.h"
#include "esp_log.h"
#include "esp_netif_defaults.h"
#include "esp_wifi.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace aiwatch {
namespace {
constexpr EventBits_t WIFI_READY_BIT = BIT0;
constexpr EventBits_t ETH_READY_BIT = BIT1;
constexpr const char* TAG = "aiwatch.app";
}
EventBits_t NetworkManager::readyMask()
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

int NetworkManager::uplinkPriority(EventBits_t ready_bit)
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

esp_netif_t *NetworkManager::uplinkNetif(EventBits_t ready_bit)
{
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (ready_bit == WIFI_READY_BIT) {
        return wifi_netif_;
    }
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (ready_bit == ETH_READY_BIT) {
        return eth_netif_;
    }
#endif
    return nullptr;
}

const char *NetworkManager::uplinkName(EventBits_t ready_bit)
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
void NetworkManager::updateDefaultUplink()
{
    EventBits_t ready = xEventGroupGetBits(events_);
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
        int priority = uplinkPriority(bit);
        if (priority > best_priority) {
            best_priority = priority;
            best_bit = bit;
        }
    }

    if (best_bit == 0) {
        return;
    }

    esp_netif_t *target = uplinkNetif(best_bit);
    if (target == nullptr || target == default_netif_) {
        return;
    }

    esp_err_t err = esp_netif_set_default_netif(target);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "failed to select %s as default netif: %s",
                 uplinkName(best_bit), esp_err_to_name(err));
        return;
    }

    default_netif_ = target;
    ESP_LOGI(TAG, "Default uplink: %s (priority %d)",
             uplinkName(best_bit), best_priority);
}

void NetworkManager::eventHandler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data)
{
    static_cast<NetworkManager*>(arg)->handleEvent(event_base, event_id, event_data);
}

void NetworkManager::handleEvent(esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    (void)event_base;
    (void)event_id;
    (void)event_data;

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (event_base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_START) {
            esp_wifi_connect();
        } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            xEventGroupClearBits(events_, WIFI_READY_BIT);
            updateDefaultUplink();
            ESP_LOGW(TAG, "Wi-Fi disconnected, retrying");
            esp_wifi_connect();
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        xEventGroupSetBits(events_, WIFI_READY_BIT);
        ESP_LOGI(TAG, "Wi-Fi ready, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        updateDefaultUplink();
        return;
    }
#endif // CONFIG_AIWATCH_NET_WIFI_ENABLE

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    if (event_base == ETH_EVENT && event_id == ETHERNET_EVENT_DISCONNECTED) {
        xEventGroupClearBits(events_, ETH_READY_BIT);
        updateDefaultUplink();
        ESP_LOGW(TAG, "Ethernet link down");
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_ETH_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        xEventGroupSetBits(events_, ETH_READY_BIT);
        ESP_LOGI(TAG, "Ethernet ready, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        updateDefaultUplink();
    }
#endif // QEMU Ethernet
}

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
void NetworkManager::initWifi()
{
    wifi_netif_ = esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &eventHandler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               &eventHandler, this));
    wifi_config_t wifi_config {};
    snprintf(reinterpret_cast<char*>(wifi_config.sta.ssid), sizeof(wifi_config.sta.ssid), "%s",
             CONFIG_AIWATCH_WIFI_SSID);
    snprintf(reinterpret_cast<char*>(wifi_config.sta.password), sizeof(wifi_config.sta.password), "%s",
             CONFIG_AIWATCH_WIFI_PASSWORD);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
}
#endif // CONFIG_AIWATCH_NET_WIFI_ENABLE

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
void NetworkManager::initEthernet()
{
    // QEMU user-mode networking provides DHCP and reaches the host via
    // 10.0.2.2; the emulated PHY is a DP83848-compatible IEEE 802.3 device.
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    eth_netif_ = esp_netif_new(&netif_cfg);
    configASSERT(eth_netif_ != nullptr);

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mac_config);
    configASSERT(mac != nullptr);

    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.reset_gpio_num = -1;  // no physical reset line in QEMU
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_config);
    configASSERT(phy != nullptr);

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = nullptr;
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_config, &eth_handle));

    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(eth_handle);
    configASSERT(glue != nullptr);
    ESP_ERROR_CHECK(esp_netif_attach(eth_netif_, glue));

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP,
                                               &eventHandler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT,
                                               ETHERNET_EVENT_DISCONNECTED,
                                               &eventHandler, this));
    ESP_ERROR_CHECK(esp_eth_start(eth_handle));
    ESP_LOGI(TAG, "QEMU open_eth started, waiting for DHCP");
}
#endif

void NetworkManager::init()
{
    // The event group and lwIP/netif stack exist regardless of which uplinks
    // are enabled, so the refresh task can wait on their IP-ready bits safely.
    events_ = xEventGroupCreate();
    if (events_ == nullptr) {
        ESP_LOGE(TAG, "failed to create network event group");
        abort();
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    if (strlen(CONFIG_AIWATCH_WIFI_SSID) > 0) {
        initWifi();
    } else {
        ESP_LOGW(TAG, "AIWATCH_WIFI_SSID is empty; Wi-Fi uplink is not started");
    }
#endif

#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE
  #if CONFIG_ETH_USE_OPENETH
    initEthernet();
  #else
    ESP_LOGE(TAG, "QEMU Ethernet enabled but CONFIG_ETH_USE_OPENETH is disabled");
  #endif
#endif

#if !CONFIG_AIWATCH_NET_WIFI_ENABLE && \
    !(CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH)
    ESP_LOGW(TAG, "No usable network uplink enabled; HTTP refresh will remain offline");
#endif
}
bool NetworkManager::waitUntilReady(TickType_t timeout)
{
    const auto mask = readyMask();
    if (!mask) return false;
    return (xEventGroupWaitBits(events_, mask, pdFALSE, pdFALSE, timeout) & mask) != 0;
}
} // namespace aiwatch
