#pragma once
#include "framework/app/app.hpp"

namespace aiwatch {
class SettingsApp final : public App {
public:
    bool create(lv_obj_t* parent) override;
    void onEnter() override {}
    void onExit() override {}
    void onStateChanged(const WatchSnapshot& snapshot) override;
    void destroy() override { body_ = nullptr; }
private:
    lv_obj_t* body_{};
};
} // namespace aiwatch
