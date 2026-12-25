#include "network/watch_client.hpp"
#include "network/http_get.hpp"
#include "app_config.hpp"
#include "esp_log.h"
#include <cstdio>
namespace aiwatch {
namespace {
bool jsonString(cJSON* object, const char* name, char* out, size_t out_size)
{
    cJSON *value = cJSON_GetObjectItemCaseSensitive(object, name);
    if (!cJSON_IsString(value) || value->valuestring == nullptr) {
        return false;
    }
    snprintf(out, out_size, "%s", value->valuestring);
    return true;
}
bool parseState(const char* payload, WatchState* state)
{
    JsonDocument document{cJSON_Parse(payload)};
    cJSON* root = document.get();
    if (root == nullptr) {
        return false;
    }
    cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsObject(data)) {
        data = root;
    }
    cJSON *steps = cJSON_GetObjectItemCaseSensitive(data, "steps");
    cJSON *heart = cJSON_GetObjectItemCaseSensitive(data, "heart_rate");
    cJSON *battery = cJSON_GetObjectItemCaseSensitive(data, "battery");
    cJSON *temperature = cJSON_GetObjectItemCaseSensitive(data, "temperature_c");
    bool valid = cJSON_IsNumber(steps) && cJSON_IsNumber(heart) &&
                 cJSON_IsNumber(battery) && cJSON_IsNumber(temperature);
    if (valid) {
        state->steps = static_cast<uint32_t>(steps->valuedouble);
        state->heart_rate = static_cast<uint8_t>(heart->valuedouble);
        state->battery = static_cast<uint8_t>(battery->valuedouble);
        state->temperature_c = static_cast<int8_t>(temperature->valuedouble);
        jsonString(data, "time", state->time, sizeof(state->time));
        jsonString(data, "date", state->date, sizeof(state->date));
        jsonString(data, "weather", state->weather, sizeof(state->weather));
        jsonString(data, "ai_message", state->ai_message, sizeof(state->ai_message));
    }
    return valid;
}
} // namespace

bool WatchClient::fetch(WatchState& state)
{
    HttpGet request{config::BackendUrl, 3000};
    const auto err = request.perform();
    const int status = request.status();
    const bool ok = err == ESP_OK && status >= 200 && status < 300 &&
                    request.body() && parseState(request.body(), &state);
    if (!ok) {
        ESP_LOGW("aiwatch.app", "state refresh failed: %s (HTTP %d)", esp_err_to_name(err), status);
    }
    return ok;
}
} // namespace aiwatch
