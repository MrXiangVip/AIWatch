#pragma once
#include "framework/model/weather.hpp"

namespace aiwatch {
class WeatherClient final {
public:
    // Fetch /api/v1/weather/current from the configured backend origin.
    // Output changes only when the complete response passes validation.
    bool fetch(WeatherSnapshot& output);
};
} // namespace aiwatch
