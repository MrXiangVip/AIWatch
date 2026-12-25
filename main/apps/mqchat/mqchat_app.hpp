#pragma once
#include "framework/app/app.hpp"
#include "framework/services/mqchat_service.hpp"
#include <string>
#include <array>

namespace aiwatch {
class MqChatApp final : public App {
public:
    explicit MqChatApp(MqChatService& service) : service_(service) {}
    bool create(lv_obj_t* parent) override;
    void onEnter() override;
    void onExit() override;
    void onStateChanged(const WatchSnapshot&) override {}
    bool onInput(const InputEvent&) override;
    void destroy() override;
private:
    enum class Page { Messages, Contacts, Me, Add, Peer, Chat, Replies, Compose };
    static void click(lv_event_t*);
    static void tick(lv_timer_t*);
    void action(const char* command);
    void render();
    void poll();
    void request();
    void saveInput();
    void updateSubmission();
    std::string& messageDraft();
    void button(const char* title, const char* command, int x, int y, int width, int height = 30, bool enabled = true);
    lv_obj_t* label(const char*, int x, int y, int width);
    const MqChatPeer* peer() const;
    MqChatService& service_;
    MqChatSnapshot state_{};
    Page page_{Page::Messages};
    std::string selected_, draft_;
    std::array<std::string, 4> message_drafts_;
    std::string sending_peer_, sending_text_;
    std::uint32_t sending_version_{};
    bool submitting_{};
    unsigned age_{}, offset_{};
    std::array<unsigned, 17> previous_offsets_{};
    unsigned offset_depth_{};
    bool active_{}, waiting_{};
    std::uint32_t requested_version_{};
    lv_obj_t* root_{};
    lv_obj_t* content_{};
    lv_obj_t* status_{};
    lv_obj_t* input_{};
    lv_obj_t* message_body_{};
    lv_timer_t* timer_{};
    std::string local_feedback_;
};
} // namespace aiwatch
