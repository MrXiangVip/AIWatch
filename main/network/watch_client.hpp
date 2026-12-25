#pragma once
#include "framework/model/watch_state.hpp"
namespace aiwatch {
class WatchClient final {
public:
    bool fetch(WatchState& state);
};
} // namespace aiwatch
