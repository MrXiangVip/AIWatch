#include "navigator.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lvgl.h"

#include "lvgl_port.h"
#include "watch_ui.h"

static const char *TAG = "aiwatch.nav";

typedef enum {
    PAGE_WATCH = 0,
    PAGE_APPS,
    PAGE_DETAIL,
    PAGE_VOICE,
} nav_page_t;

static nav_page_t s_page = PAGE_WATCH;
static nav_page_t s_voice_return_page = PAGE_WATCH;
static watch_app_id_t s_detail_app = WATCH_APP_NONE;
static bool s_voice_held;

static watch_app_id_t to_watch_app(uint8_t app_id)
{
    if (app_id < WATCH_APP_HEART || app_id > WATCH_APP_SETTINGS) {
        return WATCH_APP_NONE;
    }
    return (watch_app_id_t)app_id;
}

static void show_current_page_locked(void)
{
    switch (s_page) {
    case PAGE_WATCH:
        watch_ui_show_watch();
        break;
    case PAGE_APPS:
        watch_ui_show_apps();
        break;
    case PAGE_DETAIL:
        watch_ui_show_app_detail(s_detail_app);
        break;
    case PAGE_VOICE:
        /* Voice content is set by press/release handling. */
        break;
    }
}

static void open_voice_locked(void)
{
    if (s_page != PAGE_VOICE) {
        s_voice_return_page = s_page;
    }
    s_voice_held = true;
    s_page = PAGE_VOICE;
    watch_ui_show_voice("Listening...", "Release to recognize");
}

static void close_voice_locked(void)
{
    s_voice_held = false;
    s_page = s_voice_return_page;
    show_current_page_locked();
}

static void handle_event_locked(const input_event_t *event, bool *want_dim)
{
    *want_dim = false;

    switch (event->action) {
    case INPUT_ACTION_APP_OPEN:
        if (event->phase != INPUT_PHASE_SHORT) {
            break;
        }
        s_detail_app = to_watch_app(event->app_id);
        if (s_detail_app == WATCH_APP_NONE) {
            watch_ui_show_toast("Unknown app");
            break;
        }
        s_page = PAGE_DETAIL;
        watch_ui_show_app_detail(s_detail_app);
        break;

    case INPUT_ACTION_VOICE:
        if (event->phase == INPUT_PHASE_PRESS || event->phase == INPUT_PHASE_LONG) {
            open_voice_locked();
        } else if (event->phase == INPUT_PHASE_RELEASE) {
            if (s_page != PAGE_VOICE) {
                break;
            }
            s_voice_held = false;
            // No microphone/ASR pipeline yet. Keep the interaction state machine
            // real and replace this mock result when audio capture is added.
            watch_ui_show_voice("Recognized", "Demo voice command received");
        }
        break;

    case INPUT_ACTION_HOME:
        if (event->phase != INPUT_PHASE_SHORT) {
            break;
        }

        if (s_page == PAGE_VOICE) {
            close_voice_locked();
        } else if (s_page == PAGE_WATCH) {
            s_page = PAGE_APPS;
            watch_ui_show_apps();
        } else if (s_page == PAGE_DETAIL) {
            // From an app detail, HOME returns to the app list. On the app list
            // itself HOME is intentionally a no-op per product decision.
            s_page = PAGE_APPS;
            watch_ui_show_apps();
        }
        break;

    case INPUT_ACTION_BACK:
        if (s_page == PAGE_VOICE) {
            if (event->phase == INPUT_PHASE_SHORT) {
                close_voice_locked();
            }
            break;
        }

        if (s_page == PAGE_DETAIL) {
            if (event->phase == INPUT_PHASE_SHORT) {
                s_page = PAGE_APPS;
                watch_ui_show_apps();
            }
        } else if (s_page == PAGE_APPS) {
            if (event->phase == INPUT_PHASE_SHORT) {
                s_page = PAGE_WATCH;
                watch_ui_show_watch();
            }
        } else if (s_page == PAGE_WATCH) {
            if (event->phase == INPUT_PHASE_SHORT) {
                watch_ui_show_toast("Long press BACK to dim screen");
            } else if (event->phase == INPUT_PHASE_LONG) {
                *want_dim = true;
            }
        }
        break;

    default:
        ESP_LOGW(TAG, "unknown input action %d", (int)event->action);
        break;
    }
}

void navigator_handle_event(const input_event_t *event)
{
    if (event == NULL) {
        return;
    }

    const bool dimmed = lvgl_port_is_dimmed();
    bool want_dim = false;

    if (dimmed) {
        // While dimmed, only wake actions are accepted; accidental BACK taps
        // and held keys are swallowed until the screen is restored.
        const bool home_wake = event->action == INPUT_ACTION_HOME &&
                               event->phase == INPUT_PHASE_SHORT;
        const bool voice_wake = event->action == INPUT_ACTION_VOICE &&
                                (event->phase == INPUT_PHASE_PRESS ||
                                 event->phase == INPUT_PHASE_LONG);

        if (!home_wake && !voice_wake) {
            return;
        }

        lvgl_port_set_dimmed(false);
        lvgl_port_notify_user_activity();

        if (!lvgl_port_lock(100)) {
            ESP_LOGW(TAG, "LVGL lock timeout while waking");
            return;
        }

        if (home_wake) {
            s_voice_held = false;
            s_page = PAGE_WATCH;
            watch_ui_show_watch();
        } else {
            open_voice_locked();
        }
        lvgl_port_unlock();
        return;
    }

    // The long-BACK action itself is the dim request; resetting activity first
    // would immediately undo it.
    const bool dim_request = event->action == INPUT_ACTION_BACK &&
                             event->phase == INPUT_PHASE_LONG &&
                             s_page == PAGE_WATCH;
    if (!dim_request) {
        lvgl_port_notify_user_activity();
    }

    if (!lvgl_port_lock(100)) {
        ESP_LOGW(TAG, "LVGL lock timeout");
        return;
    }
    handle_event_locked(event, &want_dim);
    lvgl_port_unlock();

    if (want_dim) {
        lvgl_port_set_dimmed(true);
    }
}

static void navigator_task(void *arg)
{
    (void)arg;
    input_event_t event;

    ESP_LOGI(TAG, "navigation task started");
    while (true) {
        if (input_manager_receive(&event, portMAX_DELAY)) {
            navigator_handle_event(&event);
        }
    }
}

bool navigator_start(void)
{
    BaseType_t result = xTaskCreate(navigator_task, "aiwatch_nav", 4096, NULL, 4, NULL);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create navigator task");
        return false;
    }
    return true;
}
