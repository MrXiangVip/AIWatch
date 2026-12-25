#include "network/mqchat/session.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_netif_sntp.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <memory>
#include <new>
#include <ctime>

#if CONFIG_AIWATCH_MQCHAT_PROBE
#include "mqchat_probe_vectors.hpp"
#endif

namespace aiwatch::mqchat {
namespace {
constexpr char Tag[] = "aiwatch.mqchat";
std::uint64_t now() { return static_cast<std::uint64_t>(std::time(nullptr)) * 1000; }
template<std::size_t N> void copy(char (&out)[N], const std::string& text)
{
    auto n = std::min(text.size(), N - 1);
    while (n && n < text.size() && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80) --n;
    std::memcpy(out, text.data(), n); out[n] = 0;
}
}
bool Session::start()
{
    if (mutex_) return false;
    // Four peers can produce nine SUBACKs plus queued control/chat PUBACKs
    // during reconnect. These small events must fit alongside retained data.
    mutex_ = xSemaphoreCreateMutex(); events_ = xQueueCreate(24, sizeof(TransportEvent*));
    commands_ = xQueueCreate(2, sizeof(Command*));
    alive_ = true;
    if (mutex_ && events_ && commands_ && xTaskCreate(taskEntry, "mqchat", 12288, this, 2, nullptr) == pdPASS) return true;
    if (commands_) vQueueDelete(commands_);
    if (events_) vQueueDelete(events_);
    if (mutex_) vSemaphoreDelete(mutex_);
    commands_ = events_ = nullptr; mutex_ = nullptr; alive_ = false; return false;
}
void Session::taskEntry(void* arg) {
    auto& self = *static_cast<Session*>(arg); self.loop(); self.alive_ = false;
    Command* command{};
    while (xQueueReceive(self.commands_, &command, 0) == pdTRUE) delete command;
    vTaskDelete(nullptr);
}
MqChatSnapshot Session::snapshot()
{
    MqChatSnapshot out{};
    if (mutex_ && xSemaphoreTake(mutex_, portMAX_DELAY) == pdTRUE) {
        out = snapshot_; xSemaphoreGive(mutex_);
    } return out;
}
bool Session::enqueue(Command::Type type, const char* peer, const char* text)
{
    if (!alive_ || !commands_ || !peer || !text || std::strlen(peer) > 36 || std::strlen(text) > MaxTextBytes) return false;
    auto* cmd = new (std::nothrow) Command{type, peer, text}; if (!cmd) return false;
    if (xQueueSend(commands_, &cmd, 0) == pdTRUE) return true;
    delete cmd; return false;
}
bool Session::addFriend(const char* peer) { return enqueue(Command::Add, peer); }
bool Session::accept(const char* peer) { return enqueue(Command::Accept, peer); }
bool Session::decline(const char* peer) { return enqueue(Command::Decline, peer); }
bool Session::send(const char* peer, const char* text) { return enqueue(Command::Send, peer, text); }
bool Session::history(const char* peer, unsigned age, unsigned offset)
{
    if (!alive_ || !commands_ || !peer || !validUuid(peer) || age >= HistoryLimit || offset > MaxTextBytes) return false;
    auto* cmd = new (std::nothrow) Command{Command::History, peer, "", age, offset};
    if (!cmd) return false;
    if (xQueueSend(commands_, &cmd, 0) == pdTRUE) return true;
    delete cmd; return false;
}
void Session::eventEntry(void* arg, TransportEvent* event)
{
    auto& self = *static_cast<Session*>(arg);
    if (xQueueSend(self.events_, &event, pdMS_TO_TICKS(1000)) != pdTRUE) {
        delete event; self.overflow_ = true;
    }
}
void Session::feedback(const char* text) { feedback_ = text; ++result_version_; }
void Session::fail(const char* reason) { failed_ = true; feedback(reason); ESP_LOGE(Tag, "%s", reason); }
void Session::publishSnapshot()
{
    MqChatSnapshot next{}; copy(next.uuid, identity_.profile.uuid); copy(next.code, shortCode(identity_.profile.uuid));
    copy(next.name, identity_.profile.name); next.initialized = !identity_.profile.uuid.empty();
    next.connected = connected_; next.ready = ready_; next.failed = failed_; next.delivered_count = delivered_count_;
    copy(next.feedback, feedback_); next.result_version = result_version_;
    next.send_version = send_version_; copy(next.send_peer, send_peer_); next.send_saved = send_saved_;
    for (unsigned i = 0; i < MaxContacts; ++i) {
        Contact c; bool exists{}; if (!store_.load(i, c, exists)) { fail("Contact read failed"); next.failed = true; break; }
        if (!exists) continue;
        auto& p = next.peers[next.peer_count++]; copy(p.uuid, c.profile.uuid); copy(p.name, c.profile.name);
        copy(p.last_text, c.last_text); p.state = static_cast<MqChatFriendship>(c.state);
        p.received_count = c.received_count; p.pending_send = !c.outgoing.empty(); p.broker_acked = c.broker_acked;
    }
    if (!view_peer_.empty()) {
        auto& m = next.message; copy(m.peer, view_peer_); m.age = view_age_; m.offset = view_offset_;
        Contact c; const int slot = find(view_peer_, c); HistoryRecord h;
        if (slot >= 0 && store_.history(slot, view_age_, h, m.count) && !h.id.empty()) {
            m.loaded = true; copy(m.id, h.id); m.time = h.time; m.outgoing = h.outgoing;
            m.delivery = static_cast<MqChatDelivery>(h.delivery); m.total = h.text.size();
            auto offset = std::min<std::size_t>(view_offset_, h.text.size());
            while (offset && offset < h.text.size() && (static_cast<unsigned char>(h.text[offset]) & 0xc0) == 0x80) --offset;
            m.offset = offset; copy(m.text, h.text.substr(offset));
            // The durable outbox is authoritative after a reset between commits.
            if (m.outgoing && c.outgoing_id == h.id) m.delivery = c.broker_acked ? MqChatDelivery::Broker : MqChatDelivery::Waiting;
            else if (m.outgoing && (m.delivery == MqChatDelivery::Waiting || m.delivery == MqChatDelivery::Broker)) m.delivery = MqChatDelivery::Failed;
        }
    }
    xSemaphoreTake(mutex_, portMAX_DELAY); next.version = snapshot_.version + 1; snapshot_ = next; xSemaphoreGive(mutex_);
}
bool Session::packet(const char* type, const std::string& to, const std::string& ref,
                     const std::string& body, std::string& id, Bytes& bytes)
{
    id = newUuid(); Envelope e; e.type = type; e.id = id; e.to = to; e.ref = ref; e.body = body; e.time = now();
    return encode(identity_, e, bytes);
}
int Session::find(const std::string& uuid, Contact& contact, bool empty_slot)
{
    int vacant = -1;
    for (unsigned i = 0; i < MaxContacts; ++i) {
        Contact c; bool exists{}; if (!store_.load(i, c, exists)) { fail("Contact read failed"); return -1; }
        if (!exists && vacant < 0) vacant = i;
        if (exists && c.profile.uuid == uuid) { contact = std::move(c); return i; }
    }
    return empty_slot ? vacant : -1;
}
bool Session::control(Contact& c, const char* type, const std::string& ref)
{
    c.control_retained = std::strcmp(type, "DELIVERED") != 0;
    return packet(type, c.profile.uuid, ref, "", c.control_id, c.control);
}
void Session::subscribe(const Contact& c)
{
    if (c.state == Friendship::Declined) return;
    subscriptions_.push_back(transport_.subscribe(statusTopic(c.profile.uuid)));
    if (c.state == Friendship::Accepted) subscriptions_.push_back(transport_.subscribe(roomTopic(identity_.profile.uuid, c.profile.uuid)));
    ready_ = false;
}
void Session::announce()
{
    std::string id; Bytes bytes;
    if (packet("PROFILE", "", "", "", id, bytes)) transport_.publish(directoryTopic(shortCode(identity_.profile.uuid)), bytes, true);
    if (packet("PRESENCE", "", session_id_, "online", id, bytes)) transport_.publish(statusTopic(identity_.profile.uuid), bytes, true);
}
void Session::flush()
{
    if (!ready_) return;
    for (unsigned i = 0; i < MaxContacts; ++i) {
        Contact c; bool exists{}; if (!store_.load(i, c, exists)) { fail("Contact read failed"); return; }
        if (!exists) continue;
        if (!c.control.empty() && controls_[i].id != c.control_id) {
            // Receipts use the room; retained friendship commands use the inbox.
            const auto topic = c.control_retained ? inboxTopic(c.profile.uuid, identity_.profile.uuid)
                : roomTopic(identity_.profile.uuid, c.profile.uuid);
            const int mid = transport_.publish(topic, c.control, c.control_retained);
            if (mid >= 0) controls_[i] = {mid, c.control_id};
        }
        if (c.state == Friendship::Accepted && !c.outgoing.empty() && chats_[i].id != c.outgoing_id) {
            const int mid = transport_.publish(roomTopic(identity_.profile.uuid, c.profile.uuid), c.outgoing, false);
            if (mid >= 0) chats_[i] = {mid, c.outgoing_id};
        }
    }
}
void Session::command(const Command& cmd)
{
    if (cmd.type == Command::History) { view_peer_ = cmd.peer; view_age_ = cmd.age; view_offset_ = cmd.offset; return; }
    if (std::time(nullptr) < 1700000000) { fail("Waiting for clock synchronization"); return; }
    if (cmd.type == Command::Add) {
        if (!connected_ || !lookup_code_.empty()) { fail("Friend lookup unavailable"); return; }
        std::string code = cmd.peer;
        if (validUuid(code)) { lookup_uuid_ = code; code = shortCode(code); }
        else lookup_uuid_.clear();
        if (code.size() != 13 || code.find_first_not_of("0123456789ABCDEFGHJKMNPQRSTVWXYZ") != std::string::npos || code == shortCode(identity_.profile.uuid)) {
            fail("Invalid friend code"); return;
        }
        Contact free_contact;
        if (find("", free_contact, true) < 0 && (lookup_uuid_.empty() || find(lookup_uuid_, free_contact) < 0)) { fail("Contact limit reached (4)"); return; }
        lookup_code_ = code; lookup_until_ = esp_timer_get_time() + 10000000;
        feedback("Looking up friend...");
        if (transport_.subscribe(directoryTopic(code)) < 0) { lookup_code_.clear(); fail("Friend lookup subscription failed"); }
        return;
    }
    Contact c; const auto slot = find(cmd.peer, c); if (slot < 0) { fail("Unknown contact"); return; }
    if (cmd.type == Command::Accept || cmd.type == Command::Decline) {
        if (c.state != Friendship::Incoming) { fail("No incoming request"); return; }
        const bool accepted = cmd.type == Command::Accept;
        c.state = accepted ? Friendship::Accepted : Friendship::Declined;
        if (!control(c, accepted ? "ACCEPT" : "REJECT", c.request) || !store_.save(slot, c)) { fail("Cannot persist friend response"); return; }
        if (connected_ && accepted) subscribe(c);
        feedback(accepted ? "Friend accepted" : "Friend request declined");
    } else if (cmd.type == Command::Send) {
        if (c.state != Friendship::Accepted || !c.outgoing.empty()) { fail("Contact not accepted or send slot full"); return; }
        if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < 32768U + cmd.text.size() * 8U) {
            fail("Insufficient heap for this message"); return;
        }
        std::string encrypted;
        if (!encrypt(c.profile, cmd.text, encrypted) || !packet("CHAT", c.profile.uuid, "", encrypted, c.outgoing_id, c.outgoing)) { fail("Cannot encode chat"); return; }
        HistoryRecord h; h.id = c.outgoing_id; h.text = cmd.text; h.outgoing = true; h.time = now(); h.delivery = 1;
        if (!store_.append(slot, h)) { fail("Cannot persist outgoing history"); return; }
        c.broker_acked = false;
        if (!store_.save(slot, c)) { fail("Cannot persist outgoing chat"); return; }
        send_saved_ = true;
        feedback("Saved; waiting for peer delivery");
    }
    failed_ = false; flush();
}
void Session::receive(const TransportEvent& event)
{
    Envelope e; if (!decode(event.bytes, e) || e.from.uuid == identity_.profile.uuid) return;
    Contact c; int slot = find(e.from.uuid, c, true); if (slot < 0) return;
    const bool known = !c.profile.uuid.empty();
    if (known && c.profile.key != e.from.key) return; // Pin the first observed friend key.
    if (!lookup_code_.empty() && event.topic == directoryTopic(lookup_code_) && e.type == "PROFILE" &&
        shortCode(e.from.uuid) == lookup_code_ && (lookup_uuid_.empty() || lookup_uuid_ == e.from.uuid)) {
        transport_.unsubscribe(event.topic); lookup_code_.clear(); lookup_uuid_.clear();
        if (known && c.state == Friendship::Accepted) { feedback("Already a friend"); return; }
        c.profile = e.from; c.state = Friendship::Outgoing; c.request = newUuid();
        Envelope request; request.type = "REQUEST"; request.id = c.request; request.to = c.profile.uuid;
        request.ref = c.request; request.time = now(); c.control_id = c.request; c.control_retained = true;
        if (!encode(identity_, request, c.control) || !store_.save(slot, c)) { fail("Cannot persist friend request"); return; }
        subscribe(c); feedback("Friend request sent"); ESP_LOGI(Tag, "friend_request=outgoing"); return;
    }
    if (e.to != identity_.profile.uuid) return;
    if (event.topic == inboxTopic(identity_.profile.uuid, e.from.uuid)) {
        if (e.type == "REQUEST" && e.id == e.ref) {
            if (known && c.state == Friendship::Accepted) {
                c.request = e.ref; if (!control(c, "ACCEPT", c.request)) return;
            } else if (!known || c.request != e.ref) {
                c.profile = e.from; c.state = Friendship::Incoming; c.request = e.ref;
                c.control.clear(); c.control_id.clear();
            } else return;
            if (!store_.save(slot, c)) { fail("Cannot persist incoming request"); return; }
            subscribe(c); ESP_LOGI(Tag, "friend_request=incoming");
        } else if (known && c.state == Friendship::Outgoing && c.request == e.ref && (e.type == "ACCEPT" || e.type == "REJECT")) {
            c.state = e.type == "ACCEPT" ? Friendship::Accepted : Friendship::Declined;
            c.control.clear(); c.control_id.clear();
            if (!store_.save(slot, c)) { fail("Cannot persist friendship"); return; }
            transport_.publish(inboxTopic(e.from.uuid, identity_.profile.uuid), {}, true);
            subscribe(c); ESP_LOGI(Tag, "friend_accepted=%u", c.state == Friendship::Accepted);
        }
        return;
    }
    if (!known || c.state != Friendship::Accepted || event.retained || event.topic != roomTopic(identity_.profile.uuid, c.profile.uuid)) return;
    if (e.type == "CHAT") {
        std::string text; if (!decrypt(identity_, e.body, text)) return;
#if CONFIG_AIWATCH_MQCHAT_PROBE
        if (e.from.uuid == probe::Uuid && text == probe::Reply) ESP_LOGI(Tag, "JAVA_REPLY_FULL_TEXT_OK bytes=%u", static_cast<unsigned>(text.size()));
#endif
        const bool duplicate = std::find(c.received_ids.begin(), c.received_ids.end(), e.id) != c.received_ids.end();
        if (!duplicate) {
            HistoryRecord h; h.id = e.id; h.text = text; h.time = e.time;
            if (!store_.append(slot, h)) { fail("Cannot persist incoming history"); return; }
            std::rotate(c.received_ids.begin(), c.received_ids.begin() + 1, c.received_ids.end());
            c.received_ids.back() = e.id; c.last_text = std::move(text); ++c.received_count;
        }
        if (!control(c, "DELIVERED", e.id) || !store_.save(slot, c)) { fail("Cannot persist received chat"); return; }
        ESP_LOGI(Tag, "chat_received=%llu duplicate=%u", c.received_count, duplicate);
    } else if (e.type == "DELIVERED" && !c.outgoing.empty() && e.ref == c.outgoing_id) {
        if (!store_.delivery(slot, e.ref, 3)) { fail("Cannot persist history delivery"); return; }
        c.outgoing.clear(); c.outgoing_id.clear(); c.broker_acked = false;
        if (!store_.save(slot, c)) { fail("Cannot persist delivery"); return; }
        chats_[slot] = {}; ++delivered_count_;
        ESP_LOGI(Tag, "chat_delivered=%lu heap_free=%lu heap_min=%lu worker_stack_free=%u",
            static_cast<unsigned long>(delivered_count_), static_cast<unsigned long>(esp_get_free_heap_size()),
            static_cast<unsigned long>(esp_get_minimum_free_heap_size()), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    }
}
void Session::event(const TransportEvent& e)
{
    if (e.type == TransportEvent::Type::Connected) {
        connected_ = true; ready_ = false; subscriptions_.clear(); controls_ = {}; chats_ = {};
        subscriptions_.push_back(transport_.subscribe(inboxTopic(identity_.profile.uuid, "+")));
        for (unsigned i = 0; i < MaxContacts; ++i) { Contact c; bool exists{};
            if (!store_.load(i, c, exists)) { fail("Contact read failed"); return; }
            if (exists) subscribe(c);
        }
        ESP_LOGI(Tag, "mqtt_connected=1 heap_free=%lu heap_min=%lu", static_cast<unsigned long>(esp_get_free_heap_size()), static_cast<unsigned long>(esp_get_minimum_free_heap_size()));
    } else if (e.type == TransportEvent::Type::Disconnected) {
        connected_ = ready_ = false; subscriptions_.clear(); lookup_code_.clear(); lookup_uuid_.clear(); controls_ = {}; chats_ = {};
    } else if (e.type == TransportEvent::Type::Subscribed) {
        subscriptions_.erase(std::remove(subscriptions_.begin(), subscriptions_.end(), e.id), subscriptions_.end());
        if (connected_ && subscriptions_.empty() && !ready_) { ready_ = true; announce(); }
    } else if (e.type == TransportEvent::Type::Message) receive(e);
    else if (e.type == TransportEvent::Type::Published) {
        for (unsigned i = 0; i < MaxContacts; ++i) {
            const bool control_ack = controls_[i].mid == e.id && !controls_[i].id.empty();
            const bool chat_ack = chats_[i].mid == e.id && !chats_[i].id.empty();
            if (!control_ack && !chat_ack) continue;
            Contact c; bool exists{}; if (!store_.load(i, c, exists) || !exists) { fail("PUBACK contact read failed"); continue; }
            if (control_ack && c.control_id == controls_[i].id) { c.control.clear(); c.control_id.clear(); }
            if (chat_ack && c.outgoing_id == chats_[i].id && !c.broker_acked) {
                if (!store_.delivery(i, c.outgoing_id, 2)) { fail("Cannot persist history PUBACK"); continue; }
                c.broker_acked = true; ESP_LOGI(Tag, "chat_broker_acked=1");
            }
            if (!store_.save(i, c)) fail("Cannot persist PUBACK");
            if (control_ack) controls_[i] = {};
        }
    }
    flush(); publishSnapshot();
}
void Session::loop()
{
    if (!store_.open() || !store_.identity(identity_)) { fail("Identity/storage initialization failed; data was not erased"); publishSnapshot(); return; }
    session_id_ = newUuid(); publishSnapshot();
    ESP_LOGI(Tag, "identity_ready code=%s", shortCode(identity_.profile.uuid).c_str());
    if (std::strncmp(CONFIG_AIWATCH_MQCHAT_BROKER_URI, "mqtts://", 8)) {
        fail("Configure an explicit mqtts:// broker URI"); publishSnapshot(); return;
    }
    while (!network_.waitUntilReady(pdMS_TO_TICKS(1000))) drainCommand();
    // Certificate verification needs real UTC. Probe builds set a test time before start.
    if (std::time(nullptr) < 1700000000) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        if (esp_netif_sntp_init(&config) != ESP_OK) { fail("Cannot start time synchronization"); publishSnapshot(); return; }
        while (std::time(nullptr) < 1700000000) { drainCommand(); vTaskDelay(pdMS_TO_TICKS(1000)); }
    }
    Bytes will; std::string will_id;
    if (!packet("PRESENCE", "", session_id_, "offline", will_id, will)) { fail("Cannot encode presence"); publishSnapshot(); return; }
    const char* ca = nullptr;
#if CONFIG_AIWATCH_MQCHAT_PROBE
    ca = probe::Ca;
#endif
    if (!transport_.start(CONFIG_AIWATCH_MQCHAT_BROKER_URI, ca, "mqp" + identity_.profile.uuid,
                          statusTopic(identity_.profile.uuid), will, eventEntry, this)) {
        fail("Cannot start MQTT TLS transport"); publishSnapshot(); return;
    }
    for (;;) {
        if (overflow_.exchange(false)) { fail("MQTT event queue overflow; restart required"); ready_ = false; publishSnapshot(); return; }
        TransportEvent* raw{};
        if (xQueueReceive(events_, &raw, pdMS_TO_TICKS(100)) == pdTRUE) { std::unique_ptr<TransportEvent> e(raw); event(*e); }
        drainCommand();
        const auto tick = esp_timer_get_time();
        if (!lookup_code_.empty() && tick > lookup_until_) { transport_.unsubscribe(directoryTopic(lookup_code_)); lookup_code_.clear(); lookup_uuid_.clear(); fail("Friend lookup timed out"); publishSnapshot(); }
        if (ready_ && tick - last_tick_ > 10000000) { last_tick_ = tick; chats_ = {}; announce(); flush(); publishSnapshot(); }
    }
}
void Session::drainCommand()
{
    Command* raw{};
    if (xQueueReceive(commands_, &raw, 0) == pdTRUE) {
        std::unique_ptr<Command> cmd(raw);
        if (cmd->type == Command::Send) send_saved_ = false;
        command(*cmd);
        if (cmd->type == Command::Send) { ++send_version_; send_peer_ = cmd->peer; }
        publishSnapshot();
    }
}
} // namespace aiwatch::mqchat
