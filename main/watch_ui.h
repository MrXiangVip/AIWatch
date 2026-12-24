#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Sentinel for watch_state_t.temperature_c when no reading is available. */
#define WATCH_TEMP_UNKNOWN INT8_MIN

typedef struct {
    char time[6];
    char date[20];
    char weather[40];
    char ai_message[128];
    uint32_t steps;
    uint8_t heart_rate;
    uint8_t battery;
    int8_t temperature_c;
} watch_state_t;

void watch_ui_init(void);
void watch_ui_set_state(const watch_state_t *state);
void watch_ui_set_connection(bool connected);
