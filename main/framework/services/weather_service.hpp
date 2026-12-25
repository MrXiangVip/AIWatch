#pragma once
#include "framework/model/weather.hpp"

namespace aiwatch {
// UI-domain cache: every access requires the display's LVGL lock.
class WeatherService final {
public:
    const WeatherSnapshot& snapshot() const { return snapshot_; }
    // A valid backend response is authoritative, including a new city's pending state.
    void publish(const WeatherSnapshot& next) { snapshot_ = next; }
    void markFailed();
private:
    WeatherSnapshot snapshot_{};
};
} // namespace aiwatch
