#pragma once
#include "network/mqchat/protocol.hpp"
#include "nvs.h"
#include <array>

namespace aiwatch::mqchat {
constexpr unsigned MaxContacts = 4;
constexpr unsigned HistoryLimit = 8;
struct HistoryRecord {
    std::uint64_t sequence{}, time{};
    std::string id, text;
    bool outgoing{};
    unsigned delivery{};
};
enum class Friendship : std::uint8_t { Incoming, Outgoing, Accepted, Declined };
struct Contact {
    Profile profile;
    Friendship state{Friendship::Incoming};
    std::string request;
    Bytes control; // Friend response/request or receipt, removed only on MQTT PUBACK.
    std::string control_id;
    bool control_retained{};
    Bytes outgoing; // CHAT remains durable until peer DELIVERED, not merely PUBACK.
    std::string outgoing_id;
    bool broker_acked{};
    std::array<std::string, 8> received_ids{};
    std::string last_text;
    std::uint64_t received_count{};
};
// Single worker owns this store. No automatic erase on initialization errors.
class Store {
public:
    ~Store();
    bool open();
    bool identity(Identity& identity);
    bool load(unsigned slot, Contact& contact, bool& exists);
    bool save(unsigned slot, const Contact& contact);
    bool append(unsigned slot, const HistoryRecord& record);
    bool delivery(unsigned slot, const std::string& id, unsigned state);
    bool history(unsigned slot, unsigned age, HistoryRecord& record, unsigned& count);
private:
    nvs_handle_t handle_{};
    nvs_handle_t history_{};
    bool historyRead(unsigned slot, unsigned index, HistoryRecord& record, bool& exists);
    bool historyWrite(unsigned slot, unsigned index, const HistoryRecord& record);
    bool read(const char* key, Bytes& bytes, bool& exists, std::size_t limit);
    bool write(const char* key, const Bytes& bytes);
};
} // namespace aiwatch::mqchat
