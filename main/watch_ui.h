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

typedef enum {
    WATCH_APP_NONE = 0,
    WATCH_APP_HEART = 1,
    WATCH_APP_STEPS = 2,
    WATCH_APP_WEATHER = 3,
    WATCH_APP_SETTINGS = 4,
} watch_app_id_t;

void watch_ui_init(void);
void watch_ui_set_state(const watch_state_t *state);
void watch_ui_set_connection(bool connected);

/* Page navigation. Every function must be called while holding the LVGL lock. */
void watch_ui_show_watch(void);
void watch_ui_show_apps(void);
void watch_ui_show_app_detail(watch_app_id_t app);
void watch_ui_show_voice(const char *line1, const char *line2);

/* Transient hint used for anti-mistouch feedback. LVGL lock required. */
void watch_ui_show_toast(const char *message);
