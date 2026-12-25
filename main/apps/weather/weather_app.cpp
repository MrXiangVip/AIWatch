#include "apps/weather/weather_app.hpp"
#include "framework/ui/widgets.hpp"

namespace aiwatch {
bool WeatherApp::create(lv_obj_t* parent)
{
    body_ = ui::createDetailBody(parent, "WEATHER", "WEATHER\n\nCurrent conditions and forecast.");
    return body_ != nullptr;
}

void WeatherApp::onStateChanged(const WatchSnapshot&)
{
    // This demo page has no live data controls yet. Add app-specific rendering here.
}
} // namespace aiwatch
