#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "esp_http_client.h"
#include "cJSON.h"

namespace aiwatch {
struct JsonDeleter { void operator()(cJSON* value) const { cJSON_Delete(value); } };
using JsonDocument = std::unique_ptr<cJSON, JsonDeleter>;

// One synchronous request. Client and receive memory are released on every exit path.
class HttpGet final {
public:
    HttpGet(const char* url, int timeout_ms, std::size_t limit = 64 * 1024)
        : limit_(limit) {
        esp_http_client_config_t config{};
        config.url = url;
        config.timeout_ms = timeout_ms;
        config.event_handler = onEvent;
        config.user_data = this;
        client_ = esp_http_client_init(&config);
    }
    ~HttpGet() {
        if (client_) esp_http_client_cleanup(client_);
        std::free(data_);
    }
    HttpGet(const HttpGet&) = delete;
    HttpGet& operator=(const HttpGet&) = delete;
    explicit operator bool() const { return client_ != nullptr; }
    esp_err_t perform() {
        length_ = 0;
        receive_error_ = ESP_OK;
        if (data_) data_[0] = '\0';
        if (!client_) return ESP_ERR_NO_MEM;
        const auto result = esp_http_client_perform(client_);
        return receive_error_ == ESP_OK ? result : receive_error_;
    }
    int status() const { return client_ ? esp_http_client_get_status_code(client_) : 0; }
    const char* body() const { return data_; }
private:
    static esp_err_t onEvent(esp_http_client_event_t* event) {
        auto& self = *static_cast<HttpGet*>(event->user_data);
        if (event->event_id != HTTP_EVENT_ON_DATA || !event->data || event->data_len <= 0)
            return ESP_OK;
        if (self.receive_error_ != ESP_OK) return self.receive_error_;
        const auto count = static_cast<std::size_t>(event->data_len);
        if (count > self.limit_ - self.length_)
            return self.receive_error_ = ESP_ERR_INVALID_SIZE;
        const auto required = self.length_ + count + 1;
        if (required > self.capacity_) {
            const auto capacity = std::min(self.limit_ + 1,
                std::max(required, self.capacity_ ? self.capacity_ * 2 : std::size_t{512}));
            auto* next = static_cast<char*>(std::realloc(self.data_, capacity));
            if (!next) return self.receive_error_ = ESP_ERR_NO_MEM;
            self.data_ = next;
            self.capacity_ = capacity;
        }
        std::memcpy(self.data_ + self.length_, event->data, count);
        self.length_ += count;
        self.data_[self.length_] = '\0';
        return ESP_OK;
    }
    std::size_t limit_;
    esp_http_client_handle_t client_{};
    char* data_{};
    std::size_t length_{};
    std::size_t capacity_{};
    esp_err_t receive_error_{ESP_OK};
};
} // namespace aiwatch
