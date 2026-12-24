#include "input_remote.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "input_manager.h"

#if CONFIG_AIWATCH_INPUT_REMOTE_ENABLE

static const char *TAG = "aiwatch.input_remote";
static const size_t MAX_RESPONSE_BYTES = 4096;

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} http_buffer_t;

static esp_err_t http_event_handler(esp_http_client_event_t *event)
{
    http_buffer_t *buffer = (http_buffer_t *)event->user_data;
    if (event->event_id != HTTP_EVENT_ON_DATA || buffer == NULL ||
        event->data == NULL || event->data_len <= 0) {
        return ESP_OK;
    }

    size_t required = buffer->length + (size_t)event->data_len + 1;
    if (required > buffer->capacity) {
        size_t new_capacity = buffer->capacity == 0 ? 1024 : buffer->capacity;
        while (new_capacity < required) {
            new_capacity *= 2;
        }
        if (new_capacity > MAX_RESPONSE_BYTES) {
            ESP_LOGW(TAG, "input poll response too large");
            return ESP_OK;
        }

        char *new_data = realloc(buffer->data, new_capacity);
        if (new_data == NULL) {
            return ESP_ERR_NO_MEM;
        }
        buffer->data = new_data;
        buffer->capacity = new_capacity;
    }

    memcpy(buffer->data + buffer->length, event->data, event->data_len);
    buffer->length += event->data_len;
    buffer->data[buffer->length] = '\0';
    return ESP_OK;
}

static input_action_t parse_action(const char *action)
{
    if (action == NULL) {
        return INPUT_ACTION_BACK;
    }
    if (strcmp(action, "home") == 0) {
        return INPUT_ACTION_HOME;
    }
    if (strcmp(action, "voice") == 0) {
        return INPUT_ACTION_VOICE;
    }
    if (strcmp(action, "app_open") == 0 || strcmp(action, "app") == 0 ||
        strcmp(action, "open_app") == 0) {
        return INPUT_ACTION_APP_OPEN;
    }
    return INPUT_ACTION_BACK;
}

static input_phase_t parse_phase(const char *phase, input_action_t action)
{
    if (phase != NULL) {
        if (strcmp(phase, "press") == 0 || strcmp(phase, "down") == 0) {
            return INPUT_PHASE_PRESS;
        }
        if (strcmp(phase, "release") == 0 || strcmp(phase, "up") == 0) {
            return INPUT_PHASE_RELEASE;
        }
        if (strcmp(phase, "long") == 0 || strcmp(phase, "long_press") == 0) {
            return INPUT_PHASE_LONG;
        }
        if (strcmp(phase, "short") == 0 || strcmp(phase, "click") == 0 ||
            strcmp(phase, "tap") == 0) {
            return INPUT_PHASE_SHORT;
        }
    }

    // A one-shot button event is a short click. Voice uses press/release, but
    // a missing phase is still treated as a short activation for compatibility.
    (void)action;
    return INPUT_PHASE_SHORT;
}

static uint8_t parse_app(cJSON *event)
{
    cJSON *app_id = cJSON_GetObjectItemCaseSensitive(event, "app_id");
    if (cJSON_IsNumber(app_id)) {
        return (uint8_t)app_id->valueint;
    }

    cJSON *app = cJSON_GetObjectItemCaseSensitive(event, "app");
    const char *name = cJSON_IsString(app) ? app->valuestring : NULL;
    if (name == NULL) {
        return INPUT_APP_NONE;
    }
    if (strcmp(name, "heart") == 0) {
        return INPUT_APP_HEART;
    }
    if (strcmp(name, "steps") == 0) {
        return INPUT_APP_STEPS;
    }
    if (strcmp(name, "weather") == 0) {
        return INPUT_APP_WEATHER;
    }
    if (strcmp(name, "settings") == 0) {
        return INPUT_APP_SETTINGS;
    }
    return INPUT_APP_NONE;
}

static int64_t process_response(const char *body, int64_t current_after_id)
{
    cJSON *root = cJSON_Parse(body);
    if (root == NULL) {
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
        latest_id = (int64_t)latest->valuedouble;
    }

    cJSON *events = cJSON_GetObjectItemCaseSensitive(data, "events");
    if (cJSON_IsArray(events)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, events) {
            cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
            if (cJSON_IsNumber(id)) {
                int64_t event_id = (int64_t)id->valuedouble;
                if (event_id > latest_id) {
                    latest_id = event_id;
                }
            }

            cJSON *action_json = cJSON_GetObjectItemCaseSensitive(item, "action");
            cJSON *phase_json = cJSON_GetObjectItemCaseSensitive(item, "phase");
            if (!cJSON_IsString(action_json)) {
                continue;
            }

            input_action_t action = parse_action(action_json->valuestring);
            input_phase_t phase = parse_phase(
                cJSON_IsString(phase_json) ? phase_json->valuestring : NULL, action);
            uint8_t app_id = parse_app(item);

            if (!input_manager_post(action, phase, app_id)) {
                ESP_LOGW(TAG, "input queue full; dropping action=%s",
                         action_json->valuestring);
            }
        }
    }

    cJSON_Delete(root);
    return latest_id;
}

static bool poll_once(int64_t *after_id)
{
    char url[256];
    snprintf(url, sizeof(url), "%s?after_id=%lld",
             CONFIG_AIWATCH_INPUT_POLL_URL, (long long)*after_id);

    http_buffer_t buffer = {0};
    esp_http_client_config_t config = {
        .url = url,
        .event_handler = http_event_handler,
        .user_data = &buffer,
        .timeout_ms = 2500,
        .disable_auto_redirect = false,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        free(buffer.data);
        return false;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    bool ok = err == ESP_OK && status >= 200 && status < 300 && buffer.data != NULL;

    if (ok) {
        *after_id = process_response(buffer.data, *after_id);
    } else {
        ESP_LOGD(TAG, "poll failed: %s HTTP %d", esp_err_to_name(err), status);
    }

    esp_http_client_cleanup(client);
    free(buffer.data);
    return ok;
}

static void input_remote_task(void *arg)
{
    (void)arg;
    // Start at -1 so the first successful poll only establishes the current
    // cursor and does not replay old button events.
    int64_t after_id = -1;
    uint32_t failure_backoff_ms = 500;

    ESP_LOGI(TAG, "virtual input polling enabled: %s", CONFIG_AIWATCH_INPUT_POLL_URL);
    while (true) {
        if (poll_once(&after_id)) {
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

bool input_remote_start(void)
{
    BaseType_t result = xTaskCreate(input_remote_task, "aiwatch_input_poll",
                                    6144, NULL, 3, NULL);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create remote input task");
        return false;
    }
    return true;
}

#else

bool input_remote_start(void)
{
    return true;
}

#endif
