#include "system_ui/system_ui.hpp"
#include <cstdio>
#include <cstring>
#include <new>
#include "framework/ui/widgets.hpp"

namespace aiwatch {

using ui::makeLabel;
using ui::setLabelText;

void SystemUi::appButtonEventCb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    // The click itself is user activity; reset auto-dim without taking the
    // LVGL mutex again (this callback already runs in the LVGL task).
    lv_disp_trig_activity(nullptr);

    auto& context = *static_cast<AppButtonContext*>(lv_event_get_user_data(event));
    context.ui->input_.post(InputAction::AppOpen, InputPhase::Short, context.app);
}

lv_obj_t *SystemUi::createAppButton(lv_obj_t *parent,
                                  std::size_t index, const AppDescriptor& entry, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *button = lv_btn_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_add_style(button, &button_style_, LV_PART_MAIN);
    lv_obj_set_size(button, 96, 64);
    lv_obj_align(button, LV_ALIGN_TOP_LEFT, x, y);
    auto& context = app_buttons_[index];
    context = {this, entry.id};
    lv_obj_add_event_cb(button, appButtonEventCb, LV_EVENT_CLICKED, &context);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, entry.name);
    lv_obj_set_style_text_color(label, lv_color_hex(0xF5F7FF), LV_PART_MAIN);
    lv_obj_center(label);
    return button;
}

void SystemUi::buildWatchScreen()
{
    watch_screen_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(watch_screen_, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(watch_screen_, LV_OPA_COVER, LV_PART_MAIN);

    connection_label_ = makeLabel(watch_screen_, "AIWATCH  •  CONNECTING",
                                    LV_ALIGN_TOP_MID, 0, 8, lv_color_hex(0x91A4CC));
    time_label_ = makeLabel(watch_screen_, "--:--", LV_ALIGN_TOP_MID, 0, 31,
                              lv_color_hex(0xF5F7FF));
    date_label_ = makeLabel(watch_screen_, "Waiting for data", LV_ALIGN_TOP_MID, 0, 68,
                              lv_color_hex(0x9BA9C9));

    lv_obj_t *metrics = lv_obj_create(watch_screen_);
    lv_obj_remove_style_all(metrics);
    lv_obj_add_style(metrics, &card_style_, LV_PART_MAIN);
    lv_obj_set_size(metrics, 216, 67);
    lv_obj_align(metrics, LV_ALIGN_TOP_MID, 0, 94);

    weather_label_ = makeLabel(metrics, "--°C  --", LV_ALIGN_TOP_LEFT, 2, 2,
                                 lv_color_hex(0xF9C56B));
    lv_obj_set_width(weather_label_, 142);
    lv_label_set_long_mode(weather_label_, LV_LABEL_LONG_DOT);
    steps_label_ = makeLabel(metrics, "STEPS  ----", LV_ALIGN_TOP_LEFT, 2, 25,
                               lv_color_hex(0xB5C7FF));
    heart_label_ = makeLabel(metrics, "HR --", LV_ALIGN_TOP_RIGHT, -2, 2,
                               lv_color_hex(0xFF7893));
    battery_label_ = makeLabel(metrics, "BAT --%", LV_ALIGN_TOP_RIGHT, -2, 25,
                                 lv_color_hex(0x7DE2A8));

    lv_obj_t *ai_card = lv_obj_create(watch_screen_);
    lv_obj_remove_style_all(ai_card);
    lv_obj_add_style(ai_card, &ai_style_, LV_PART_MAIN);
    lv_obj_set_size(ai_card, 216, 55);
    lv_obj_align(ai_card, LV_ALIGN_BOTTOM_MID, 0, -12);

    makeLabel(ai_card, "AI BRIEF", LV_ALIGN_TOP_LEFT, 0, 0,
               lv_color_hex(0xA8B8FF));
    ai_label_ = makeLabel(ai_card, "Ready for your next move.",
                            LV_ALIGN_BOTTOM_LEFT, 0, 0, lv_color_hex(0xF5F7FF));
    lv_label_set_long_mode(ai_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(ai_label_, 196);
    lv_obj_set_height(ai_label_, 18);
}

void SystemUi::buildAppsScreen()
{
    apps_screen_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(apps_screen_, lv_color_hex(0x0B1020), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(apps_screen_, LV_OPA_COVER, LV_PART_MAIN);

    makeLabel(apps_screen_, "APPS", LV_ALIGN_TOP_MID, 0, 10,
               lv_color_hex(0xA8B8FF));

    auto* grid = lv_obj_create(apps_screen_);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, 240, 156);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    std::size_t index = 0;
    for (const auto& entry : registry_) {
        createAppButton(grid, index, entry, 16 + (index % 2) * 112,
                        (index / 2) * 80);
        ++index;
    }

    makeLabel(apps_screen_, "Back: watch face", LV_ALIGN_BOTTOM_MID, 0, -8,
               lv_color_hex(0x7180A6));
}

void SystemUi::buildVoiceScreen()
{
    voice_screen_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(voice_screen_, lv_color_hex(0x101832), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(voice_screen_, LV_OPA_COVER, LV_PART_MAIN);

    makeLabel(voice_screen_, "VOICE", LV_ALIGN_TOP_MID, 0, 22,
               lv_color_hex(0xA8B8FF));
    voice_line1_ = makeLabel(voice_screen_, "Hold VOICE to talk",
                               LV_ALIGN_CENTER, 0, -12, lv_color_hex(0xF5F7FF));
    voice_line2_ = makeLabel(voice_screen_, "Release to recognize",
                               LV_ALIGN_CENTER, 0, 24, lv_color_hex(0x9BA9C9));
    lv_obj_set_width(voice_line2_, 204);
    lv_label_set_long_mode(voice_line2_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(voice_line2_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    makeLabel(voice_screen_, "Back: cancel", LV_ALIGN_BOTTOM_MID, 0, -10,
               lv_color_hex(0x7180A6));
}

bool SystemUi::init()
{
    if (!registry_.validate()) return false;
    app_buttons_.reset(new (std::nothrow) AppButtonContext[registry_.size()]{});
    if (!app_buttons_) return false;
    lv_style_init(&card_style_);
    lv_style_set_bg_color(&card_style_, lv_color_hex(0x161F37));
    lv_style_set_bg_opa(&card_style_, LV_OPA_COVER);
    lv_style_set_radius(&card_style_, 18);
    lv_style_set_pad_all(&card_style_, 10);

    lv_style_init(&ai_style_);
    lv_style_set_bg_color(&ai_style_, lv_color_hex(0x24345C));
    lv_style_set_bg_opa(&ai_style_, LV_OPA_COVER);
    lv_style_set_radius(&ai_style_, 14);
    lv_style_set_pad_all(&ai_style_, 10);

    lv_style_init(&button_style_);
    lv_style_set_bg_color(&button_style_, lv_color_hex(0x24345C));
    lv_style_set_bg_opa(&button_style_, LV_OPA_COVER);
    lv_style_set_radius(&button_style_, 16);
    lv_style_set_border_width(&button_style_, 0);
    lv_style_set_shadow_width(&button_style_, 0);

    buildWatchScreen();
    buildAppsScreen();
    buildVoiceScreen();
    toast_.init();

    refreshState();
    lv_scr_load(watch_screen_);
    return true;
}

void SystemUi::refreshState()
{
    const auto& snapshot = state_.snapshot();
    setConnection(snapshot.connected);
    setState(&snapshot.state);
}

void SystemUi::setConnection(bool connected)
{
    setLabelText(connection_label_, connected ? "AIWATCH  •  ONLINE"
                                                  : "AIWATCH  •  OFFLINE");
    if (connection_label_ != nullptr) {
        lv_obj_set_style_text_color(connection_label_,
                                    connected ? lv_color_hex(0x7DE2A8)
                                              : lv_color_hex(0xFF9A8A),
                                    LV_PART_MAIN);
    }
}

void SystemUi::setState(const WatchState *state)
{
    if (state == nullptr) {
        return;
    }
    char buffer[64];
    setLabelText(time_label_, state->time);
    setLabelText(date_label_, state->date);
    const auto& weather = weather_.snapshot();
    if (!weather.has_data) {
        snprintf(buffer, sizeof(buffer), "--°C  --");
    } else {
        snprintf(buffer, sizeof(buffer), "%.0f°C %s%s", static_cast<double>(weather.temperature_c),
                 weather.condition, weather.status == WeatherStatus::Stale ? " *" : "");
    }
    if (weather_label_ && std::strcmp(lv_label_get_text(weather_label_), buffer))
        setLabelText(weather_label_, buffer);
    snprintf(buffer, sizeof(buffer), "STEPS  %lu", static_cast<unsigned long>(state->steps));
    setLabelText(steps_label_, buffer);
    snprintf(buffer, sizeof(buffer), "HR %u", static_cast<unsigned>(state->heart_rate));
    setLabelText(heart_label_, buffer);
    snprintf(buffer, sizeof(buffer), "BAT %u%%", static_cast<unsigned>(state->battery));
    setLabelText(battery_label_, buffer);
    setLabelText(ai_label_, state->ai_message);
}

void SystemUi::showWatch()
{
    if (watch_screen_ != nullptr) {
        lv_scr_load(watch_screen_);
    }
}

void SystemUi::showApps()
{
    if (apps_screen_ != nullptr) {
        lv_scr_load(apps_screen_);
    }
}

void SystemUi::showVoice(const char *line1, const char *line2)
{
    setLabelText(voice_line1_, line1 != nullptr ? line1 : "");
    setLabelText(voice_line2_, line2 != nullptr ? line2 : "");
    if (voice_screen_ != nullptr) {
        lv_scr_load(voice_screen_);
    }
}

} // namespace aiwatch
