#pragma once
#include "network/mqchat/protocol.hpp"
#include "mqtt_client.h"

namespace aiwatch::mqchat {
struct TransportEvent {
    enum class Type { Connected, Disconnected, Subscribed, Published, Message } type;
    explicit TransportEvent(Type kind) : type(kind) {}
    int id{};
    bool retained{};
    std::string topic;
    Bytes bytes;
};
class Transport {
public:
    using Listener = void (*)(void*, TransportEvent*); // Listener takes ownership.
    ~Transport();
    bool start(const char* uri, const char* ca, const std::string& client_id,
               const std::string& will_topic, const Bytes& will, Listener listener, void* context);
    int subscribe(const std::string& topic);
    void unsubscribe(const std::string& topic);
    int publish(const std::string& topic, const Bytes& bytes, bool retained);
private:
    static void eventEntry(void*, esp_event_base_t, int32_t, void*);
    void event(esp_mqtt_event_handle_t event);
    void emit(TransportEvent* event);
    esp_mqtt_client_handle_t client_{};
    Listener listener_{};
    void* context_{};
    TransportEvent* receiving_{};
};
} // namespace aiwatch::mqchat
