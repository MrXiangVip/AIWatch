#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initializes the configured I2C capacitive touch controller and registers an
 * LVGL pointer device. Missing pins/hardware are non-fatal. */
bool touch_input_init(void);

#ifdef __cplusplus
}
#endif
