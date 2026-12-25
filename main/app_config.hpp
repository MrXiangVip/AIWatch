#pragma once

#include "sdkconfig.h"
#include <cstdint>

namespace aiwatch::config {
inline constexpr int DisplayWidth = CONFIG_AIWATCH_DISPLAY_WIDTH;
inline constexpr int DisplayHeight = CONFIG_AIWATCH_DISPLAY_HEIGHT;
inline constexpr std::uint32_t ScreenTimeoutMs = CONFIG_AIWATCH_SCREEN_TIMEOUT_MS;
inline constexpr std::uint32_t DimPercent = CONFIG_AIWATCH_BL_DIM_PERCENT;
inline constexpr const char* BackendUrl = CONFIG_AIWATCH_BACKEND_URL;
inline constexpr std::uint32_t RefreshPeriodMs = 5000;
} // namespace aiwatch::config
