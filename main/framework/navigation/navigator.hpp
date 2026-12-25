#pragma once
#include "framework/input/input_queue.hpp"
#include "framework/services/display_control.hpp"
#include "framework/app/app_host.hpp"
#include "framework/navigation/navigation_ui.hpp"

namespace aiwatch {
class Navigator final {
public:
    Navigator(InputQueue& input, DisplayControl& display, NavigationUi& ui, AppHost& apps)
        : input_(input), display_(display), ui_(ui), apps_(apps) {}
    Navigator(const Navigator&) = delete;
    Navigator& operator=(const Navigator&) = delete;
    bool start();
    // Called by the single navigation task, without the LVGL lock held.
    void handleEvent(const InputEvent* event);
private:
    enum class Page { Watch, Apps, Application, Voice };
    static void taskEntry(void* arg);
    void showCurrentPageLocked();
    void showWatchLocked();
    void openVoiceLocked();
    void closeVoiceLocked();
    void handleEventLocked(const InputEvent* event, bool* want_dim);
    InputQueue& input_;
    DisplayControl& display_;
    NavigationUi& ui_;
    AppHost& apps_;
    Page page_{Page::Watch};
    Page voice_return_page_{Page::Watch};
    AppId return_app_{AppId::None};
};
} // namespace aiwatch
