#include "network/remote_input.hpp"
#include "network/http_get.hpp"
#include "esp_log.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>

namespace aiwatch {

#if CONFIG_AIWATCH_INPUT_REMOTE_ENABLE

static const char *TAG = "aiwatch.input_remote";

InputAction RemoteInput::parseAction(const char *action)
{
    if (action == nullptr) {
        return InputAction::Back;
    }
    if (strcmp(action, "home") == 0) {
        return InputAction::Home;
    }
    if (strcmp(action, "voice") == 0) {
        return InputAction::Voice;
    }
    if (strcmp(action, "app_command") == 0) return InputAction::AppCommand;
    if (strcmp(action, "app_open") == 0 || strcmp(action, "app") == 0 ||
        strcmp(action, "open_app") == 0) {
        return InputAction::AppOpen;
    }
    return InputAction::Back;
}

InputPhase RemoteInput::parsePhase(const char *phase, InputAction action)
{
    if (phase != nullptr) {
        if (strcmp(phase, "press") == 0 || strcmp(phase, "down") == 0) {
            return InputPhase::Press;
        }
        if (strcmp(phase, "release") == 0 || strcmp(phase, "up") == 0) {
            return InputPhase::Release;
        }
        if (strcmp(phase, "long") == 0 || strcmp(phase, "long_press") == 0) {
            return InputPhase::Long;
        }
        if (strcmp(phase, "short") == 0 || strcmp(phase, "click") == 0 ||
            strcmp(phase, "tap") == 0) {
            return InputPhase::Short;
        }
    }

    // A one-shot button event is a short click. Voice uses press/release, but
    // a missing phase is still treated as a short activation for compatibility.
    (void)action;
    return InputPhase::Short;
}

AppId RemoteInput::parseApp(cJSON *event)
{
    cJSON *app_id = cJSON_GetObjectItemCaseSensitive(event, "app_id");
    if (cJSON_IsNumber(app_id)) {
        return static_cast<AppId>(app_id->valueint);
    }

    cJSON *app = cJSON_GetObjectItemCaseSensitive(event, "app");
    const char *name = cJSON_IsString(app) ? app->valuestring : nullptr;
    if (name == nullptr) {
        return AppId::None;
    }
    if (strcmp(name, "heart") == 0) {
        return AppId::Heart;
    }
    if (strcmp(name, "steps") == 0) {
        return AppId::Steps;
    }
    if (strcmp(name, "weather") == 0) {
        return AppId::Weather;
    }
    if (strcmp(name, "settings") == 0) {
        return AppId::Settings;
    }
    if (strcmp(name, "mqchat") == 0) return AppId::MqChat;
    return AppId::None;
}

int64_t RemoteInput::processResponse(const char *body, int64_t current_after_id)
{
    JsonDocument document{cJSON_Parse(body)};
    cJSON* root = document.get();
    if (root == nullptr) {
        ESP_LOGW(TAG, "invalid JSON input response");
        return current_after_id;
    }

    cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsObject(data)) {
        data = root;
    }

    int64_t latest_id = current_after_id;
    cJSON *latest = cJSON_GetObjectItemCaseSensitive(data, "latest_id");
    if (cJSON_IsNumber(latest)) {
        latest_id = static_cast<int64_t>(latest->valuedouble);
    }

    cJSON *events = cJSON_GetObjectItemCaseSensitive(data, "events");
    if (cJSON_IsArray(events)) {
        cJSON *item = nullptr;
        cJSON_ArrayForEach(item, events) {
            cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
            if (cJSON_IsNumber(id)) {
                int64_t event_id = static_cast<int64_t>(id->valuedouble);
                if (event_id > latest_id) {
                    latest_id = event_id;
                }
            }

            cJSON *action_json = cJSON_GetObjectItemCaseSensitive(item, "action");
            cJSON *phase_json = cJSON_GetObjectItemCaseSensitive(item, "phase");
            if (!cJSON_IsString(action_json)) {
                continue;
            }

            InputAction action = parseAction(action_json->valuestring);
            InputPhase phase = parsePhase(
                cJSON_IsString(phase_json) ? phase_json->valuestring : nullptr, action);
            AppId app_id = parseApp(item);

            InputEvent input{action, phase, app_id};
            if (action == InputAction::AppCommand) {
                const auto* command = cJSON_GetObjectItemCaseSensitive(item, "command");
                if (!cJSON_IsString(command) || std::strlen(command->valuestring) >= sizeof(input.text)) continue;
                std::strcpy(input.text, command->valuestring);
            }
            if (!input_.post(input)) {
                ESP_LOGW(TAG, "input queue full; dropping action=%s",
                         action_json->valuestring);
            }
        }
    }

    return latest_id;
}

bool RemoteInput::pollOnce(int64_t* after_id)
{
    char url[256];
    snprintf(url, sizeof(url), "%s?after_id=%lld", CONFIG_AIWATCH_INPUT_POLL_URL,
             static_cast<long long>(*after_id));
    HttpGet request{url, 2500, 4096};
    const auto err = request.perform();
    const auto status = request.status();
    const bool ok = err == ESP_OK && status >= 200 && status < 300 && request.body();
    if (ok) *after_id = processResponse(request.body(), *after_id);
    else ESP_LOGD(TAG, "poll failed: %s HTTP %d", esp_err_to_name(err), status);
    return ok;
}

void RemoteInput::taskEntry(void *arg)
{
    auto& self = *static_cast<RemoteInput*>(arg);
    // Start at -1 so the first successful poll only establishes the current
    // cursor and does not replay old button events.
    int64_t after_id = -1;
    uint32_t failure_backoff_ms = 500;

    ESP_LOGI(TAG, "virtual input polling enabled: %s", CONFIG_AIWATCH_INPUT_POLL_URL);
    while (true) {
        if (self.pollOnce(&after_id)) {
            failure_backoff_ms = 500;
            vTaskDelay(pdMS_TO_TICKS(250));
        } else {
            vTaskDelay(pdMS_TO_TICKS(failure_backoff_ms));
            if (failure_backoff_ms < 5000) {
                failure_backoff_ms *= 2;
            }
        }
    }
}

bool RemoteInput::start()
{
    BaseType_t result = xTaskCreate(taskEntry, "aiwatch_input_poll",
                                    6144, this, 3, nullptr);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create remote input task");
        return false;
    }
    return true;
}

#else

bool RemoteInput::start()
{
    return true;
}

#endif

} // namespace aiwatch
