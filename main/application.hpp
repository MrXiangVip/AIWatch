#pragma once
#include <array>
#include "apps/heart/heart_app.hpp"
#include "apps/steps/steps_app.hpp"
#include "apps/weather/weather_app.hpp"
#include "apps/settings/settings_app.hpp"
#include "framework/app/app_host.hpp"
#include "framework/navigation/navigator.hpp"
#include "network/remote_input.hpp"
#include "network/network_manager.hpp"
#include "network/watch_client.hpp"
#include "network/location_client.hpp"
#include "network/weather_client.hpp"
#include "framework/services/location_service.hpp"
#include "platform/button_input.hpp"
#include "platform/display.hpp"
#include "platform/touch_input.hpp"
#include "system_ui/system_ui.hpp"
#if CONFIG_AIWATCH_MQCHAT_ENABLE
#include "network/mqchat/session.hpp"
#include "apps/mqchat/mqchat_app.hpp"
#endif

namespace aiwatch {
// Composition root. Members outlive every task/callback; runtime shutdown is unsupported.
// Constructors connect dependencies only. start() initializes hardware and UI resources.
class Application final {
public:
    Application() = default;
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;
    void start();
private:
    static void refreshTaskEntry(void* arg);
    void refreshLoop();
    static void locationTaskEntry(void* arg);
    void locationLoop();
    InputQueue input_;
    Display display_;
    WatchStateService state_;
    LocationService location_;
    WeatherService weather_state_;
    NetworkManager network_;
#if CONFIG_AIWATCH_MQCHAT_ENABLE
    mqchat::Session mqchat_{network_};
    MqChatApp mqchat_app_{mqchat_};
#endif
    HeartApp heart_;
    StepsApp steps_;
    WeatherApp weather_{weather_state_};
    SettingsApp settings_;
    const std::array<AppDescriptor,
#if CONFIG_AIWATCH_MQCHAT_ENABLE
        5
#else
        4
#endif
        > entries_{{
        {AppId::Heart, "HEART", heart_},
        {AppId::Steps, "STEPS", steps_},
        {AppId::Weather, "WEATHER", weather_},
        {AppId::Settings, "SETTINGS", settings_},
#if CONFIG_AIWATCH_MQCHAT_ENABLE
        {AppId::MqChat, "MQCHAT", mqchat_app_},
#endif
    }};
    AppRegistry registry_{entries_.data(), entries_.size()};
    AppHost apps_{registry_, state_};
    SystemUi ui_{input_, registry_, state_, weather_state_};
    Navigator navigator_{input_, display_, ui_, apps_};
    TouchInput touch_{display_};
    ButtonInput buttons_{input_};
    WatchClient client_;
    LocationClient location_client_;
    WeatherClient weather_client_;
    RemoteInput remote_{input_};
};
} // namespace aiwatch
