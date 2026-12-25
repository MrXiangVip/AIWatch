#pragma once

namespace aiwatch {
// Product screens implement this boundary; framework never includes system_ui/.
class NavigationUi {
public:
    virtual ~NavigationUi() = default;
    virtual void showWatch() = 0;
    virtual void showApps() = 0;
    virtual void showVoice(const char* line1, const char* line2) = 0;
    virtual void showToast(const char* message) = 0;
};
} // namespace aiwatch
