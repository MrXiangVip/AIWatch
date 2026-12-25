#pragma once
#include "sdkconfig.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
namespace aiwatch {
class NetworkManager final {
public:
    NetworkManager() = default;
    NetworkManager(const NetworkManager&) = delete;
    NetworkManager& operator=(const NetworkManager&) = delete;
    void init();
    bool waitUntilReady(TickType_t timeout = portMAX_DELAY);
private:
    static void eventHandler(void*, esp_event_base_t, int32_t, void*);
    void handleEvent(esp_event_base_t, int32_t, void*);
    EventBits_t readyMask();
    int uplinkPriority(EventBits_t ready_bit);
    esp_netif_t* uplinkNetif(EventBits_t ready_bit);
    const char* uplinkName(EventBits_t ready_bit);
    void updateDefaultUplink();
#if CONFIG_AIWATCH_NET_WIFI_ENABLE
    void initWifi();
#endif
#if CONFIG_AIWATCH_NET_ETH_QEMU_ENABLE && CONFIG_ETH_USE_OPENETH
    void initEthernet();
#endif
    EventGroupHandle_t events_{};
    esp_netif_t* wifi_netif_{};
    esp_netif_t* eth_netif_{};
    esp_netif_t* default_netif_{};
};
} // namespace aiwatch
