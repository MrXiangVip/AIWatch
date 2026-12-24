#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Polls the development backend for QEMU/browser-injected virtual buttons.
 * Disabled in production builds via CONFIG_AIWATCH_INPUT_REMOTE_ENABLE. */
bool input_remote_start(void);

#ifdef __cplusplus
}
#endif
