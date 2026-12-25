#pragma once
#include "framework/model/location.hpp"

namespace aiwatch {
// UI-domain cache. All access requires the LVGL lock, just like WatchStateService.
// Background clients provide value snapshots; apps never perform network I/O.
class LocationService final {
public:
    const LocationSnapshot& snapshot() const { return snapshot_; }
    void publish(const LocationSnapshot& next);
    void markFailed();
private:
    LocationSnapshot snapshot_{};
};
} // namespace aiwatch
