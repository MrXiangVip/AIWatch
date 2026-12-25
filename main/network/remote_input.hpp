#pragma once
#include "sdkconfig.h"
#include "framework/input/input_queue.hpp"
#include "cJSON.h"
namespace aiwatch {
class RemoteInput final {
public:
    explicit RemoteInput(InputQueue& input) : input_(input) {}
    RemoteInput(const RemoteInput&) = delete;
    RemoteInput& operator=(const RemoteInput&) = delete;
    bool start();
private:
#if CONFIG_AIWATCH_INPUT_REMOTE_ENABLE
    static InputAction parseAction(const char* action);
    static InputPhase parsePhase(const char* phase, InputAction action);
    static AppId parseApp(cJSON* event);
    static void taskEntry(void* arg);
    int64_t processResponse(const char* body, int64_t current_after_id);
    bool pollOnce(int64_t* after_id);
#endif
    InputQueue& input_;
};
} // namespace aiwatch
