#pragma once
#include <cstdint>

namespace aiwatch {
enum class MqChatDelivery : std::uint8_t { Received, Waiting, Broker, Delivered, Failed };
struct MqChatMessage {
    char peer[37]{}, id[37]{}, text[513]{};
    std::uint64_t time{};
    unsigned age{}, count{}, offset{}, total{};
    bool outgoing{}, loaded{};
    MqChatDelivery delivery{};
};
enum class MqChatFriendship : std::uint8_t { Incoming, Outgoing, Accepted, Declined };
struct MqChatPeer {
    char uuid[37]{};
    char name[97]{};
    char last_text[161]{}; // Preview only; never splits a UTF-8 character.
    MqChatFriendship state{};
    std::uint64_t received_count{};
    bool pending_send{};
    bool broker_acked{};
};
struct MqChatSnapshot {
    char uuid[37]{}, code[14]{}, name[97]{};
    MqChatPeer peers[4]{};
    unsigned peer_count{};
    bool initialized{}, connected{}, ready{}, failed{};
    std::uint32_t version{};
    std::uint32_t delivered_count{};
    char feedback[97]{};
    std::uint32_t result_version{};
    std::uint32_t send_version{};
    char send_peer[37]{};
    bool send_saved{}; // True only after outgoing history and outbox were committed.
    MqChatMessage message{};
};
// Copy snapshots across tasks. Commands only enqueue; success means accepted
// into the queue, not completed. Implementations never call LVGL.
class MqChatService {
public:
    virtual ~MqChatService() = default;
    virtual MqChatSnapshot snapshot() = 0;
    virtual bool addFriend(const char* code_or_uuid) = 0;
    virtual bool accept(const char* uuid) = 0;
    virtual bool decline(const char* uuid) = 0;
    virtual bool send(const char* uuid, const char* utf8) = 0;
    // Nonblocking request: newest=age 0; text is returned in UTF-8 safe chunks.
    virtual bool history(const char* uuid, unsigned age, unsigned offset = 0) = 0;
};
} // namespace aiwatch
