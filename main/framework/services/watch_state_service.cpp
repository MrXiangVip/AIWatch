#include "framework/services/watch_state_service.hpp"

namespace aiwatch {
WatchStateService::WatchStateService()
{
    snapshot_.state = {"--:--", "Waiting for network", "offline",
        "Connect to the network to get your daily brief.",
        0, 0, 0, UnknownTemperature};
}

void WatchStateService::publish(const WatchState& state, bool connected)
{
    snapshot_.connected = connected;
    if (connected) {
        snapshot_.state = state;
        snapshot_.has_data = true;
    }
    ++snapshot_.revision;
}
} // namespace aiwatch
