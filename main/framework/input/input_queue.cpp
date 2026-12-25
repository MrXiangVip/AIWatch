#include "framework/input/input_queue.hpp"
#include "esp_log.h"

namespace aiwatch {

static const char *TAG = "aiwatch.input";

bool InputQueue::init()
{
    if (queue_ != nullptr) {
        return true;
    }

    queue_ = xQueueCreate(16, sizeof(InputEvent));
    if (queue_ == nullptr) {
        ESP_LOGE(TAG, "failed to create input event queue");
        return false;
    }
    return true;
}

bool InputQueue::post(InputAction action, InputPhase phase, AppId app_id)
{
    if (queue_ == nullptr) {
        return false;
    }

    InputEvent event{};
    event.action = action;
    event.phase = phase;
    event.app_id = app_id;
    return xQueueSend(queue_, &event, 0) == pdTRUE;
}

bool InputQueue::post(const InputEvent& event)
{
    return queue_ && xQueueSend(queue_, &event, 0) == pdTRUE;
}

bool InputQueue::postFromIsr(InputAction action, InputPhase phase,
                                 AppId app_id, BaseType_t *higher_priority_woken)
{
    if (queue_ == nullptr) {
        return false;
    }

    InputEvent event{};
    event.action = action;
    event.phase = phase;
    event.app_id = app_id;
    return xQueueSendFromISR(queue_, &event, higher_priority_woken) == pdTRUE;
}

bool InputQueue::receive(InputEvent *event, TickType_t timeout)
{
    if (event == nullptr || queue_ == nullptr) {
        return false;
    }
    return xQueueReceive(queue_, event, timeout) == pdTRUE;
}

} // namespace aiwatch
