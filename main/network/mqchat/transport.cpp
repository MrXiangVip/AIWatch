#include "network/mqchat/transport.hpp"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <cstring>
#include <new>

namespace aiwatch::mqchat {
Transport::~Transport()
{
    if (client_) esp_mqtt_client_destroy(client_);
    delete receiving_;
}
bool Transport::start(const char* uri, const char* ca, const std::string& id,
                      const std::string& topic, const Bytes& will, Listener listener, void* context)
{
    if (client_ || !uri || std::strncmp(uri, "mqtts://", 8)) return false;
    listener_ = listener; context_ = context;
    esp_mqtt_client_config_t config{};
    config.broker.address.uri = uri;
    if (ca && *ca) config.broker.verification.certificate = ca;
    else config.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    config.credentials.client_id = id.c_str();
    config.session.protocol_ver = MQTT_PROTOCOL_V_3_1_1;
    config.session.keepalive = 30;
    config.session.last_will.topic = topic.c_str();
    config.session.last_will.msg = reinterpret_cast<const char*>(will.data());
    config.session.last_will.msg_len = will.size();
    config.session.last_will.qos = 1; config.session.last_will.retain = true;
    config.network.reconnect_timeout_ms = 5000;
    config.network.timeout_ms = 8000;
    config.buffer.size = 1024; config.buffer.out_size = 1024;
    config.outbox.limit = 20 * 1024;
    config.task.stack_size = 6144;
    client_ = esp_mqtt_client_init(&config);
    return client_ && esp_mqtt_client_register_event(client_, MQTT_EVENT_ANY, eventEntry, this) == ESP_OK &&
        esp_mqtt_client_start(client_) == ESP_OK;
}
int Transport::subscribe(const std::string& topic) { return esp_mqtt_client_subscribe(client_, topic.c_str(), 1); }
void Transport::unsubscribe(const std::string& topic) { esp_mqtt_client_unsubscribe(client_, topic.c_str()); }
int Transport::publish(const std::string& topic, const Bytes& bytes, bool retained)
{
    return esp_mqtt_client_enqueue(client_, topic.c_str(), bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()),
        bytes.size(), 1, retained, true);
}
void Transport::eventEntry(void* arg, esp_event_base_t, int32_t, void* data)
{
    static_cast<Transport*>(arg)->event(static_cast<esp_mqtt_event_handle_t>(data));
}
void Transport::emit(TransportEvent* event) { if (event) listener_(context_, event); }
void Transport::event(esp_mqtt_event_handle_t e)
{
    if (e->event_id == MQTT_EVENT_DATA) {
        if (!e->current_data_offset) {
            delete receiving_; receiving_ = nullptr;
            if (e->total_data_len <= 0 || e->total_data_len > static_cast<int>(MaxEnvelope) || e->topic_len <= 0 || e->topic_len > 192) return;
            // Leave space for signature verification, plaintext and NVS copies.
            // No application receipt is produced when a frame cannot be admitted.
            const auto required = 32768U + 4U * static_cast<unsigned>(e->total_data_len);
            if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < required) {
                ESP_LOGW("aiwatch.mqchat", "Receive deferred: insufficient heap"); return;
            }
            receiving_ = new (std::nothrow) TransportEvent{TransportEvent::Type::Message};
            if (!receiving_) return;
            receiving_->topic.assign(e->topic, e->topic_len); receiving_->retained = e->retain;
        }
        if (!receiving_) return;
        if (e->current_data_offset != static_cast<int>(receiving_->bytes.size()) || e->data_len < 0 ||
            receiving_->bytes.size() + e->data_len > static_cast<std::size_t>(e->total_data_len)) {
            delete receiving_; receiving_ = nullptr; return;
        }
        receiving_->bytes.insert(receiving_->bytes.end(), e->data, e->data + e->data_len);
        if (receiving_->bytes.size() == static_cast<std::size_t>(e->total_data_len)) {
            auto* complete = receiving_; receiving_ = nullptr; emit(complete);
        }
        return;
    }
    TransportEvent::Type type;
    switch (e->event_id) {
    case MQTT_EVENT_CONNECTED: type = TransportEvent::Type::Connected; break;
    case MQTT_EVENT_DISCONNECTED:
        delete receiving_; receiving_ = nullptr; type = TransportEvent::Type::Disconnected; break;
    case MQTT_EVENT_SUBSCRIBED: type = TransportEvent::Type::Subscribed; break;
    case MQTT_EVENT_PUBLISHED: type = TransportEvent::Type::Published; break;
    default: return;
    }
    auto* out = new (std::nothrow) TransportEvent{type};
    if (out) out->id = e->msg_id;
    emit(out);
}
} // namespace aiwatch::mqchat
