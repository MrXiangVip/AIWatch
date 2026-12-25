#pragma once
#include "lvgl.h"

namespace aiwatch {
// System overlay; all methods and the timer run under the LVGL lock.
class Toast final {
public:
    Toast() = default;
    Toast(const Toast&) = delete;
    Toast& operator=(const Toast&) = delete;
    void init();
    void show(const char* message);
private:
    static void timerCallback(lv_timer_t* timer);
    lv_obj_t* root_{};
    lv_obj_t* label_{};
    lv_timer_t* timer_{};
};
} // namespace aiwatch
