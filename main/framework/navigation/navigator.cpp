#include "framework/navigation/navigator.hpp"
#include "framework/ui/lvgl_lock.hpp"
#include "esp_log.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
#include "esp_timer.h"
#endif

namespace aiwatch {

static const char *TAG = "aiwatch.nav";

void Navigator::showWatchLocked()
{
    apps_.close();
    page_ = Page::Watch;
    ui_.showWatch();
}

void Navigator::showCurrentPageLocked()
{
    switch (page_) {
    case Page::Watch:
        ui_.showWatch();
        break;
    case Page::Apps:
        ui_.showApps();
        break;
    case Page::Application:
        if (!apps_.open(return_app_)) {
            page_ = Page::Apps;
            ui_.showApps();
            ui_.showToast("Could not open app");
        }
        break;
    case Page::Voice:
        /* Voice content is set by press/release handling. */
        break;
    }
}

void Navigator::openVoiceLocked()
{
    if (page_ != Page::Voice) {
        voice_return_page_ = page_;
        return_app_ = apps_.activeId();
        apps_.close();
    }

    page_ = Page::Voice;
    ui_.showVoice("Listening...", "Release to recognize");
}

void Navigator::closeVoiceLocked()
{
    page_ = voice_return_page_;
    showCurrentPageLocked();
}

void Navigator::handleEventLocked(const InputEvent *event, bool *want_dim)
{
    *want_dim = false;

    switch (event->action) {
    case InputAction::AppOpen:
        if (event->phase != InputPhase::Short) {
            break;
        }
        if (!apps_.open(event->app_id)) {
            ui_.showToast("Could not open app");
            break;
        }
        page_ = Page::Application;
        break;

    case InputAction::Voice:
        if (event->phase == InputPhase::Press || event->phase == InputPhase::Long) {
            openVoiceLocked();
        } else if (event->phase == InputPhase::Release) {
            if (page_ != Page::Voice) {
                break;
            }

            // No microphone/ASR pipeline yet. Keep the interaction state machine
            // real and replace this mock result when audio capture is added.
            ui_.showVoice("Recognized", "Demo voice command received");
        }
        break;

    case InputAction::Home:
        if (event->phase != InputPhase::Short) {
            break;
        }

        if (page_ == Page::Watch) {
            page_ = Page::Apps;
            ui_.showApps();
        } else if (page_ == Page::Application || page_ == Page::Voice) {
            // HOME leaves either an application or voice for the app list.
            // On the app list itself HOME intentionally does nothing.
            apps_.close();
            page_ = Page::Apps;
            ui_.showApps();
        }
        break;

    case InputAction::Back:
        if (page_ == Page::Voice) {
            if (event->phase == InputPhase::Short) {
                closeVoiceLocked();
            } else if (event->phase == InputPhase::Long) {
                showWatchLocked();
            }
            break;
        }

        if (page_ == Page::Application) {
            if (apps_.handleInput(*event)) break;
            if (event->phase == InputPhase::Short) {
                apps_.close();
                page_ = Page::Apps;
                ui_.showApps();
            } else if (event->phase == InputPhase::Long) {
                showWatchLocked();
            }
        } else if (page_ == Page::Apps) {
            if (event->phase == InputPhase::Short || event->phase == InputPhase::Long) {
                showWatchLocked();
            }
        } else if (page_ == Page::Watch) {
            if (event->phase == InputPhase::Short) {
                ui_.showToast("Long press BACK to dim screen");
            } else if (event->phase == InputPhase::Long) {
                *want_dim = true;
            }
        }
        break;

    default:
        if (page_ != Page::Application || !apps_.handleInput(*event))
            ESP_LOGW(TAG, "unknown input action %d", static_cast<int>(event->action));
        break;
    }
}

void Navigator::handleEvent(const InputEvent *event)
{
    if (event == nullptr) {
        return;
    }

    const bool dimmed = display_.isDimmed();
    bool want_dim = false;

    if (dimmed) {
        // While dimmed, only wake actions are accepted; accidental BACK taps
        // and held keys are swallowed until the screen is restored.
        const bool home_wake = event->action == InputAction::Home &&
                               event->phase == InputPhase::Short;
        const bool voice_wake = event->action == InputAction::Voice &&
                                (event->phase == InputPhase::Press ||
                                 event->phase == InputPhase::Long);

        if (!home_wake && !voice_wake) {
            return;
        }

        display_.setDimmed(false);
        display_.notifyActivity();

        LvglLock guard{display_, DisplayControl::WaitForever};
        if (!guard) {
            ESP_LOGW(TAG, "LVGL lock timeout while waking");
            return;
        }

        if (home_wake) {
            showWatchLocked();
        } else {
            openVoiceLocked();
        }
        return;
    }

    // The long-BACK action itself is the dim request; resetting activity first
    // would immediately undo it.
    const bool dim_request = event->action == InputAction::Back &&
                             event->phase == InputPhase::Long &&
                             page_ == Page::Watch;
    if (!dim_request) {
        display_.notifyActivity();
    }

    {
        // Input has already been dequeued. Wait for rendering rather than
        // discarding a user's action when a frame takes longer than 100ms.
        LvglLock guard{display_, DisplayControl::WaitForever};
        if (!guard) {
            ESP_LOGW(TAG, "LVGL lock timeout");
            return;
        }
        handleEventLocked(event, &want_dim);
    }

    if (want_dim) {
        display_.setDimmed(true);
    }
}

void Navigator::taskEntry(void *arg)
{
    auto& self = *static_cast<Navigator*>(arg);
    InputEvent event;

    ESP_LOGI(TAG, "navigation task started");
    while (true) {
        if (self.input_.receive(&event, portMAX_DELAY)) {
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
            const auto started = esp_timer_get_time();
#endif
            self.handleEvent(&event);
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
            self.display_.recordInputDuration(
                static_cast<std::uint32_t>(esp_timer_get_time() - started));
#endif
        }
    }
}

bool Navigator::start()
{
    BaseType_t result = xTaskCreate(taskEntry, "aiwatch_nav",
#if CONFIG_AIWATCH_MQCHAT_ENABLE
        6144,
#else
        4096,
#endif
        this, 4, nullptr);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create navigator task");
        return false;
    }
    return true;
}

} // namespace aiwatch
