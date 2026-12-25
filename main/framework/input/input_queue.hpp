#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "framework/input/input_event.hpp"

namespace aiwatch {
// Lives with Application for the lifetime of all producer/consumer tasks.
class InputQueue final {
public:
    InputQueue() = default;
    InputQueue(const InputQueue&) = delete;
    InputQueue& operator=(const InputQueue&) = delete;
    bool init();
    bool post(InputAction action, InputPhase phase, AppId app_id);
    bool post(const InputEvent& event);
    bool postFromIsr(InputAction action, InputPhase phase, AppId app_id,
                     BaseType_t* higher_priority_woken);
    bool receive(InputEvent* event, TickType_t timeout);
private:
    QueueHandle_t queue_{};
};
} // namespace aiwatch
