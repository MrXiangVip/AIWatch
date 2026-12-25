#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace aiwatch::mqchat {
using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t MaxEnvelope = 16384;
constexpr std::size_t MaxTextBytes = 8000;
struct Profile {
    std::string uuid, name;
    Bytes key;
};
struct Identity { Profile profile; Bytes secret; };
struct Envelope {
    std::string type, id, to, ref, body;
    std::uint64_t time{};
    Profile from;
};
// Shared by the wire protocol and the versioned local store. Integers are big endian.
class Writer {
public:
    Bytes bytes;
    void number(std::uint64_t value, unsigned width);
    bool text(const std::string& value); // Java DataOutputStream modified UTF-8
    bool blob(const Bytes& value);
};
class Reader {
public:
    Reader(const Bytes& bytes) : data_(bytes) {}
    bool number(std::uint64_t& value, unsigned width);
    bool text(std::string& value, std::size_t max_bytes = MaxEnvelope);
    bool blob(Bytes& value, std::size_t limit);
    bool skipBlob(std::size_t limit);
    std::size_t position() const { return pos_; }
    bool done() const { return pos_ == data_.size(); }
private:
    const Bytes& data_;
    std::size_t pos_{};
};
bool validUuid(const std::string& value);
bool validText(const std::string& value, std::size_t max_points, bool name = false);
std::string newUuid();
std::string shortCode(const std::string& uuid);
std::string statusTopic(const std::string& uuid);
std::string inboxTopic(const std::string& to, const std::string& from);
std::string roomTopic(const std::string& a, const std::string& b);
std::string directoryTopic(const std::string& code);
bool createIdentity(Identity& identity);
bool validIdentity(const Identity& identity);
bool encode(const Identity& identity, const Envelope& envelope, Bytes& bytes);
bool decode(const Bytes& bytes, Envelope& envelope);
bool encrypt(const Profile& recipient, const std::string& text, std::string& body);
bool decrypt(const Identity& identity, const std::string& body, std::string& text);
} // namespace aiwatch::mqchat
