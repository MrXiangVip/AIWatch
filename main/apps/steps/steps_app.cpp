#include "apps/steps/steps_app.hpp"
#include "framework/ui/widgets.hpp"

namespace aiwatch {
bool StepsApp::create(lv_obj_t* parent)
{
    body_ = ui::createDetailBody(parent, "STEPS", "STEPS\n\nDaily progress and walking summary.");
    return body_ != nullptr;
}

void StepsApp::onStateChanged(const WatchSnapshot&)
{
    // This demo page has no live data controls yet. Add app-specific rendering here.
}
} // namespace aiwatch
