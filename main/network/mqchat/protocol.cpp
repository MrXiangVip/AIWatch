#include "network/mqchat/protocol.hpp"
#include "mbedtls/pk.h"
#include "mbedtls/base64.h"
#include "psa/crypto.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace aiwatch::mqchat {
namespace {
constexpr char Root[] = "mqchat/p2p/v2/";
constexpr auto SignAlg = PSA_ALG_RSA_PKCS1V15_SIGN(PSA_ALG_SHA_256);
constexpr auto OaepAlg = PSA_ALG_RSA_OAEP(PSA_ALG_SHA_256);
struct Key {
    mbedtls_svc_key_id_t id{};
    ~Key() { if (id) psa_destroy_key(id); }
};
bool init() { return psa_crypto_init() == PSA_SUCCESS; }
bool import(const Bytes& bytes, bool secret, psa_key_usage_t usage, psa_algorithm_t alg, Key& key)
{
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    const auto parsed = secret ? mbedtls_pk_parse_key(&pk, bytes.data(), bytes.size(), nullptr, 0)
                               : mbedtls_pk_parse_public_key(&pk, bytes.data(), bytes.size());
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    bool ok = parsed == 0 && mbedtls_pk_get_bitlen(&pk) == 2048 &&
        mbedtls_pk_get_psa_attributes(&pk, usage, &attr) == 0;
    if (ok) {
        psa_set_key_algorithm(&attr, alg);
        ok = mbedtls_pk_import_into_psa(&pk, &attr, &key.id) == 0;
    }
    psa_reset_key_attributes(&attr);
    mbedtls_pk_free(&pk);
    return ok;
}
bool nextPoint(const std::string& s, std::size_t& i, std::uint32_t& cp)
{
    if (i >= s.size()) return false;
    unsigned char c = s[i++];
    if (c < 0x80) { cp = c; return true; }
    const unsigned n = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
    if (!n || i + n > s.size()) return false;
    cp = c & ((1U << (6 - n)) - 1);
    for (unsigned j = 0; j < n; ++j) {
        c = s[i++]; if ((c & 0xc0) != 0x80) return false;
        cp = (cp << 6) | (c & 63);
    }
    return cp >= (n == 1 ? 0x80U : n == 2 ? 0x800U : 0x10000U) &&
        cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff);
}
void appendPoint(std::string& s, std::uint32_t cp)
{
    if (cp < 0x80) s += static_cast<char>(cp);
    else if (cp < 0x800) { s += char(0xc0 | (cp >> 6)); s += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { s += char(0xe0 | (cp >> 12)); s += char(0x80 | ((cp >> 6) & 63)); s += char(0x80 | (cp & 63)); }
    else { s += char(0xf0 | (cp >> 18)); s += char(0x80 | ((cp >> 12) & 63)); s += char(0x80 | ((cp >> 6) & 63)); s += char(0x80 | (cp & 63)); }
}
Bytes hash(const std::string& text)
{
    Bytes result(32); std::size_t size{};
    if (!init() || psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const unsigned char*>(text.data()), text.size(), result.data(), result.size(), &size) != PSA_SUCCESS)
        result.clear();
    return result;
}
bool aes(const Bytes& raw, const Bytes& nonce, const Bytes& input, bool encrypting, Bytes& output)
{
    if (raw.size() != 16 || nonce.size() != 12) return false;
    Key key; psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);
    psa_set_key_usage_flags(&attr, encrypting ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    if (psa_import_key(&attr, raw.data(), raw.size(), &key.id) != PSA_SUCCESS) return false;
    output.resize(input.size() + 16); std::size_t size{};
    const auto status = encrypting
        ? psa_aead_encrypt(key.id, PSA_ALG_GCM, nonce.data(), nonce.size(), nullptr, 0, input.data(), input.size(), output.data(), output.size(), &size)
        : psa_aead_decrypt(key.id, PSA_ALG_GCM, nonce.data(), nonce.size(), nullptr, 0, input.data(), input.size(), output.data(), output.size(), &size);
    output.resize(status == PSA_SUCCESS ? size : 0);
    return status == PSA_SUCCESS;
}
} // namespace

void Writer::number(std::uint64_t value, unsigned width)
{
    for (unsigned i = width; i; --i) bytes.push_back(static_cast<std::uint8_t>(value >> ((i - 1) * 8)));
}
bool Writer::blob(const Bytes& value)
{
    if (value.size() > MaxEnvelope) return false;
    number(value.size(), 4); bytes.insert(bytes.end(), value.begin(), value.end()); return true;
}
bool Writer::text(const std::string& value)
{
    Bytes encoded;
    auto unit = [&](std::uint32_t c) {
        if (c && c < 0x80) encoded.push_back(c);
        else if (c < 0x800) { encoded.push_back(0xc0 | (c >> 6)); encoded.push_back(0x80 | (c & 63)); }
        else { encoded.push_back(0xe0 | (c >> 12)); encoded.push_back(0x80 | ((c >> 6) & 63)); encoded.push_back(0x80 | (c & 63)); }
    };
    for (std::size_t i = 0; i < value.size();) {
        std::uint32_t cp{}; if (!nextPoint(value, i, cp)) return false;
        if (cp >= 0x10000) { cp -= 0x10000; unit(0xd800 | (cp >> 10)); unit(0xdc00 | (cp & 1023)); }
        else unit(cp);
    }
    if (encoded.size() > 65535) return false;
    number(encoded.size(), 2); bytes.insert(bytes.end(), encoded.begin(), encoded.end()); return true;
}
bool Reader::number(std::uint64_t& value, unsigned width)
{
    if (!width || width > 8 || width > data_.size() - pos_) return false;
    value = 0; for (unsigned i = 0; i < width; ++i) value = (value << 8) | data_[pos_++]; return true;
}
bool Reader::blob(Bytes& value, std::size_t limit)
{
    std::uint64_t size{};
    if (!number(size, 4) || size > limit || size > data_.size() - pos_) return false;
    value.assign(data_.begin() + pos_, data_.begin() + pos_ + size); pos_ += size; return true;
}
bool Reader::skipBlob(std::size_t limit)
{
    std::uint64_t size{};
    if (!number(size, 4) || size > limit || size > data_.size() - pos_) return false;
    pos_ += size; return true;
}
bool Reader::text(std::string& value, std::size_t max_bytes)
{
    std::uint64_t size{}; if (!number(size, 2) || size > data_.size() - pos_) return false;
    const auto end = pos_ + size; value.clear(); std::uint32_t high{};
    while (pos_ < end) {
        std::uint32_t cp = data_[pos_++];
        const unsigned n = cp < 0x80 ? 0 : cp >= 0xc0 && cp <= 0xdf ? 1 : cp >= 0xe0 && cp <= 0xef ? 2 : 3;
        if (n == 3 || pos_ + n > end || !cp) return false;
        if (n) { cp &= (1U << (6 - n)) - 1; for (unsigned j = 0; j < n; ++j) {
            const auto c = data_[pos_++]; if ((c & 0xc0) != 0x80) return false; cp = (cp << 6) | (c & 63);
        } if ((n == 1 && cp && cp < 0x80) || (n == 2 && cp < 0x800)) return false; }
        if (high) { if (cp < 0xdc00 || cp > 0xdfff) return false; cp = 0x10000 + ((high - 0xd800) << 10) + cp - 0xdc00; high = 0; }
        else if (cp >= 0xd800 && cp <= 0xdbff) { high = cp; continue; }
        else if (cp >= 0xdc00 && cp <= 0xdfff) return false;
        appendPoint(value, cp); if (value.size() > max_bytes) return false;
    }
    return !high;
}
bool validUuid(const std::string& s)
{
    if (s.size() != 36) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (s[i] != '-') return false; }
        else if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
    } return true;
}
bool validText(const std::string& s, std::size_t max_points, bool name)
{
    if (s.empty() || s.size() > MaxTextBytes) return false;
    std::size_t points = 0; bool nonblank = false;
    for (std::size_t i = 0; i < s.size();) {
        std::uint32_t cp{}; if (!nextPoint(s, i, cp) || ++points > max_points) return false;
        if (name && (cp < 32 || (cp >= 127 && cp <= 159))) return false;
        nonblank |= cp > 32;
    } return nonblank;
}
std::string newUuid()
{
    std::array<unsigned char, 16> b{};
    if (!init() || psa_generate_random(b.data(), b.size()) != PSA_SUCCESS) return {};
    b[6] = (b[6] & 15) | 64; b[8] = (b[8] & 63) | 128;
    char s[37]; std::snprintf(s, sizeof(s), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]); return s;
}
std::string shortCode(const std::string& uuid)
{
    if (!validUuid(uuid)) return {};
    const auto digest = hash(uuid); std::string result; unsigned bits = 0, buffer = 0;
    for (auto c : digest) { buffer = (buffer << 8) | c; bits += 8; while (bits >= 5 && result.size() < 13) {
        bits -= 5; result += "0123456789ABCDEFGHJKMNPQRSTVWXYZ"[(buffer >> bits) & 31];
    } if (result.size() == 13) break; } return result;
}
std::string statusTopic(const std::string& uuid) { return std::string(Root) + "users/" + uuid + "/status"; }
std::string inboxTopic(const std::string& to, const std::string& from) { return std::string(Root) + "users/" + to + "/inbox/" + from; }
std::string directoryTopic(const std::string& code) { return std::string(Root) + "directory/" + code; }
std::string roomTopic(const std::string& a, const std::string& b)
{
    auto digest = hash(a < b ? a + ":" + b : b + ":" + a); std::string out = std::string(Root) + "chat/";
    for (auto c : digest) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; } return out;
}
bool createIdentity(Identity& identity)
{
    if (!init()) return false;
    Key key; psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_RSA_KEY_PAIR); psa_set_key_bits(&attr, 2048);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_EXPORT | PSA_KEY_USAGE_COPY | PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, SignAlg);
    if (psa_generate_key(&attr, &key.id) != PSA_SUCCESS) return false;
    identity.secret.resize(1600); std::size_t size{};
    if (psa_export_key(key.id, identity.secret.data(), identity.secret.size(), &size) != PSA_SUCCESS) return false;
    identity.secret.resize(size);
    mbedtls_pk_context pk; mbedtls_pk_init(&pk);
    const auto parsed = mbedtls_pk_parse_key(&pk, identity.secret.data(), identity.secret.size(), nullptr, 0);
    Bytes buffer(1024);
    const int n = parsed == 0 ? mbedtls_pk_write_pubkey_der(&pk, buffer.data(), buffer.size()) : -1;
    mbedtls_pk_free(&pk); if (n <= 0) return false;
    identity.profile.key.assign(buffer.end() - n, buffer.end());
    identity.profile.uuid = newUuid(); identity.profile.name = "Watch-" + shortCode(identity.profile.uuid).substr(0, 4);
    return validUuid(identity.profile.uuid);
}
bool validIdentity(const Identity& identity)
{
    Envelope e; e.type = "PROFILE"; e.id = newUuid(); Bytes bytes;
    Envelope decoded;
    return validUuid(identity.profile.uuid) && encode(identity, e, bytes) && decode(bytes, decoded);
}
bool encode(const Identity& identity, const Envelope& e, Bytes& bytes)
{
    if (!init() || !validUuid(e.id) || !validUuid(identity.profile.uuid) ||
        !validText(identity.profile.name, 24, true) || (!e.to.empty() && !validUuid(e.to))) return false;
    Writer w; w.number(0x4d515032, 4);
    if (!w.text(e.type) || !w.text(e.id) || !w.text(e.to) || !w.text(e.ref)) return false;
    w.number(e.time, 8);
    if (!w.text(identity.profile.uuid) || !w.text(identity.profile.name) || !w.blob({}) ||
        !w.blob(identity.profile.key) || !w.text(e.body) || w.bytes.size() > MaxEnvelope - 260) return false;
    Key key; if (!import(identity.secret, true, PSA_KEY_USAGE_SIGN_MESSAGE, SignAlg, key)) return false;
    Bytes signature(256); std::size_t size{};
    if (psa_sign_message(key.id, SignAlg, w.bytes.data(), w.bytes.size(), signature.data(), signature.size(), &size) != PSA_SUCCESS) return false;
    signature.resize(size); w.blob(signature); bytes = std::move(w.bytes); return true;
}
bool decode(const Bytes& bytes, Envelope& e)
{
    if (!init() || bytes.size() > MaxEnvelope) return false;
    Reader r(bytes); std::uint64_t magic{};
    if (!r.number(magic, 4) || magic != 0x4d515032 || !r.text(e.type, 16) || !r.text(e.id, 36) ||
        !r.text(e.to, 36) || !r.text(e.ref, 36) || !r.number(e.time, 8) ||
        !r.text(e.from.uuid, 36) || !r.text(e.from.name, 96) || !r.skipBlob(6000) ||
        !r.blob(e.from.key, 1024) || !r.text(e.body) || !validUuid(e.id) ||
        !validUuid(e.from.uuid) || !validText(e.from.name, 24, true) || (!e.to.empty() && !validUuid(e.to))) return false;
    const auto signed_size = r.position(); Bytes signature;
    if (!r.blob(signature, 512) || !r.done()) return false;
    Key key;
    return import(e.from.key, false, PSA_KEY_USAGE_VERIFY_MESSAGE, SignAlg, key) &&
        psa_verify_message(key.id, SignAlg, bytes.data(), signed_size, signature.data(), signature.size()) == PSA_SUCCESS;
}
bool encrypt(const Profile& recipient, const std::string& text, std::string& body)
{
    if (!init() || !validText(text, 2000)) return false;
    Bytes raw(16), nonce(12), wrapped(256), encrypted; Key key; std::size_t size{};
    if (psa_generate_random(raw.data(), raw.size()) != PSA_SUCCESS || psa_generate_random(nonce.data(), nonce.size()) != PSA_SUCCESS ||
        !import(recipient.key, false, PSA_KEY_USAGE_ENCRYPT, OaepAlg, key) ||
        psa_asymmetric_encrypt(key.id, OaepAlg, raw.data(), raw.size(), nullptr, 0, wrapped.data(), wrapped.size(), &size) != PSA_SUCCESS) return false;
    wrapped.resize(size); const Bytes input(text.begin(), text.end());
    const bool ok = aes(raw, nonce, input, true, encrypted); std::fill(raw.begin(), raw.end(), 0); if (!ok) return false;
    Writer w; w.blob(wrapped); w.blob(nonce); w.blob(encrypted);
    Bytes encoded((w.bytes.size() + 2) / 3 * 4 + 1);
    if (mbedtls_base64_encode(encoded.data(), encoded.size(), &size, w.bytes.data(), w.bytes.size()) != 0) return false;
    body.assign(reinterpret_cast<char*>(encoded.data()), size); return true;
}
bool decrypt(const Identity& identity, const std::string& body, std::string& text)
{
    if (!init() || body.size() > MaxEnvelope) return false;
    Bytes decoded(body.size() * 3 / 4 + 3); std::size_t size{};
    if (mbedtls_base64_decode(decoded.data(), decoded.size(), &size, reinterpret_cast<const unsigned char*>(body.data()), body.size()) != 0) return false;
    decoded.resize(size); Reader r(decoded); Bytes wrapped, nonce, encrypted;
    if (!r.blob(wrapped, 512) || !r.blob(nonce, 12) || !r.blob(encrypted, 10000) || !r.done()) return false;
    Key key; Bytes raw(256), plaintext;
    if (!import(identity.secret, true, PSA_KEY_USAGE_DECRYPT, OaepAlg, key) ||
        psa_asymmetric_decrypt(key.id, OaepAlg, wrapped.data(), wrapped.size(), nullptr, 0, raw.data(), raw.size(), &size) != PSA_SUCCESS) return false;
    raw.resize(size); const bool ok = aes(raw, nonce, encrypted, false, plaintext);
    std::fill(raw.begin(), raw.end(), 0); if (!ok) return false;
    text.assign(reinterpret_cast<char*>(plaintext.data()), plaintext.size()); return validText(text, 2000);
}
} // namespace aiwatch::mqchat
