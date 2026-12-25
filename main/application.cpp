#include "application.hpp"
#include "framework/ui/lvgl_lock.hpp"
#include "app_config.hpp"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/task.h"
namespace aiwatch {
void Application::start()
{
    auto err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    // UI callbacks can post as soon as they are registered.
    ESP_ERROR_CHECK(input_.init() ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(apps_.init() ? ESP_OK : ESP_ERR_INVALID_STATE);
    display_.init();
    {
        LvglLock guard{display_, 1000};
        ESP_ERROR_CHECK(guard ? ESP_OK : ESP_ERR_TIMEOUT);
        ESP_ERROR_CHECK(ui_.init() ? ESP_OK : ESP_ERR_NO_MEM);
    }
    ESP_ERROR_CHECK(navigator_.start() ? ESP_OK : ESP_ERR_NO_MEM);
    touch_.init();
    buttons_.init();
    network_.init();
    ESP_ERROR_CHECK(remote_.start() ? ESP_OK : ESP_ERR_NO_MEM);
    const auto result = xTaskCreate(refreshTaskEntry, "watch_refresh", 6144, this, 3, nullptr);
    ESP_ERROR_CHECK(result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_LOGI("aiwatch.app", "AIWatch firmware started, endpoint=%s", config::BackendUrl);
}

void Application::refreshTaskEntry(void* arg)
{
    static_cast<Application*>(arg)->refreshLoop();
}

void Application::refreshLoop()
{
    WatchState state = {
        "--:--",
        "Waiting for network",
        "offline",
        "Connect to the network to get your daily brief.",
        0,
        0,
        0,
        UnknownTemperature,
    };
    if (LvglLock guard{display_, 1000}; guard) {
        ui_.refreshState();
    }

    while (true) {
        if (!network_.waitUntilReady()) {
            vTaskDelay(pdMS_TO_TICKS(60000));
            continue;
        }
        bool connected = client_.fetch(state);
        if (LvglLock guard{display_, 100}; guard) {
            state_.publish(state, connected);
            ui_.refreshState();
            apps_.notifyStateChanged();
        }
        vTaskDelay(pdMS_TO_TICKS(config::RefreshPeriodMs));
    }
}
} // namespace aiwatch
