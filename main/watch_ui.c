#include "watch_ui.h"

#include <stdbool.h>
#include <stdio.h>

#include "lvgl.h"

static lv_obj_t *s_time_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_weather_label;
static lv_obj_t *s_steps_label;
static lv_obj_t *s_heart_label;
static lv_obj_t *s_battery_label;
static lv_obj_t *s_ai_label;
static lv_obj_t *s_connection_label;
static lv_style_t s_card_style;
static lv_style_t s_ai_style;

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

void watch_ui_init(void)
{
    lv_obj_t *screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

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

    s_connection_label = make_label(screen, "AIWATCH  •  CONNECTING", LV_ALIGN_TOP_MID,
                                    0, 8, lv_color_hex(0x91A4CC));
    s_time_label = make_label(screen, "--:--", LV_ALIGN_TOP_MID, 0, 31,
                              lv_color_hex(0xF5F7FF));
    lv_obj_set_style_text_font(s_time_label, LV_FONT_DEFAULT, LV_PART_MAIN);
    s_date_label = make_label(screen, "Waiting for data", LV_ALIGN_TOP_MID, 0, 68,
                              lv_color_hex(0x9BA9C9));

    lv_obj_t *metrics = lv_obj_create(screen);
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

    lv_obj_t *ai_card = lv_obj_create(screen);
    lv_obj_remove_style_all(ai_card);
    lv_obj_add_style(ai_card, &s_ai_style, LV_PART_MAIN);
    lv_obj_set_size(ai_card, 216, 55);
    lv_obj_align(ai_card, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_t *ai_title = make_label(ai_card, "AI BRIEF", LV_ALIGN_TOP_LEFT, 0, 0,
                                    lv_color_hex(0xA8B8FF));
    lv_obj_set_style_text_font(ai_title, LV_FONT_DEFAULT, LV_PART_MAIN);
    s_ai_label = make_label(ai_card, "Ready for your next move.", LV_ALIGN_BOTTOM_LEFT, 0, 0,
                            lv_color_hex(0xF5F7FF));
    // Keep the message on a single truncated line; otherwise a long server
    // message wraps upwards and overlaps the "AI BRIEF" title.
    lv_label_set_long_mode(s_ai_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_ai_label, 196);
    lv_obj_set_height(s_ai_label, 18);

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
}

void watch_ui_set_connection(bool connected)
{
    set_label_text(s_connection_label, connected ? "AIWATCH  •  ONLINE" : "AIWATCH  •  OFFLINE");
    if (s_connection_label != NULL) {
        lv_obj_set_style_text_color(s_connection_label,
                                    connected ? lv_color_hex(0x7DE2A8) : lv_color_hex(0xFF9A8A),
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
        snprintf(buffer, sizeof(buffer), "%d°C  %s", (int)state->temperature_c, state->weather);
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
