#pragma once
#include "framework/app/app.hpp"
#include "framework/services/weather_service.hpp"

namespace aiwatch {
class WeatherApp final : public App {
public:
    explicit WeatherApp(const WeatherService& weather) : weather_(weather) {}
    bool create(lv_obj_t* parent) override;
    void onEnter() override;
    void onExit() override {}
    void onStateChanged(const WatchSnapshot& snapshot) override;
    void destroy() override { body_ = nullptr; city_ = nullptr; }
private:
    void refreshWeather();
    const WeatherService& weather_;
    lv_obj_t* body_{};
    lv_obj_t* city_{};
};
} // namespace aiwatch
