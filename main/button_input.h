#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Polls configured physical buttons and posts press/short/long/release events.
 * Unconfigured GPIOs (-1) are skipped; returns true when no button exists. */
bool button_input_init(void);

#ifdef __cplusplus
}
#endif
