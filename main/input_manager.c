#include "input_manager.h"

#include "esp_log.h"

static const char *TAG = "aiwatch.input";
static QueueHandle_t s_input_queue;

bool input_manager_init(void)
{
    if (s_input_queue != NULL) {
        return true;
    }

    s_input_queue = xQueueCreate(16, sizeof(input_event_t));
    if (s_input_queue == NULL) {
        ESP_LOGE(TAG, "failed to create input event queue");
        return false;
    }
    return true;
}

bool input_manager_post(input_action_t action, input_phase_t phase, uint8_t app_id)
{
    if (s_input_queue == NULL) {
        return false;
    }

    input_event_t event = {
        .action = action,
        .phase = phase,
        .app_id = app_id,
    };
    return xQueueSend(s_input_queue, &event, 0) == pdTRUE;
}

bool input_manager_post_from_isr(input_action_t action, input_phase_t phase,
                                 uint8_t app_id, BaseType_t *higher_priority_woken)
{
    if (s_input_queue == NULL) {
        return false;
    }

    input_event_t event = {
        .action = action,
        .phase = phase,
        .app_id = app_id,
    };
    return xQueueSendFromISR(s_input_queue, &event, higher_priority_woken) == pdTRUE;
}

bool input_manager_receive(input_event_t *event, TickType_t timeout)
{
    if (event == NULL || s_input_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_input_queue, event, timeout) == pdTRUE;
}
