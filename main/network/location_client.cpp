#include "network/location_client.hpp"
#include "network/http_get.hpp"
#include "app_config.hpp"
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

bool parse(const char* body, LocationSnapshot& output)
{
    JsonDocument root{cJSON_Parse(body)};
    if (!root || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "ok"))) return false;
    auto* data = cJSON_GetObjectItemCaseSensitive(root.get(), "data");
    if (!cJSON_IsObject(data)) return false;
    char status[16]{};
    if (!text(data, "status", status)) return false;
    LocationSnapshot next{};
    if (!std::strcmp(status, "ready")) next.status = LocationStatus::Ready;
    else if (!std::strcmp(status, "stale")) next.status = LocationStatus::Stale;
    else if (!std::strcmp(status, "locating")) next.status = LocationStatus::Locating;
    else if (!std::strcmp(status, "failed")) next.status = LocationStatus::Failed;
    else return false;
    const auto* has_data = cJSON_GetObjectItemCaseSensitive(data, "has_data");
    if (!cJSON_IsBool(has_data)) return false;
    next.has_data = cJSON_IsTrue(has_data);
    const bool known = next.status == LocationStatus::Ready || next.status == LocationStatus::Stale;
    if (known != next.has_data) return false;
    if (!text(data, "source", next.source)) return false;
    if (next.has_data && (!text(data, "city", next.city) || !next.city[0] ||
        !text(data, "region", next.region) || !text(data, "country_code", next.country_code) ||
        !text(data, "updated_at", next.updated_at) || !next.updated_at[0])) return false;
    output = next;
    return true;
}
} // namespace

bool LocationClient::fetch(LocationSnapshot& output)
{
    const auto* backend = config::BackendUrl;
    const auto* authority = std::strstr(backend, "://");
    if (!authority) return false;
    const auto* end = std::strchr(authority + 3, '/');
    const auto origin_size = end ? static_cast<std::size_t>(end - backend) : std::strlen(backend);
    char url[256]{};
    if (origin_size > 200) return false;
    const auto size = std::snprintf(url, sizeof(url), "%.*s/api/v1/location/city",
                                    static_cast<int>(origin_size), backend);
    if (size < 0 || static_cast<std::size_t>(size) >= sizeof(url)) return false;
    HttpGet request{url, 3000, 4096};
    return request.perform() == ESP_OK && request.status() == 200 && request.body() &&
           parse(request.body(), output);
}
} // namespace aiwatch
