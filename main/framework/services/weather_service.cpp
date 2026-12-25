#include "framework/services/weather_service.hpp"

namespace aiwatch {
void WeatherService::markFailed()
{
    snapshot_.status = snapshot_.has_data ? WeatherStatus::Stale : WeatherStatus::Failed;
}
} // namespace aiwatch
