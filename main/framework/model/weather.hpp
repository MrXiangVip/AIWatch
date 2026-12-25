#pragma once
#include <cstdint>

namespace aiwatch {
enum class WeatherStatus : std::uint8_t { Locating, Loading, Ready, Failed, Stale };
struct WeatherSnapshot {
    char city[64]{};
    char condition[24]{};
    char observed_at[20]{}; // Provider's location-local weather time, not fetch time.
    char forecast_date[12]{};
    char timezone[64]{};
    char updated_at[32]{}; // Backend's last successful fetch, UTC.
    float temperature_c{};
    float low_c{};
    float high_c{};
    float humidity_pct{};
    float feels_like_c{};
    float wind_speed_ms{};
    // Optional metrics are independently valid; zero is a legitimate value.
    bool has_humidity{};
    bool has_feels_like{};
    bool has_wind{};
    WeatherStatus status{WeatherStatus::Locating};
    bool has_data{};
};
} // namespace aiwatch
