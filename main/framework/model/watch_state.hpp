#pragma once
#include <cstdint>
#include <limits>

namespace aiwatch {
inline constexpr std::int8_t UnknownTemperature = std::numeric_limits<std::int8_t>::min();


struct WatchState {
    char time[6]{};
    char date[20]{};
    char weather[40]{};
    char ai_message[128]{};
    std::uint32_t steps{};
    std::uint8_t heart_rate{};
    std::uint8_t battery{};
    std::int8_t temperature_c{UnknownTemperature};
};
} // namespace aiwatch
