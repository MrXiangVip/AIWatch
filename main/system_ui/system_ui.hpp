#pragma once
#include <memory>
#include "framework/app/app_registry.hpp"
#include "framework/navigation/navigation_ui.hpp"
#include "framework/ui/toast.hpp"
#include "lvgl.h"
#include "framework/input/input_queue.hpp"
#include "framework/model/watch_state.hpp"
#include "framework/services/weather_service.hpp"

namespace aiwatch {
// UI methods require the display lock (or execution inside an LVGL callback).
class SystemUi final : public NavigationUi {
public:
    SystemUi(InputQueue& input, const AppRegistry& registry, WatchStateService& state,
             const WeatherService& weather)
        : input_(input), registry_(registry), state_(state), weather_(weather) {}
    SystemUi(const SystemUi&) = delete;
    SystemUi& operator=(const SystemUi&) = delete;
    bool init();
    void refreshState();
    void showWatch() override;
    void showApps() override;
    void showVoice(const char *line1, const char *line2) override;
    void showToast(const char *message) override { toast_.show(message); }
private:
    void setConnection(bool connected);
    void setState(const WatchState *state);
    static void appButtonEventCb(lv_event_t *event);
    void buildWatchScreen();
    void buildAppsScreen();
    void buildVoiceScreen();
    lv_obj_t* createAppButton(lv_obj_t*, std::size_t, const AppDescriptor&, lv_coord_t, lv_coord_t);
    struct AppButtonContext { SystemUi* ui{}; AppId app{AppId::None}; };
    InputQueue& input_;
    const AppRegistry& registry_;
    WatchStateService& state_;
    const WeatherService& weather_;
    Toast toast_;
    std::unique_ptr<AppButtonContext[]> app_buttons_;
    lv_obj_t *watch_screen_{};
    lv_obj_t *apps_screen_{};
    lv_obj_t *voice_screen_{};
    lv_obj_t *time_label_{};
    lv_obj_t *date_label_{};
    lv_obj_t *weather_label_{};
    lv_obj_t *steps_label_{};
    lv_obj_t *heart_label_{};
    lv_obj_t *battery_label_{};
    lv_obj_t *ai_label_{};
    lv_obj_t *connection_label_{};
    lv_obj_t *voice_line1_{};
    lv_obj_t *voice_line2_{};
    lv_style_t card_style_{};
    lv_style_t ai_style_{};
    lv_style_t button_style_{};
};
} // namespace aiwatch
