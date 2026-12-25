#include "apps/mqchat/mqchat_app.hpp"
#include "esp_log.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
LV_FONT_DECLARE(aiwatch_mqchat_font);

namespace aiwatch {
namespace {
constexpr const char* Replies[] = {"收到", "好的", "稍后回复", "我在路上"};
const char* friendship(MqChatFriendship s) {
    switch (s) {
    case MqChatFriendship::Incoming: return "Friend request";
    case MqChatFriendship::Outgoing: return "Awaiting acceptance";
    case MqChatFriendship::Accepted: return "Friend";
    default: return "Declined";
    }
}
const char* delivery(MqChatDelivery s) {
    switch (s) {
    case MqChatDelivery::Waiting: return "Waiting to send / retry";
    case MqChatDelivery::Broker: return "Server received";
    case MqChatDelivery::Delivered: return "Delivered to peer";
    case MqChatDelivery::Failed: return "Not queued; send again";
    default: return "Received";
    }
}
}
bool MqChatApp::create(lv_obj_t* parent)
{
    root_ = parent;
    lv_obj_set_style_text_font(root_, &aiwatch_mqchat_font, 0);
    lv_obj_set_style_text_color(root_, lv_color_hex(0xe8eef5), 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    content_ = lv_obj_create(root_);
    lv_obj_remove_style_all(content_); lv_obj_set_pos(content_, 4, 0); lv_obj_set_size(content_, 232, 211);
    lv_obj_clear_flag(content_, LV_OBJ_FLAG_SCROLLABLE);
    status_ = label("MQChat", 5, 214, 222);
    lv_obj_set_parent(status_, root_); lv_obj_set_pos(status_, 8, 214);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_height(status_, 20);
    timer_ = lv_timer_create(tick, 300, this);
    if (!timer_) return false;
    lv_timer_pause(timer_); return true;
}
void MqChatApp::onEnter() { active_ = true; state_ = service_.snapshot(); updateSubmission(); if (!selected_.empty()) request(); render(); lv_timer_resume(timer_); }
std::string& MqChatApp::messageDraft() {
    for (unsigned i = 0; i < state_.peer_count; ++i) if (selected_ == state_.peers[i].uuid) return message_drafts_[i];
    return message_drafts_[0]; // Callers require a selected, existing peer.
}
void MqChatApp::saveInput() {
    if (!input_) return;
    if (page_ == Page::Add) draft_ = lv_textarea_get_text(input_);
    else if (page_ == Page::Compose && peer()) messageDraft() = lv_textarea_get_text(input_);
}
void MqChatApp::updateSubmission() {
    if (!submitting_ || state_.send_version == sending_version_ || sending_peer_ != state_.send_peer) return;
    if (state_.send_saved) {
        for (unsigned i = 0; i < state_.peer_count; ++i)
            if (sending_peer_ == state_.peers[i].uuid && message_drafts_[i] == sending_text_) {
                message_drafts_[i].clear();
                // Do not let a still-visible textarea restore the old draft on exit.
                if (page_ == Page::Compose && selected_ == sending_peer_ && input_) lv_textarea_set_text(input_, "");
            }
    }
    submitting_ = false; sending_peer_.clear(); sending_text_.clear();
}
void MqChatApp::onExit() {
    saveInput();
    active_ = false; if (timer_) lv_timer_pause(timer_);
}
void MqChatApp::destroy() {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr; root_ = content_ = status_ = input_ = message_body_ = nullptr; active_ = false;
}
void MqChatApp::tick(lv_timer_t* t) { static_cast<MqChatApp*>(t->user_data)->poll(); }
void MqChatApp::poll()
{
    if (!active_) return;
    auto next = service_.snapshot();
    if (next.version == state_.version) return;
    state_.version = next.version;
    if (!waiting_ && std::memcmp(&next, &state_, sizeof(next)) == 0) return;
    const bool result = next.result_version != state_.result_version;
    // Never rebuild the keyboard while the user is typing.
    const bool redraw = page_ != Page::Add && page_ != Page::Compose;
    saveInput();
    state_ = next;
    updateSubmission();
    if (result) local_feedback_.clear();
    const auto& m = state_.message;
    if (waiting_ && state_.version != requested_version_ && selected_ == m.peer && m.age == age_ &&
        m.offset <= offset_ && offset_ - m.offset <= 3) waiting_ = false;
    if (redraw) render();
    else lv_label_set_text(status_, local_feedback_.empty() ? state_.feedback : local_feedback_.c_str());
}
lv_obj_t* MqChatApp::label(const char* text, int x, int y, int width)
{
    auto* l = lv_label_create(content_); lv_obj_set_pos(l, x, y); lv_obj_set_width(l, width);
    lv_label_set_text(l, text); return l;
}
void MqChatApp::button(const char* text, const char* command, int x, int y, int width, int height, bool enabled)
{
    auto* b = lv_btn_create(content_); lv_obj_set_pos(b, x, y); lv_obj_set_size(b, width, height);
    lv_obj_set_style_pad_all(b, 2, 0); lv_obj_set_style_radius(b, 7, 0);
    lv_obj_set_user_data(b, const_cast<char*>(command)); lv_obj_add_event_cb(b, click, LV_EVENT_CLICKED, this);
    auto* l = lv_label_create(b); lv_label_set_text(l, text); lv_obj_set_width(l, width - 6);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); lv_obj_center(l); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (!enabled) lv_obj_add_state(b, LV_STATE_DISABLED);
}
void MqChatApp::click(lv_event_t* e) {
    auto* self = static_cast<MqChatApp*>(lv_event_get_user_data(e));
    const auto* command = static_cast<const char*>(lv_obj_get_user_data(lv_event_get_target(e)));
    self->action(command);
}
const MqChatPeer* MqChatApp::peer() const {
    for (unsigned i = 0; i < state_.peer_count; ++i) if (selected_ == state_.peers[i].uuid) return &state_.peers[i];
    return nullptr;
}
void MqChatApp::request() {
    requested_version_ = state_.version; waiting_ = service_.history(selected_.c_str(), age_, offset_);
    if (!waiting_) local_feedback_ = "Busy; please retry";
}
void MqChatApp::render()
{
    if (!content_) return;
    input_ = message_body_ = nullptr; lv_obj_clean(content_);
    const char* status = !local_feedback_.empty() ? local_feedback_.c_str() : state_.feedback[0] ? state_.feedback :
        !state_.initialized ? "Creating identity..." : state_.ready ? "Connected" : "Offline / connecting";
    lv_label_set_text(status_, status);
    if (page_ == Page::Messages || page_ == Page::Contacts || page_ == Page::Me) {
        button("消息", "messages", 0, 2, 74); button("联系人", "contacts", 79, 2, 74); button("我的", "me", 158, 2, 74);
        if (page_ == Page::Me) {
            label("MQChat", 8, 47, 216); label(state_.name, 8, 76, 216);
            label("好友码", 8, 108, 216); label(state_.code[0] ? state_.code : "Preparing...", 8, 133, 216);
            label(state_.ready ? "TLS connected" : "Offline / connecting", 8, 171, 216); return;
        }
        if (!state_.peer_count) label(page_ == Page::Messages ? "暂无消息" : "暂无联系人", 10, 67, 210);
        static const char* commands[] = {"peer0", "peer1", "peer2", "peer3"};
        for (unsigned i = 0; i < state_.peer_count; ++i) {
            const auto& p = state_.peers[i];
            const std::string text = std::string(p.name) + " · " + (page_ == Page::Messages && p.last_text[0] ? p.last_text : friendship(p.state));
            button(text.c_str(), commands[i], 0, 39 + i * 34, 232, 30);
        }
        if (page_ == Page::Contacts) button("添加好友", "add", 0, 178, 232);
        return;
    }
    button(LV_SYMBOL_LEFT, "back", 0, 2, 32);
    auto* title = label(page_ == Page::Add ? "添加好友" : peer() ? peer()->name : "MQChat", 40, 8, 186);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT); lv_obj_set_height(title, 20);
    if (page_ == Page::Add) {
        input_ = lv_textarea_create(content_); lv_obj_set_pos(input_, 0, 39); lv_obj_set_size(input_, 232, 33);
        lv_obj_set_style_text_color(input_, lv_color_hex(0x101820), 0);
        lv_textarea_set_one_line(input_, true); lv_textarea_set_max_length(input_, 13);
        lv_textarea_set_accepted_chars(input_, "0123456789ABCDEFGHJKMNPQRSTVWXYZ");
        lv_textarea_set_placeholder_text(input_, "13-character friend code"); lv_textarea_set_text(input_, draft_.c_str());
        auto* kb = lv_keyboard_create(content_); lv_obj_set_align(kb, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(kb, 0, 76); lv_obj_set_size(kb, 232, 99);
        lv_obj_set_style_text_font(kb, LV_FONT_DEFAULT, 0);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER); lv_keyboard_set_textarea(kb, input_);
        button("发送申请", "submit", 0, 178, 232, 30, state_.ready); return;
    }
    const auto* p = peer(); if (!p) { label("Contact unavailable", 5, 60, 220); return; }
    if (page_ == Page::Compose) {
        lv_label_set_text(title, (std::string("写消息 · ") + p->name).c_str());
        input_ = lv_textarea_create(content_); lv_obj_set_pos(input_, 0, 39); lv_obj_set_size(input_, 232, 127);
        lv_obj_set_style_text_color(input_, lv_color_hex(0x101820), 0);
        lv_textarea_set_max_length(input_, 512);
        lv_textarea_set_placeholder_text(input_, "Sync text from web panel (max 512 UTF-8 bytes)");
        lv_textarea_set_text(input_, messageDraft().c_str());
        button("取消", "cancel_message", 0, 178, 112);
        button("发送", "send_message", 120, 178, 112); return;
    }
    if (page_ == Page::Peer) {
        label(friendship(p->state), 5, 49, 220);
        if (p->state == MqChatFriendship::Incoming) {
            button("接受", "accept", 0, 95, 112); button("拒绝", "decline", 120, 95, 112);
        } else if (p->state == MqChatFriendship::Accepted) button("消息", "chat", 0, 95, 232);
        label(p->uuid, 5, 143, 220); return;
    }
    if (page_ == Page::Replies) {
        static const char* commands[] = {"reply0", "reply1", "reply2", "reply3"};
        for (unsigned i = 0; i < 4; ++i) button(Replies[i], commands[i], 0, 43 + i * 40, 232, 34, !p->pending_send);
        return;
    }
    const auto& m = state_.message;
    const bool loaded = !waiting_ && selected_ == m.peer && m.age == age_ && m.loaded;
    char header[100]; std::snprintf(header, sizeof(header), "%s  %u/%u  %s", loaded && m.outgoing ? "Me" : "Peer", loaded ? m.age + 1 : 0, m.count,
        loaded ? delivery(m.delivery) : "");
    auto* summary = label(header, 1, 38, 230);
    lv_obj_set_style_text_font(summary, LV_FONT_DEFAULT, 0);
    lv_label_set_long_mode(summary, LV_LABEL_LONG_DOT); lv_obj_set_height(summary, 18);
    auto* body = lv_obj_create(content_); lv_obj_set_pos(body, 0, 61); lv_obj_set_size(body, 232, 81);
    message_body_ = body;
    lv_obj_set_style_pad_all(body, 4, 0); lv_obj_set_style_bg_color(body, lv_color_hex(loaded && m.outgoing ? 0x163c36 : 0x202b40), 0);
    lv_obj_set_style_text_color(body, lv_color_hex(0xe8eef5), 0);
    auto* text = lv_label_create(body); lv_obj_set_width(text, 215); lv_label_set_text(text, loaded ? m.text : waiting_ ? "Loading..." : "暂无消息");
    button("更早", "older", 0, 146, 54, 27, loaded && age_ + 1 < m.count);
    button("更新", "newer", 59, 146, 54, 27, loaded && age_ > 0);
    button("上段", "prev", 118, 146, 54, 27, loaded && m.offset > 0);
    button("下段", "next", 177, 146, 54, 27, loaded && m.offset + std::strlen(m.text) < m.total);
    button("写消息", "compose", 0, 178, 232, 30);
}
void MqChatApp::action(const char* c)
{
    if (!c) return;
    if ((!std::strcmp(c, "scroll_up") || !std::strcmp(c, "scroll_down")) && message_body_) {
        lv_obj_scroll_by(message_body_, 0, !std::strcmp(c, "scroll_up") ? 50 : -50, LV_ANIM_OFF); return;
    }
    saveInput();
    local_feedback_.clear();
    if (!std::strcmp(c, "messages")) page_ = Page::Messages;
    else if (!std::strcmp(c, "contacts")) page_ = Page::Contacts;
    else if (!std::strcmp(c, "me")) page_ = Page::Me;
    else if (!std::strcmp(c, "add")) page_ = Page::Add;
    else if (!std::strcmp(c, "back")) {
        page_ = page_ == Page::Replies || page_ == Page::Compose ? Page::Chat : page_ == Page::Chat ? Page::Peer : Page::Contacts;
    } else if (!std::strcmp(c, "compose")) {
        if (!peer() || peer()->state != MqChatFriendship::Accepted) {
            local_feedback_ = "Select an accepted friend first";
        } else page_ = Page::Compose;
    } else if (!std::strncmp(c, "draft:", 6)) {
        if (page_ != Page::Compose || !peer()) local_feedback_ = "Open Write message for a friend first";
        else if (std::strlen(c + 6) > 512) local_feedback_ = "Message exceeds 512 UTF-8 bytes";
        else { messageDraft() = c + 6; local_feedback_ = "Draft synced; check text and press Send"; }
    } else if (!std::strcmp(c, "cancel_message")) {
        if (page_ != Page::Compose) return;
        page_ = Page::Chat;
    } else if (!std::strcmp(c, "send_message")) {
        if (page_ != Page::Compose || !peer() || peer()->state != MqChatFriendship::Accepted) {
            local_feedback_ = "Open Write message for a friend first";
        } else if (submitting_ || peer()->pending_send) local_feedback_ = "Previous message pending; draft kept";
        else if (messageDraft().find_first_not_of(" \t\r\n") == std::string::npos) local_feedback_ = "Enter a message first";
        else if (messageDraft().size() > 512) local_feedback_ = "Message exceeds 512 UTF-8 bytes";
        else {
            sending_version_ = state_.send_version;
            if (service_.send(selected_.c_str(), messageDraft().c_str())) {
                submitting_ = true; sending_peer_ = selected_; sending_text_ = messageDraft();
                local_feedback_ = "Queued; draft kept until saved";
                page_ = Page::Chat; age_ = offset_ = offset_depth_ = 0; request();
            } else local_feedback_ = "Busy / unavailable; draft kept";
        }
    } else if (!std::strncmp(c, "code:", 5)) {
        if (page_ != Page::Add) return;
        draft_ = c + 5; if (input_) lv_textarea_set_text(input_, draft_.c_str()); return;
    } else if (!std::strncmp(c, "peer", 4) && c[4] >= '0' && c[4] <= '3' && !c[5]) {
        unsigned i = c[4] - '0'; if (i >= state_.peer_count) return;
        selected_ = state_.peers[i].uuid; page_ = Page::Peer;
    } else if (!std::strcmp(c, "submit")) {
        if (page_ != Page::Add) return;
        if (service_.addFriend(draft_.c_str())) { local_feedback_ = "Queued; looking up friend"; page_ = Page::Contacts; }
        else local_feedback_ = "Busy / unavailable; retry";
    } else if (!std::strcmp(c, "accept") || !std::strcmp(c, "decline")) {
        const auto* selected = peer();
        if (!selected) {
            page_ = Page::Contacts;
            local_feedback_ = "Select a requester first: Contacts > Friend 1-4";
        } else if (selected->state != MqChatFriendship::Incoming) {
            local_feedback_ = "No pending request for selected contact";
        } else {
            bool ok = !std::strcmp(c, "accept") ? service_.accept(selected_.c_str()) : service_.decline(selected_.c_str());
            local_feedback_ = ok ? "Queued; waiting for result" : "Busy / unavailable; retry";
        }
    } else if (!std::strcmp(c, "chat")) {
        if (!peer() || peer()->state != MqChatFriendship::Accepted) return;
        page_ = Page::Chat; age_ = offset_ = offset_depth_ = 0; request();
    } else if (!std::strcmp(c, "replies")) {
        if (!peer() || peer()->state != MqChatFriendship::Accepted || peer()->pending_send) return;
        page_ = Page::Replies;
    } else if (!std::strncmp(c, "reply", 5) && c[5] >= '0' && c[5] <= '3' && !c[6]) {
        if (page_ != Page::Replies || !peer() || peer()->pending_send) return;
        bool ok = service_.send(selected_.c_str(), Replies[c[5] - '0']);
        local_feedback_ = ok ? "Queued; waiting for result" : "Busy / unavailable; retry";
        if (ok) { page_ = Page::Chat; age_ = offset_ = offset_depth_ = 0; request(); }
    } else if (page_ == Page::Chat && !waiting_) {
        const auto& m = state_.message;
        if (!std::strcmp(c, "older") && age_ + 1 < m.count) { ++age_; offset_ = offset_depth_ = 0; }
        else if (!std::strcmp(c, "newer") && age_) { --age_; offset_ = offset_depth_ = 0; }
        else if (!std::strcmp(c, "next") && m.offset + std::strlen(m.text) < m.total && offset_depth_ < previous_offsets_.size()) {
            previous_offsets_[offset_depth_++] = m.offset; offset_ = m.offset + std::strlen(m.text);
        } else if (!std::strcmp(c, "prev") && m.offset) offset_ = offset_depth_ ? previous_offsets_[--offset_depth_] : 0;
        else return;
        request();
    } else return;
    ESP_LOGI("aiwatch.mqchat.ui", "page=%u age=%u offset=%u draft_bytes=%u", static_cast<unsigned>(page_), age_, offset_,
             peer() ? static_cast<unsigned>(messageDraft().size()) : 0);
    render();
}
bool MqChatApp::onInput(const InputEvent& e)
{
    if (e.action == InputAction::AppCommand && e.app_id == AppId::MqChat && e.phase == InputPhase::Short) { action(e.text); return true; }
    if (e.action != InputAction::Back || e.phase != InputPhase::Short) return false;
    if (page_ == Page::Messages || page_ == Page::Contacts || page_ == Page::Me) return false;
    action("back"); return true;
}
} // namespace aiwatch
