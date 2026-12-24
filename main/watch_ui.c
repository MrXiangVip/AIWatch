#include "watch_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "lvgl.h"

#include "input_manager.h"

static lv_obj_t *s_watch_screen;
static lv_obj_t *s_apps_screen;
static lv_obj_t *s_detail_screen;
static lv_obj_t *s_voice_screen;

static lv_obj_t *s_time_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_weather_label;
static lv_obj_t *s_steps_label;
static lv_obj_t *s_heart_label;
static lv_obj_t *s_battery_label;
static lv_obj_t *s_ai_label;
static lv_obj_t *s_connection_label;

static lv_obj_t *s_detail_title;
static lv_obj_t *s_detail_body;
static lv_obj_t *s_voice_line1;
static lv_obj_t *s_voice_line2;

static lv_obj_t *s_toast;
static lv_obj_t *s_toast_label;
static lv_timer_t *s_toast_timer;

static lv_style_t s_card_style;
static lv_style_t s_ai_style;
static lv_style_t s_button_style;

static void set_label_text(lv_obj_t *label, const char *text)
{
    if (label != NULL && text != NULL) {
        lv_label_set_text(label, text);
    }
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, lv_align_t align,
                            lv_coord_t x, lv_coord_t y, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    lv_obj_align(label, align, x, y);
    return label;
}

static const char *app_name(watch_app_id_t app)
{
    switch (app) {
    case WATCH_APP_HEART:
        return "HEART";
    case WATCH_APP_STEPS:
        return "STEPS";
    case WATCH_APP_WEATHER:
        return "WEATHER";
    case WATCH_APP_SETTINGS:
        return "SETTINGS";
    default:
        return "APP";
    }
}

static void app_button_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    // The click itself is user activity; reset auto-dim without taking the
    // LVGL mutex again (this callback already runs in the LVGL task).
    lv_disp_trig_activity(NULL);

    uintptr_t app_id = (uintptr_t)lv_event_get_user_data(event);
    input_manager_post(INPUT_ACTION_APP_OPEN, INPUT_PHASE_SHORT, (uint8_t)app_id);
}

static lv_obj_t *create_app_button(lv_obj_t *parent, const char *name,
                                  watch_app_id_t app, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *button = lv_btn_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_add_style(button, &s_button_style, LV_PART_MAIN);
    lv_obj_set_size(button, 96, 64);
    lv_obj_align(button, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_add_event_cb(button, app_button_event_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)app);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, name);
    lv_obj_set_style_text_color(label, lv_color_hex(0xF5F7FF), LV_PART_MAIN);
    lv_obj_center(label);
    return button;
}

static void toast_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_toast != NULL) {
        lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_toast_timer != NULL) {
        lv_timer_del(s_toast_timer);
        s_toast_timer = NULL;
    }
}

static void build_watch_screen(void)
{
    s_watch_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_watch_screen, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_watch_screen, LV_OPA_COVER, LV_PART_MAIN);

    s_connection_label = make_label(s_watch_screen, "AIWATCH  •  CONNECTING",
                                    LV_ALIGN_TOP_MID, 0, 8, lv_color_hex(0x91A4CC));
    s_time_label = make_label(s_watch_screen, "--:--", LV_ALIGN_TOP_MID, 0, 31,
                              lv_color_hex(0xF5F7FF));
    s_date_label = make_label(s_watch_screen, "Waiting for data", LV_ALIGN_TOP_MID, 0, 68,
                              lv_color_hex(0x9BA9C9));

    lv_obj_t *metrics = lv_obj_create(s_watch_screen);
    lv_obj_remove_style_all(metrics);
    lv_obj_add_style(metrics, &s_card_style, LV_PART_MAIN);
    lv_obj_set_size(metrics, 216, 67);
    lv_obj_align(metrics, LV_ALIGN_TOP_MID, 0, 94);

    s_weather_label = make_label(metrics, "--°C  --", LV_ALIGN_TOP_LEFT, 2, 2,
                                 lv_color_hex(0xF9C56B));
    s_steps_label = make_label(metrics, "STEPS  ----", LV_ALIGN_TOP_LEFT, 2, 25,
                               lv_color_hex(0xB5C7FF));
    s_heart_label = make_label(metrics, "HR --", LV_ALIGN_TOP_RIGHT, -2, 2,
                               lv_color_hex(0xFF7893));
    s_battery_label = make_label(metrics, "BAT --%", LV_ALIGN_TOP_RIGHT, -2, 25,
                                 lv_color_hex(0x7DE2A8));

    lv_obj_t *ai_card = lv_obj_create(s_watch_screen);
    lv_obj_remove_style_all(ai_card);
    lv_obj_add_style(ai_card, &s_ai_style, LV_PART_MAIN);
    lv_obj_set_size(ai_card, 216, 55);
    lv_obj_align(ai_card, LV_ALIGN_BOTTOM_MID, 0, -12);

    make_label(ai_card, "AI BRIEF", LV_ALIGN_TOP_LEFT, 0, 0,
               lv_color_hex(0xA8B8FF));
    s_ai_label = make_label(ai_card, "Ready for your next move.",
                            LV_ALIGN_BOTTOM_LEFT, 0, 0, lv_color_hex(0xF5F7FF));
    lv_label_set_long_mode(s_ai_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_ai_label, 196);
    lv_obj_set_height(s_ai_label, 18);
}

static void build_apps_screen(void)
{
    s_apps_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_apps_screen, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_apps_screen, LV_OPA_COVER, LV_PART_MAIN);

    make_label(s_apps_screen, "APPS", LV_ALIGN_TOP_MID, 0, 10,
               lv_color_hex(0xA8B8FF));

    create_app_button(s_apps_screen, "HEART", WATCH_APP_HEART, 16, 46);
    create_app_button(s_apps_screen, "STEPS", WATCH_APP_STEPS, 128, 46);
    create_app_button(s_apps_screen, "WEATHER", WATCH_APP_WEATHER, 16, 126);
    create_app_button(s_apps_screen, "SETTINGS", WATCH_APP_SETTINGS, 128, 126);

    make_label(s_apps_screen, "Back: watch face", LV_ALIGN_BOTTOM_MID, 0, -8,
               lv_color_hex(0x7180A6));
}

static void build_detail_screen(void)
{
    s_detail_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_detail_screen, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_detail_screen, LV_OPA_COVER, LV_PART_MAIN);

    s_detail_title = make_label(s_detail_screen, "APP", LV_ALIGN_TOP_MID, 0, 24,
                                lv_color_hex(0xF5F7FF));
    s_detail_body = make_label(s_detail_screen, "", LV_ALIGN_CENTER, 0, 8,
                               lv_color_hex(0xB5C7FF));
    lv_obj_set_width(s_detail_body, 204);
    lv_label_set_long_mode(s_detail_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_detail_body, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    make_label(s_detail_screen, "Back / Home: app list", LV_ALIGN_BOTTOM_MID, 0, -10,
               lv_color_hex(0x7180A6));
}

static void build_voice_screen(void)
{
    s_voice_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_voice_screen, lv_color_hex(0x101832), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_voice_screen, LV_OPA_COVER, LV_PART_MAIN);

    make_label(s_voice_screen, "VOICE", LV_ALIGN_TOP_MID, 0, 22,
               lv_color_hex(0xA8B8FF));
    s_voice_line1 = make_label(s_voice_screen, "Hold VOICE to talk",
                               LV_ALIGN_CENTER, 0, -12, lv_color_hex(0xF5F7FF));
    s_voice_line2 = make_label(s_voice_screen, "Release to recognize",
                               LV_ALIGN_CENTER, 0, 24, lv_color_hex(0x9BA9C9));
    lv_obj_set_width(s_voice_line2, 204);
    lv_label_set_long_mode(s_voice_line2, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_voice_line2, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    make_label(s_voice_screen, "Back: cancel", LV_ALIGN_BOTTOM_MID, 0, -10,
               lv_color_hex(0x7180A6));
}

static void build_toast(void)
{
    s_toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_toast);
    lv_obj_add_style(s_toast, &s_ai_style, LV_PART_MAIN);
    lv_obj_set_size(s_toast, 216, 42);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -42);
    lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    s_toast_label = lv_label_create(s_toast);
    lv_label_set_text(s_toast_label, "");
    lv_obj_set_style_text_color(s_toast_label, lv_color_hex(0xF5F7FF), LV_PART_MAIN);
    lv_obj_set_width(s_toast_label, 196);
    lv_label_set_long_mode(s_toast_label, LV_LABEL_LONG_DOT);
    lv_obj_center(s_toast_label);
}

void watch_ui_init(void)
{
    lv_style_init(&s_card_style);
    lv_style_set_bg_color(&s_card_style, lv_color_hex(0x161F37));
    lv_style_set_bg_opa(&s_card_style, LV_OPA_COVER);
    lv_style_set_radius(&s_card_style, 18);
    lv_style_set_pad_all(&s_card_style, 10);

    lv_style_init(&s_ai_style);
    lv_style_set_bg_color(&s_ai_style, lv_color_hex(0x24345C));
    lv_style_set_bg_opa(&s_ai_style, LV_OPA_COVER);
    lv_style_set_radius(&s_ai_style, 14);
    lv_style_set_pad_all(&s_ai_style, 10);

    lv_style_init(&s_button_style);
    lv_style_set_bg_color(&s_button_style, lv_color_hex(0x24345C));
    lv_style_set_bg_opa(&s_button_style, LV_OPA_COVER);
    lv_style_set_radius(&s_button_style, 16);
    lv_style_set_border_width(&s_button_style, 0);
    lv_style_set_shadow_width(&s_button_style, 0);

    build_watch_screen();
    build_apps_screen();
    build_detail_screen();
    build_voice_screen();
    build_toast();

    watch_state_t initial = {
        .time = "--:--",
        .date = "Waiting for data",
        .weather = "--",
        .ai_message = "Ready for your next move.",
        .steps = 0,
        .heart_rate = 0,
        .battery = 0,
        .temperature_c = WATCH_TEMP_UNKNOWN,
    };
    watch_ui_set_state(&initial);
    lv_scr_load(s_watch_screen);
}

void watch_ui_set_connection(bool connected)
{
    set_label_text(s_connection_label, connected ? "AIWATCH  •  ONLINE"
                                                  : "AIWATCH  •  OFFLINE");
    if (s_connection_label != NULL) {
        lv_obj_set_style_text_color(s_connection_label,
                                    connected ? lv_color_hex(0x7DE2A8)
                                              : lv_color_hex(0xFF9A8A),
                                    LV_PART_MAIN);
    }
}

void watch_ui_set_state(const watch_state_t *state)
{
    if (state == NULL) {
        return;
    }
    char buffer[64];
    set_label_text(s_time_label, state->time);
    set_label_text(s_date_label, state->date);
    if (state->temperature_c == WATCH_TEMP_UNKNOWN) {
        snprintf(buffer, sizeof(buffer), "--°C  %s", state->weather);
    } else {
        snprintf(buffer, sizeof(buffer), "%d°C  %s", (int)state->temperature_c,
                 state->weather);
    }
    set_label_text(s_weather_label, buffer);
    snprintf(buffer, sizeof(buffer), "STEPS  %lu", (unsigned long)state->steps);
    set_label_text(s_steps_label, buffer);
    snprintf(buffer, sizeof(buffer), "HR %u", (unsigned)state->heart_rate);
    set_label_text(s_heart_label, buffer);
    snprintf(buffer, sizeof(buffer), "BAT %u%%", (unsigned)state->battery);
    set_label_text(s_battery_label, buffer);
    set_label_text(s_ai_label, state->ai_message);
}

void watch_ui_show_watch(void)
{
    if (s_watch_screen != NULL) {
        lv_scr_load(s_watch_screen);
    }
}

void watch_ui_show_apps(void)
{
    if (s_apps_screen != NULL) {
        lv_scr_load(s_apps_screen);
    }
}

void watch_ui_show_app_detail(watch_app_id_t app)
{
    const char *body = "Demo application\n\nSensor and service pages will be connected next.";
    switch (app) {
    case WATCH_APP_HEART:
        body = "HEART RATE\n\nLive BPM and history will appear here.";
        break;
    case WATCH_APP_STEPS:
        body = "STEPS\n\nDaily progress and walking summary.";
        break;
    case WATCH_APP_WEATHER:
        body = "WEATHER\n\nCurrent conditions and forecast.";
        break;
    case WATCH_APP_SETTINGS:
        body = "SETTINGS\n\nDisplay, network and input preferences.";
        break;
    default:
        break;
    }

    set_label_text(s_detail_title, app_name(app));
    set_label_text(s_detail_body, body);
    if (s_detail_screen != NULL) {
        lv_scr_load(s_detail_screen);
    }
}

void watch_ui_show_voice(const char *line1, const char *line2)
{
    set_label_text(s_voice_line1, line1 != NULL ? line1 : "");
    set_label_text(s_voice_line2, line2 != NULL ? line2 : "");
    if (s_voice_screen != NULL) {
        lv_scr_load(s_voice_screen);
    }
}

void watch_ui_show_toast(const char *message)
{
    if (s_toast == NULL || s_toast_label == NULL || message == NULL) {
        return;
    }

    lv_label_set_text(s_toast_label, message);
    lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    if (s_toast_timer != NULL) {
        lv_timer_del(s_toast_timer);
    }
    s_toast_timer = lv_timer_create(toast_timer_cb, 1800, NULL);
    lv_timer_set_repeat_count(s_toast_timer, 1);
}
