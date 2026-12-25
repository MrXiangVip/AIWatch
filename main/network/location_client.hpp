#pragma once
#include "framework/model/location.hpp"

namespace aiwatch {
class LocationClient final {
public:
    // Resolves /api/v1/location/city on the configured watch backend origin.
    // Does not modify output unless the whole response is valid.
    bool fetch(LocationSnapshot& output);
};
} // namespace aiwatch
