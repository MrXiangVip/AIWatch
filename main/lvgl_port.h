#pragma once

#include <stdbool.h>

void lvgl_port_init(void);
bool lvgl_port_lock(unsigned int timeout_ms);
void lvgl_port_unlock(void);

/* Reset the inactivity timer; restore full brightness if currently dimmed. */
void lvgl_port_notify_user_activity(void);

/* Force dim/normal backlight state. On real hardware this uses LEDC PWM; in
 * QEMU it shows/hides a dark overlay because there is no backlight model. */
void lvgl_port_set_dimmed(bool dimmed);
bool lvgl_port_is_dimmed(void);
