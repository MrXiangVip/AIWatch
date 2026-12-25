#pragma once
#include <memory>
#include "framework/app/app_registry.hpp"

namespace aiwatch {
// All methods after init() require the LVGL lock. Hidden pages are cached.
class AppHost final {
public:
    AppHost(const AppRegistry& registry, WatchStateService& state)
        : registry_(registry), state_(state) {}
    bool init();
    bool open(AppId id);
    void close();
    void notifyStateChanged();
    bool handleInput(const InputEvent& event);
    bool release(AppId id);
    AppId activeId() const { return active_ ? active_->id : AppId::None; }
private:
    const AppRegistry& registry_;
    WatchStateService& state_;
    std::unique_ptr<lv_obj_t*[]> screens_;
    const AppDescriptor* active_{};
};
} // namespace aiwatch
