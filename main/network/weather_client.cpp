#include "network/weather_client.hpp"
#include "network/http_get.hpp"
#include "app_config.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aiwatch {
namespace {
template<std::size_t N>
bool text(cJSON* object, const char* key, char (&target)[N])
{
    const auto* value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!cJSON_IsString(value) || !value->valuestring || std::strlen(value->valuestring) >= N)
        return false;
    for (const auto* p = value->valuestring; *p; ++p)
        if (static_cast<unsigned char>(*p) < 32) return false;
    std::snprintf(target, N, "%s", value->valuestring);
    return true;
}

bool temperature(cJSON* data, const char* key, float& output)
{
    const auto* value = cJSON_GetObjectItemCaseSensitive(data, key);
    if (!cJSON_IsNumber(value) || !std::isfinite(value->valuedouble) ||
        value->valuedouble < -100 || value->valuedouble > 100) return false;
    output = static_cast<float>(value->valuedouble);
    return true;
}

bool optionalMetric(cJSON* data, const char* flag, const char* key,
                    double lower, double upper, float& output)
{
    if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(data, flag))) return false;
    const auto* value = cJSON_GetObjectItemCaseSensitive(data, key);
    if (!cJSON_IsNumber(value) || !std::isfinite(value->valuedouble) ||
        value->valuedouble < lower || value->valuedouble > upper) return false;
    output = static_cast<float>(value->valuedouble);
    return true;
}

bool parse(const char* body, WeatherSnapshot& output)
{
    JsonDocument root{cJSON_Parse(body)};
    if (!root || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "ok"))) return false;
    auto* data = cJSON_GetObjectItemCaseSensitive(root.get(), "data");
    if (!cJSON_IsObject(data)) return false;
    WeatherSnapshot next{};
    char status[16]{};
    if (!text(data, "status", status) || !text(data, "city", next.city)) return false;
    if (!std::strcmp(status, "ready")) next.status = WeatherStatus::Ready;
    else if (!std::strcmp(status, "stale")) next.status = WeatherStatus::Stale;
    else if (!std::strcmp(status, "loading")) next.status = WeatherStatus::Loading;
    else if (!std::strcmp(status, "locating")) next.status = WeatherStatus::Locating;
    else if (!std::strcmp(status, "failed")) next.status = WeatherStatus::Failed;
    else return false;
    const auto* has_data = cJSON_GetObjectItemCaseSensitive(data, "has_data");
    if (!cJSON_IsBool(has_data)) return false;
    next.has_data = cJSON_IsTrue(has_data);
    const bool known = next.status == WeatherStatus::Ready || next.status == WeatherStatus::Stale;
    if (known != next.has_data) return false;
    if (known && (!next.city[0] || !text(data, "condition", next.condition) || !next.condition[0] ||
        !text(data, "observed_at", next.observed_at) || std::strlen(next.observed_at) != 16 ||
        !text(data, "forecast_date", next.forecast_date) || std::strlen(next.forecast_date) != 10 ||
        std::strncmp(next.observed_at, next.forecast_date, 10) ||
        !text(data, "timezone", next.timezone) || !next.timezone[0] ||
        !text(data, "updated_at", next.updated_at) || !next.updated_at[0] ||
        !temperature(data, "temperature_c", next.temperature_c) ||
        !temperature(data, "low_c", next.low_c) || !temperature(data, "high_c", next.high_c) ||
        next.low_c > next.high_c)) return false;
    if (known) {
        next.has_humidity = optionalMetric(data, "has_humidity", "humidity_pct", 0, 100, next.humidity_pct);
        next.has_feels_like = optionalMetric(data, "has_feels_like", "feels_like_c", -150, 100, next.feels_like_c);
        next.has_wind = optionalMetric(data, "has_wind", "wind_speed_ms", 0, 150, next.wind_speed_ms);
    }
    output = next;
    return true;
}
} // namespace

bool WeatherClient::fetch(WeatherSnapshot& output)
{
    const auto* backend = config::BackendUrl;
    const auto* authority = std::strstr(backend, "://");
    if (!authority) return false;
    const auto* end = std::strchr(authority + 3, '/');
    const auto origin_size = end ? static_cast<std::size_t>(end - backend) : std::strlen(backend);
    if (origin_size > 200) return false;
    char url[256]{};
    const auto size = std::snprintf(url, sizeof(url), "%.*s/api/v1/weather/current",
                                    static_cast<int>(origin_size), backend);
    if (size < 0 || static_cast<std::size_t>(size) >= sizeof(url)) return false;
    HttpGet request{url, 3000, 4096};
    return request.perform() == ESP_OK && request.status() == 200 && request.body() &&
           parse(request.body(), output);
}
} // namespace aiwatch
