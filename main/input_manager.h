#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    INPUT_ACTION_BACK = 0,
    INPUT_ACTION_HOME,
    INPUT_ACTION_VOICE,
    INPUT_ACTION_APP_OPEN,
} input_action_t;

typedef enum {
    INPUT_PHASE_PRESS = 0,
    INPUT_PHASE_RELEASE,
    INPUT_PHASE_SHORT,
    INPUT_PHASE_LONG,
} input_phase_t;

/* Stable application ids carried by APP_OPEN events. They intentionally match
 * watch_app_id_t in watch_ui.h; kept as uint8_t here to avoid a UI dependency. */
typedef enum {
    INPUT_APP_NONE = 0,
    INPUT_APP_HEART = 1,
    INPUT_APP_STEPS = 2,
    INPUT_APP_WEATHER = 3,
    INPUT_APP_SETTINGS = 4,
} input_app_id_t;

typedef struct {
    input_action_t action;
    input_phase_t phase;
    uint8_t app_id;
} input_event_t;

/* Creates the singleton input queue. Safe to call once at startup. */
bool input_manager_init(void);

/* Thread/ISR-safe post. From an ISR use input_manager_post_from_isr(). */
bool input_manager_post(input_action_t action, input_phase_t phase, uint8_t app_id);
bool input_manager_post_from_isr(input_action_t action, input_phase_t phase,
                                 uint8_t app_id, BaseType_t *higher_priority_woken);

/* Blocks until an event is available or ticks elapse. */
bool input_manager_receive(input_event_t *event, TickType_t timeout);

#ifdef __cplusplus
}
#endif
