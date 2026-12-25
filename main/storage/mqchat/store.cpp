#include "storage/mqchat/store.hpp"
#include "nvs_flash.h"
#include <cstdio>
#include <algorithm>

namespace aiwatch::mqchat {
Store::~Store() { if (handle_) nvs_close(handle_); if (history_) nvs_close(history_); }
bool Store::open()
{
    return nvs_flash_init_partition("mqchat") == ESP_OK &&
        nvs_open_from_partition("mqchat", "mqchat_v1", NVS_READWRITE, &handle_) == ESP_OK &&
        nvs_flash_init_partition("mqhistory") == ESP_OK &&
        nvs_open_from_partition("mqhistory", "history_v1", NVS_READWRITE, &history_) == ESP_OK;
}
bool Store::read(const char* key, Bytes& bytes, bool& exists, std::size_t limit)
{
    std::size_t size{}; const auto error = nvs_get_blob(handle_, key, nullptr, &size);
    exists = error != ESP_ERR_NVS_NOT_FOUND;
    if (!exists) { bytes.clear(); return true; }
    if (error != ESP_OK || !size || size > limit) return false;
    bytes.resize(size); return nvs_get_blob(handle_, key, bytes.data(), &size) == ESP_OK;
}
bool Store::write(const char* key, const Bytes& bytes)
{
    return nvs_set_blob(handle_, key, bytes.data(), bytes.size()) == ESP_OK && nvs_commit(handle_) == ESP_OK;
}
bool Store::identity(Identity& id)
{
    Bytes bytes; bool exists{};
    if (!read("identity", bytes, exists, 4096)) return false;
    if (!exists) {
        if (!createIdentity(id)) return false;
        Writer w; w.number(1, 1);
        if (!w.text(id.profile.uuid) || !w.text(id.profile.name) || !w.blob(id.profile.key) || !w.blob(id.secret)) return false;
        return write("identity", w.bytes);
    }
    Reader r(bytes); std::uint64_t version{};
    return r.number(version, 1) && version == 1 && r.text(id.profile.uuid, 36) &&
        r.text(id.profile.name, 96) && r.blob(id.profile.key, 1024) && r.blob(id.secret, 1600) && r.done() && validIdentity(id);
}
bool Store::load(unsigned slot, Contact& c, bool& exists)
{
    if (slot >= MaxContacts) return false;
    char key[12]; std::snprintf(key, sizeof(key), "peer%u", slot); Bytes bytes;
    if (!read(key, bytes, exists, 2 * MaxEnvelope + 2 * MaxTextBytes + 4096) || !exists) return !exists;
    Reader r(bytes); std::uint64_t version{}, state{}, retained{}, acked{};
    if (!r.number(version, 1) || version != 1 || !r.text(c.profile.uuid, 36) || !validUuid(c.profile.uuid) ||
        !r.text(c.profile.name, 96) || !validText(c.profile.name, 24, true) || !r.blob(c.profile.key, 1024) ||
        !r.number(state, 1) || state > 3 || !r.text(c.request, 36) || !validUuid(c.request) ||
        !r.blob(c.control, MaxEnvelope) || !r.text(c.control_id, 36) || !r.number(retained, 1) || retained > 1 ||
        !r.blob(c.outgoing, MaxEnvelope) || !r.text(c.outgoing_id, 36) || !r.number(acked, 1) || acked > 1) return false;
    for (auto& id : c.received_ids) if (!r.text(id, 36) || (!id.empty() && !validUuid(id))) return false;
    if (!r.text(c.last_text, MaxTextBytes) || !r.number(c.received_count, 8) || !r.done()) return false;
    c.state = static_cast<Friendship>(state); c.control_retained = retained; c.broker_acked = acked; return true;
}
bool Store::save(unsigned slot, const Contact& c)
{
    if (slot >= MaxContacts) return false;
    Writer w; w.number(1, 1);
    if (!w.text(c.profile.uuid) || !w.text(c.profile.name) || !w.blob(c.profile.key)) return false;
    w.number(static_cast<unsigned>(c.state), 1);
    if (!w.text(c.request) || !w.blob(c.control) || !w.text(c.control_id)) return false;
    w.number(c.control_retained, 1);
    if (!w.blob(c.outgoing) || !w.text(c.outgoing_id)) return false;
    w.number(c.broker_acked, 1);
    for (const auto& id : c.received_ids) if (!w.text(id)) return false;
    if (!w.text(c.last_text)) return false;
    w.number(c.received_count, 8);
    char key[12]; std::snprintf(key, sizeof(key), "peer%u", slot); return write(key, w.bytes);
}
bool Store::historyRead(unsigned slot, unsigned index, HistoryRecord& h, bool& exists)
{
    char key[16]; std::snprintf(key, sizeof(key), "h%u_%u", slot, index);
    std::size_t size{}; auto err = nvs_get_blob(history_, key, nullptr, &size);
    exists = err != ESP_ERR_NVS_NOT_FOUND;
    if (!exists) return true;
    if (err != ESP_OK || size > 2 * MaxTextBytes + 128 || size < 20) return false;
    Bytes bytes(size);
    if (nvs_get_blob(history_, key, bytes.data(), &size) != ESP_OK) return false;
    Reader r(bytes); std::uint64_t version{}, outgoing{}, state{};
    if (!r.number(version, 1) || version != 1 || !r.number(h.sequence, 8) ||
        !r.number(h.time, 8) || !r.number(outgoing, 1) || outgoing > 1 ||
        !r.number(state, 1) || state > 3 || !r.text(h.id, 36) || !validUuid(h.id) ||
        !r.text(h.text, MaxTextBytes) || !r.done()) return false;
    h.outgoing = outgoing; h.delivery = state; return true;
}
bool Store::historyWrite(unsigned slot, unsigned index, const HistoryRecord& h)
{
    Writer w; w.number(1, 1); w.number(h.sequence, 8); w.number(h.time, 8);
    w.number(h.outgoing, 1); w.number(h.delivery, 1);
    if (!w.text(h.id) || !w.text(h.text)) return false;
    char key[16]; std::snprintf(key, sizeof(key), "h%u_%u", slot, index);
    return nvs_set_blob(history_, key, w.bytes.data(), w.bytes.size()) == ESP_OK && nvs_commit(history_) == ESP_OK;
}
bool Store::append(unsigned slot, const HistoryRecord& record)
{
    if (slot >= MaxContacts) return false;
    std::uint64_t latest{};
    for (unsigned i = 0; i < HistoryLimit; ++i) {
        HistoryRecord h; bool exists{};
        if (!historyRead(slot, i, h, exists)) return false;
        if (exists && h.id == record.id) return true; // Idempotent across interrupted saves.
        if (exists) latest = std::max(latest, h.sequence);
    }
    auto h = record; h.sequence = latest + 1;
    return historyWrite(slot, latest % HistoryLimit, h);
}
bool Store::delivery(unsigned slot, const std::string& id, unsigned state)
{
    for (unsigned i = 0; i < HistoryLimit; ++i) {
        HistoryRecord h; bool exists{};
        if (!historyRead(slot, i, h, exists)) return false;
        if (exists && h.id == id) {
            if (h.delivery >= state) return true;
            h.delivery = state; return historyWrite(slot, i, h);
        }
    }
    return true; // Old pending messages may have aged out of the bounded history.
}
bool Store::history(unsigned slot, unsigned age, HistoryRecord& record, unsigned& count)
{
    if (slot >= MaxContacts) return false;
    std::array<std::pair<std::uint64_t, unsigned>, HistoryLimit> order{};
    count = 0;
    for (unsigned i = 0; i < HistoryLimit; ++i) {
        HistoryRecord h; bool exists{};
        if (!historyRead(slot, i, h, exists)) return false;
        if (exists) order[count++] = {h.sequence, i};
    }
    std::sort(order.begin(), order.begin() + count, [](auto a, auto b) { return a.first > b.first; });
    if (age >= count) return true;
    bool exists{}; return historyRead(slot, order[age].second, record, exists) && exists;
}
} // namespace aiwatch::mqchat
