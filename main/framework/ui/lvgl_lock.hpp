#pragma once
#include "framework/services/display_control.hpp"

namespace aiwatch {
// Call outside LVGL callbacks only: the LVGL task already owns the mutex.
class LvglLock final {
public:
    explicit LvglLock(DisplayControl& display, unsigned int timeout_ms)
        : display_(display), locked_(display.lock(timeout_ms)) {}
    ~LvglLock() {
        if (locked_) display_.unlock();
    }
    LvglLock(const LvglLock&) = delete;
    LvglLock& operator=(const LvglLock&) = delete;
    explicit operator bool() const { return locked_; }
private:
    DisplayControl& display_;
    const bool locked_;
};
} // namespace aiwatch
