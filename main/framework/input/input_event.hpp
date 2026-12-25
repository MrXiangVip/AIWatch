#pragma once
#include <type_traits>
#include "framework/app/app_id.hpp"

namespace aiwatch {
enum class InputAction : std::uint8_t { Back, Home, Voice, AppOpen };
enum class InputPhase : std::uint8_t { Press, Release, Short, Long };
struct InputEvent {
    InputAction action{InputAction::Back};
    InputPhase phase{InputPhase::Short};
    AppId app_id{AppId::None};
};
static_assert(std::is_trivially_copyable_v<InputEvent>, "FreeRTOS queues copy event bytes");
} // namespace aiwatch
