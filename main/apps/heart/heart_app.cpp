#include "apps/heart/heart_app.hpp"
#include "framework/ui/widgets.hpp"

namespace aiwatch {
bool HeartApp::create(lv_obj_t* parent)
{
    body_ = ui::createDetailBody(parent, "HEART", "HEART RATE\n\nLive BPM and history will appear here.");
    return body_ != nullptr;
}

void HeartApp::onStateChanged(const WatchSnapshot&)
{
    // This demo page has no live data controls yet. Add app-specific rendering here.
}
} // namespace aiwatch
