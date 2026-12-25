#include "framework/services/location_service.hpp"

namespace aiwatch {
void LocationService::publish(const LocationSnapshot& next)
{
    if (next.has_data || !snapshot_.has_data) {
        snapshot_ = next;
    } else {
        // Never replace a previously known city with an empty/pending result.
        snapshot_.status = LocationStatus::Stale;
    }
}

void LocationService::markFailed()
{
    snapshot_.status = snapshot_.has_data ? LocationStatus::Stale : LocationStatus::Failed;
}
} // namespace aiwatch
