#pragma once
#include "framework/services/mqchat_service.hpp"
#include "network/network_manager.hpp"
#include "network/mqchat/transport.hpp"
#include "storage/mqchat/store.hpp"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <atomic>

namespace aiwatch::mqchat {
class Session final : public MqChatService {
public:
    explicit Session(NetworkManager& network) : network_(network) {}
    // Application-lifetime object; no runtime teardown while tasks are running.
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    bool start();
    MqChatSnapshot snapshot() override;
    bool addFriend(const char*) override;
    bool accept(const char*) override;
    bool decline(const char*) override;
    bool send(const char*, const char*) override;
    bool history(const char*, unsigned age, unsigned offset = 0) override;
private:
    struct Command { enum Type { Add, Accept, Decline, Send, History } type; std::string peer, text; unsigned age{}, offset{}; };
    static void taskEntry(void*);
    static void eventEntry(void*, TransportEvent*);
    void loop();
    void event(const TransportEvent&);
    void command(const Command&);
    void receive(const TransportEvent&);
    void announce();
    void flush();
    void subscribe(const Contact&);
    void publishSnapshot();
    void drainCommand();
    bool packet(const char* type, const std::string& to, const std::string& ref,
                const std::string& body, std::string& id, Bytes& bytes);
    bool control(Contact&, const char* type, const std::string& ref);
    int find(const std::string& uuid, Contact& contact, bool empty_slot = false);
    bool enqueue(Command::Type, const char* peer, const char* text = "");
    void fail(const char* reason);
    void feedback(const char* text);
    NetworkManager& network_;
    Store store_;
    Identity identity_;
    Transport transport_;
    QueueHandle_t events_{}, commands_{};
    SemaphoreHandle_t mutex_{};
    MqChatSnapshot snapshot_{};
    std::atomic<bool> overflow_{false};
    std::atomic<bool> alive_{false};
    bool connected_{}, ready_{}, failed_{};
    std::string session_id_, lookup_code_, lookup_uuid_;
    std::int64_t lookup_until_{}, last_tick_{};
    std::vector<int> subscriptions_;
    struct Flight { int mid{}; std::string id; };
    std::array<Flight, MaxContacts> controls_{}, chats_{};
    std::uint32_t delivered_count_{};
    std::uint32_t result_version_{};
    std::uint32_t send_version_{};
    std::string send_peer_;
    bool send_saved_{};
    std::string feedback_, view_peer_;
    unsigned view_age_{}, view_offset_{};
};
} // namespace aiwatch::mqchat
