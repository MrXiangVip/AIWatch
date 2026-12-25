#pragma once
#include <array>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "framework/input/input_queue.hpp"
namespace aiwatch {
class ButtonInput final {
public:
    explicit ButtonInput(InputQueue& input) : input_(input) {}
    ButtonInput(const ButtonInput&) = delete;
    ButtonInput& operator=(const ButtonInput&) = delete;
    bool init();
private:
#if CONFIG_AIWATCH_BUTTON_ENABLE
    struct ButtonState {
        InputAction action{InputAction::Back};
        int gpio{-1};
        bool is_voice{};
        int last_raw_level{};
        int stable_level{};
        TickType_t last_change_tick{};
        TickType_t press_start_tick{};
        bool pressed{};
        bool long_sent{};
    };
    static bool levelIsPressed(int level);
    static void taskEntry(void* arg);
    bool configureButton(ButtonState*, InputAction, int gpio, bool is_voice);
    std::array<ButtonState, 3> buttons_{};
#endif
    InputQueue& input_;
};
} // namespace aiwatch
