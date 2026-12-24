#pragma once

#include <stdbool.h>

void lvgl_port_init(void);
bool lvgl_port_lock(unsigned int timeout_ms);
void lvgl_port_unlock(void);
