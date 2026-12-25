#include "apps/settings/settings_app.hpp"
#include "framework/ui/widgets.hpp"

namespace aiwatch {
bool SettingsApp::create(lv_obj_t* parent)
{
    body_ = ui::createDetailBody(parent, "SETTINGS", "SETTINGS\n\nDisplay, network and input preferences.");
    return body_ != nullptr;
}

void SettingsApp::onStateChanged(const WatchSnapshot&)
{
    // This demo page has no live data controls yet. Add app-specific rendering here.
}
} // namespace aiwatch
