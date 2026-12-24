#pragma once

#include <stdbool.h>

#include "input_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the single navigation consumer task. Call after watch_ui_init(). */
bool navigator_start(void);

/* Synchronously handles one event. Exposed for testing and future input drivers.
 * The LVGL lock must NOT be held by the caller. */
void navigator_handle_event(const input_event_t *event);

#ifdef __cplusplus
}
#endif
