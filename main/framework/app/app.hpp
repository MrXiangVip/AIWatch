#pragma once
#include "lvgl.h"
#include "framework/input/input_event.hpp"
#include "framework/services/watch_state_service.hpp"

namespace aiwatch {
// All callbacks run under the LVGL lock; no blocking I/O or nested UI locks.
class App {
public:
    App() = default;
    virtual ~App() = default;
    App(const App&) = delete;
    App& operator=(const App&) = delete;
    // AppHost owns parent. On failure destroy() must also accept partial creation.
    virtual bool create(lv_obj_t* parent) = 0;
    virtual void onEnter() = 0;
    virtual void onExit() = 0;
    virtual void onStateChanged(const WatchSnapshot& snapshot) = 0;
    virtual bool onInput(const InputEvent&) { return false; }
    // Cancel timers/subscriptions and clear pointers; AppHost deletes parent/children.
    virtual void destroy() = 0;
};
} // namespace aiwatch
