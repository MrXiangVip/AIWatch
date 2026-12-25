#include "application.hpp"
#include "framework/ui/lvgl_lock.hpp"
#include "app_config.hpp"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/task.h"
#include <cstring>
#if CONFIG_AIWATCH_MQCHAT_PROBE
namespace aiwatch::mqchat { void startProbe(Session& session, InputQueue& input); }
#endif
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
#if CONFIG_AIWATCH_MQCHAT_PROBE
    mqchat::startProbe(mqchat_, input_);
#elif CONFIG_AIWATCH_MQCHAT_ENABLE
    ESP_ERROR_CHECK(mqchat_.start() ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    ESP_ERROR_CHECK(remote_.start() ? ESP_OK : ESP_ERR_NO_MEM);
    const auto result = xTaskCreate(refreshTaskEntry, "watch_refresh", 6144, this, 3, nullptr);
    ESP_ERROR_CHECK(result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(locationTaskEntry, "city_location", 6144, this, 2, nullptr)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_LOGI("aiwatch.app", "AIWatch firmware started, endpoint=%s", config::BackendUrl);
}

void Application::refreshTaskEntry(void* arg)
{
    static_cast<Application*>(arg)->refreshLoop();
}

void Application::locationTaskEntry(void* arg)
{
    static_cast<Application*>(arg)->locationLoop();
}

void Application::locationLoop()
{
    LocationSnapshot previous{};
    bool reported = false;
    WeatherSnapshot previous_weather{};
    bool weather_reported = false;
    while (true) {
        if (!network_.waitUntilReady(pdMS_TO_TICKS(1000))) {
            {
                LvglLock guard{display_, DisplayControl::WaitForever};
                location_.markFailed();
                weather_state_.markFailed();
                ui_.refreshState();
                apps_.notifyStateChanged();
            }
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        LocationSnapshot next{};
        const bool ok = location_client_.fetch(next);
        WeatherSnapshot next_weather{};
        const bool weather_ok = weather_client_.fetch(next_weather);
        LocationSnapshot published{};
        WeatherSnapshot published_weather{};
        {
            LvglLock guard{display_, DisplayControl::WaitForever};
            if (ok) location_.publish(next);
            else location_.markFailed();
            published = location_.snapshot();
            if (weather_ok) weather_state_.publish(next_weather);
            else weather_state_.markFailed();
            published_weather = weather_state_.snapshot();
            ui_.refreshState();
            apps_.notifyStateChanged();
        }
        if (!reported || previous.status != published.status || std::strcmp(previous.city, published.city)) {
            ESP_LOGI("aiwatch.location", "status=%u city=%s",
                static_cast<unsigned>(published.status), published.has_data ? published.city : "--");
            previous = published;
            reported = true;
        }
        if (!weather_reported || previous_weather.status != published_weather.status ||
            std::strcmp(previous_weather.city, published_weather.city) ||
            std::strcmp(previous_weather.observed_at, published_weather.observed_at) ||
            previous_weather.has_humidity != published_weather.has_humidity ||
            previous_weather.has_feels_like != published_weather.has_feels_like ||
            previous_weather.has_wind != published_weather.has_wind ||
            previous_weather.humidity_pct != published_weather.humidity_pct ||
            previous_weather.feels_like_c != published_weather.feels_like_c ||
            previous_weather.wind_speed_ms != published_weather.wind_speed_ms) {
            ESP_LOGI("aiwatch.weather", "status=%u city=%s temperature=%.1f extras=%u%u%u humidity=%.0f feels_like=%.1f wind=%.1f",
                static_cast<unsigned>(published_weather.status),
                published_weather.has_data ? published_weather.city : "--",
                static_cast<double>(published_weather.temperature_c),
                static_cast<unsigned>(published_weather.has_humidity),
                static_cast<unsigned>(published_weather.has_feels_like),
                static_cast<unsigned>(published_weather.has_wind),
                static_cast<double>(published_weather.humidity_pct),
                static_cast<double>(published_weather.feels_like_c),
                static_cast<double>(published_weather.wind_speed_ms));
            previous_weather = published_weather;
            weather_reported = true;
        }
        // Poll pending background lookup promptly; otherwise keep traffic low.
        const bool pending_weather = weather_ok && (next_weather.status == WeatherStatus::Locating ||
                                                    next_weather.status == WeatherStatus::Loading);
        const auto delay_ms = (ok && next.status == LocationStatus::Locating) || pending_weather ? 5000 : 60000;
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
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
