#include "apps/weather/weather_app.hpp"
#include "framework/ui/widgets.hpp"
#include <cstdio>
#include <cstring>

namespace aiwatch {
bool WeatherApp::create(lv_obj_t* parent)
{
    body_ = ui::createDetailBody(parent, "WEATHER", "Locating city...\nIP location");
    if (!body_) return false;
    lv_obj_align(body_, LV_ALIGN_TOP_MID, 0, 76);
    city_ = ui::makeLabel(parent, "", LV_ALIGN_TOP_MID, 0, 52, lv_color_hex(0xB5C7FF));
    if (!city_) return false;
    lv_obj_set_width(city_, 204);
    lv_label_set_long_mode(city_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(city_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    return true;
}

void WeatherApp::onStateChanged(const WatchSnapshot&)
{
    refreshWeather();
}

void WeatherApp::onEnter()
{
    refreshWeather();
}

void WeatherApp::refreshWeather()
{
    const auto& weather = weather_.snapshot();
    if (city_ && std::strcmp(lv_label_get_text(city_), weather.city)) ui::setLabelText(city_, weather.city);
    char text[320]{};
    if (!weather.has_data) {
        const auto* message = weather.status == WeatherStatus::Locating ? "Locating city..." :
                              weather.status == WeatherStatus::Loading ? "Loading weather..." :
                              "Weather unavailable\nRetrying automatically";
        std::snprintf(text, sizeof(text), "%s\nIP location\nOpen-Meteo.com", message);
        if (body_ && std::strcmp(lv_label_get_text(body_), text)) ui::setLabelText(body_, text);
        return;
    }
    char feels_like[24]{"--"}, humidity[16]{"--"}, wind[24]{"--"};
    if (weather.has_feels_like) std::snprintf(feels_like, sizeof(feels_like), "%.1f°C", static_cast<double>(weather.feels_like_c));
    if (weather.has_humidity) std::snprintf(humidity, sizeof(humidity), "%.0f%%", static_cast<double>(weather.humidity_pct));
    if (weather.has_wind) std::snprintf(wind, sizeof(wind), "%.1f m/s", static_cast<double>(weather.wind_speed_ms));
    std::snprintf(text, sizeof(text), "%.1f°C  %s\nFeels like %s\nL %.1f°  H %.1f°\nHum %s  Wind %s\n%.5s %.5s local\nIP location%s\nOpen-Meteo.com",
        static_cast<double>(weather.temperature_c), weather.condition, feels_like,
        static_cast<double>(weather.low_c), static_cast<double>(weather.high_c),
        humidity, wind, weather.observed_at + 5, weather.observed_at + 11,
        weather.status == WeatherStatus::Stale ? " / stale" : "");
    if (body_ && std::strcmp(lv_label_get_text(body_), text)) ui::setLabelText(body_, text);
}
} // namespace aiwatch
