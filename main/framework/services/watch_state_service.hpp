#pragma once
#include "framework/model/watch_state.hpp"

namespace aiwatch {
struct WatchSnapshot {
    WatchState state{};
    bool connected{};
    bool has_data{};
    std::uint32_t revision{};
};

// UI-domain cache: snapshot() and publish() require the same LVGL lock.
// Workers perform I/O first, then acquire that lock to publish and notify UI.
class WatchStateService final {
public:
    WatchStateService();
    const WatchSnapshot& snapshot() const { return snapshot_; }
    void publish(const WatchState& state, bool connected);
private:
    WatchSnapshot snapshot_{};
};
} // namespace aiwatch
