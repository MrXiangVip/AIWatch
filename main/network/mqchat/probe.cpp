#include "network/mqchat/session.hpp"
#include "framework/input/input_queue.hpp"
#include "mqchat_probe_vectors.hpp"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include <sys/time.h>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace aiwatch::mqchat {
namespace {
constexpr char Tag[] = "aiwatch.mqchat.probe";
constexpr char FreeText[] = u8"自由输入 English 123 \"hello\" 👋\n第二行";
struct Context { Session* session; InputQueue* input; };
Context context{};
bool uiSmoke(InputQueue& input)
{
    const auto before = context.session->snapshot();
    std::uint64_t received_before{};
    for (unsigned i = 0; i < before.peer_count; ++i) if (!std::strcmp(before.peers[i].uuid, probe::Uuid)) received_before = before.peers[i].received_count;
    auto post = [&](InputAction action, InputPhase phase = InputPhase::Short, const char* text = "") {
        InputEvent e{action, phase, AppId::MqChat}; std::snprintf(e.text, sizeof(e.text), "%s", text);
        if (!input.post(e)) ESP_LOGE(Tag, "MQCHAT_PROBE_FAILED: UI input queue full");
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (action == InputAction::AppCommand && (!std::strcmp(text, "reply0") || !std::strcmp(text, "send_message"))) {
            const auto target = received_before + (!std::strcmp(text, "reply0") ? 1 : 2);
            const auto deadline = esp_timer_get_time() + 60000000;
            bool completed = false;
            while (!completed && esp_timer_get_time() < deadline) {
                const auto state = context.session->snapshot();
                for (unsigned i = 0; i < state.peer_count; ++i) {
                    const auto& p = state.peers[i];
                    if (!std::strcmp(p.uuid, probe::Uuid) && !p.pending_send && p.received_count >= target) completed = true;
                }
                vTaskDelay(pdMS_TO_TICKS(200));
            }
            if (!completed) ESP_LOGE(Tag, "MQCHAT_PROBE_FAILED: UI reply completion timeout");
        }
    };
    post(InputAction::Home); post(InputAction::AppOpen);
    for (const char* command : {"contacts", "me", "add", "code:123456789ABCD", "back", "peer0", "chat", "older", "newer", "next", "prev", "scroll_down", "scroll_up", "replies", "reply0"})
        post(InputAction::AppCommand, InputPhase::Short, command);
    post(InputAction::Home); post(InputAction::AppOpen);
    post(InputAction::Voice, InputPhase::Press); post(InputAction::Voice, InputPhase::Release); post(InputAction::Back);
    post(InputAction::Back, InputPhase::Long); post(InputAction::Back, InputPhase::Long);
    post(InputAction::AppCommand, InputPhase::Short, "me"); // Must be ignored while dimmed.
    post(InputAction::Home); post(InputAction::AppOpen);
    post(InputAction::AppCommand, InputPhase::Short, "peer0"); post(InputAction::AppCommand, InputPhase::Short, "chat");
    post(InputAction::AppCommand, InputPhase::Short, "compose");
    const std::string draft = std::string("draft:") + FreeText;
    post(InputAction::AppCommand, InputPhase::Short, draft.c_str());
    post(InputAction::AppCommand, InputPhase::Short, "cancel_message");
    post(InputAction::Home); post(InputAction::AppOpen);
    post(InputAction::AppCommand, InputPhase::Short, "compose");
    post(InputAction::Voice, InputPhase::Press); post(InputAction::Voice, InputPhase::Release); post(InputAction::Back);
    post(InputAction::AppCommand, InputPhase::Short, "send_message");
    const auto deadline = esp_timer_get_time() + 60000000;
    while (esp_timer_get_time() < deadline) {
        const auto state = context.session->snapshot();
        for (unsigned i = 0; i < state.peer_count; ++i) {
            const auto& p = state.peers[i];
            if (!std::strcmp(p.uuid, probe::Uuid) && !p.pending_send && p.received_count >= received_before + 2 &&
                state.message.count >= std::min(8U, before.message.count + 4)) {
                ESP_LOGI(Tag, "MQCHAT_UI_SMOKE_READY history_count=%u", state.message.count);
                if (!context.session->history(probe::Uuid, 1)) return false;
                const auto history_deadline = esp_timer_get_time() + 5000000;
                while (esp_timer_get_time() < history_deadline) {
                    const auto history = context.session->snapshot();
                    if (history.message.loaded && history.message.age == 1 && history.message.outgoing &&
                        !std::strcmp(history.message.text, FreeText) && history.message.delivery == MqChatDelivery::Delivered) {
                        post(InputAction::AppCommand, InputPhase::Short, "compose");
                        post(InputAction::AppCommand, InputPhase::Short, "cancel_message");
                        post(InputAction::AppCommand, InputPhase::Short, "newer");
                        ESP_LOGI(Tag, "MQCHAT_FREE_TEXT_HISTORY_OK"); return true;
                    }
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                return false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return false;
}
bool check(bool ok, const char* detail)
{
    if (!ok) ESP_LOGE(Tag, "MQCHAT_PROBE_FAILED: %s", detail);
    return ok;
}
bool historyCheck(Session& session)
{
    std::string reply;
    for (unsigned offset = 0; offset < std::strlen(probe::Reply);) {
        if (!session.history(probe::Uuid, 0, offset)) return false;
        bool loaded = false;
        const auto deadline = esp_timer_get_time() + 10000000;
        while (esp_timer_get_time() < deadline) {
            const auto s = session.snapshot(); const auto& m = s.message;
            if (m.loaded && m.age == 0 && m.offset == offset && !m.outgoing && m.total == std::strlen(probe::Reply)) {
                reply += m.text; offset += std::strlen(m.text); loaded = true; break;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (!loaded) return false;
    }
    if (reply != probe::Reply || !session.history(probe::Uuid, 1)) return false;
    const auto deadline = esp_timer_get_time() + 10000000;
    while (esp_timer_get_time() < deadline) {
        const auto s = session.snapshot(); const auto& m = s.message;
        if (m.loaded && m.age == 1 && m.outgoing && m.delivery == MqChatDelivery::Delivered && std::strcmp(m.text, probe::Text) == 0) {
            ESP_LOGI(Tag, "MQCHAT_HISTORY_OK count=%u full_bytes=%u", m.count, static_cast<unsigned>(reply.size())); return true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}
void run(void* context)
{
    auto& ctx = *static_cast<Context*>(context);
    auto& session = *ctx.session;
    {
        Identity java{{probe::Uuid, probe::Name, Bytes(std::begin(probe::PublicKey), std::end(probe::PublicKey))},
                      Bytes(std::begin(probe::PrivateKey), std::end(probe::PrivateKey))};
        const Bytes fixture(std::begin(probe::Packet), std::end(probe::Packet));
        Envelope decoded; std::string plain; Bytes encoded;
        if (!check(shortCode(java.profile.uuid) == probe::Code, "Java display code") ||
            !check(decode(fixture, decoded), "Java envelope verify/modified UTF-8") ||
            !check(decrypt(java, decoded.body, plain) && plain == probe::Text, "Java OAEP/GCM decrypt") ||
            !check(encode(java, decoded, encoded) && encoded == fixture, "Byte-for-byte Java signed envelope")) { vTaskDelete(nullptr); return; }
        auto damaged = fixture; damaged.back() ^= 1;
        if (!check(!decode(damaged, decoded), "Corrupt signature rejected")) { vTaskDelete(nullptr); return; }
        ESP_LOGI(Tag, "JAVA_PROTOCOL_VECTORS_OK");
    }
    timeval time{static_cast<time_t>(probe::Epoch), 0}; settimeofday(&time, nullptr);
    if (!check(session.start(), "Start worker")) { vTaskDelete(nullptr); return; }
    bool requested = false, sent = false, accepted = false;
    const auto deadline = esp_timer_get_time() + 180000000;
    while (esp_timer_get_time() < deadline) {
        const auto state = session.snapshot();
        if (state.ready && !requested) { requested = session.addFriend(probe::Code); }
        for (unsigned i = 0; i < state.peer_count; ++i) {
            const auto& peer = state.peers[i];
            if (std::strcmp(peer.uuid, probe::Uuid)) continue;
            if (peer.state == MqChatFriendship::Incoming && !accepted) accepted = session.accept(peer.uuid);
            if (state.ready && peer.state == MqChatFriendship::Accepted && !sent) {
                sent = peer.pending_send || session.send(peer.uuid, probe::Text);
            }
            if (sent && peer.received_count && state.delivered_count && !peer.pending_send) {
                if (!check(std::strcmp(peer.last_text, probe::Preview) == 0, "Chinese/emoji Java reply preview")) { vTaskDelete(nullptr); return; }
                if (!check(historyCheck(session), "Persistent history, full-text chunks and delivery")) { vTaskDelete(nullptr); return; }
                if (!check(uiSmoke(*ctx.input), "UI quick replies completed before restart")) { vTaskDelete(nullptr); return; }
                ESP_LOGI(Tag, "MQCHAT_INTEROP_OK received=%llu delivered=%lu heap_free=%lu heap_min=%lu stack_free=%u",
                    peer.received_count, static_cast<unsigned long>(state.delivered_count),
                    static_cast<unsigned long>(esp_get_free_heap_size()), static_cast<unsigned long>(esp_get_minimum_free_heap_size()),
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
                vTaskDelete(nullptr); return;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    ESP_LOGE(Tag, "MQCHAT_PROBE_FAILED: timeout"); vTaskDelete(nullptr);
}
}
void startProbe(Session& session, InputQueue& input)
{
    context = {&session, &input};
    ESP_ERROR_CHECK(xTaskCreate(run, "mqchat_probe", 16384, &context, 2, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
} // namespace aiwatch::mqchat
