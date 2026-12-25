#pragma once
#include <type_traits>
#include "sdkconfig.h"
#include "framework/app/app_id.hpp"

namespace aiwatch {
enum class InputAction : std::uint8_t { Back, Home, Voice, AppOpen, AppCommand };
enum class InputPhase : std::uint8_t { Press, Release, Short, Long };
struct InputEvent {
    InputAction action{InputAction::Back};
    InputPhase phase{InputPhase::Short};
    AppId app_id{AppId::None};
    // A UTF-8 draft is at most 512 bytes plus the "draft:" prefix and NUL.
#if CONFIG_AIWATCH_MQCHAT_ENABLE
    char text[519]{};
#else
    char text[64]{};
#endif
};
static_assert(std::is_trivially_copyable_v<InputEvent>, "FreeRTOS queues copy event bytes");
} // namespace aiwatch
