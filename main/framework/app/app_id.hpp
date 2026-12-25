#pragma once
#include <cstdint>

namespace aiwatch {
// Stable protocol identities; never derive a list position from these values.
enum class AppId : std::uint8_t { None = 0, Heart = 1, Steps = 2, Weather = 3, Settings = 4, MqChat = 5 };
} // namespace aiwatch
