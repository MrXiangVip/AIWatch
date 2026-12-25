#include "framework/app/app_host.hpp"
#include "framework/ui/widgets.hpp"
#include "esp_log.h"
#include <new>
#include "sdkconfig.h"
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
#include "esp_timer.h"
#endif

namespace aiwatch {
bool AppHost::init()
{
    if (screens_) return true;
    if (!registry_.validate()) return false;
    screens_.reset(new (std::nothrow) lv_obj_t*[registry_.size()]{});
    return static_cast<bool>(screens_);
}

bool AppHost::open(AppId id)
{
    const auto* next = registry_.find(id);
    if (!next || !screens_) return false;
    if (active_ == next) return true;
    auto& screen = screens_[next - registry_.begin()];
    if (!screen) {
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
        const auto started = esp_timer_get_time();
#endif
        screen = ui::createScreen();
        if (!screen) return false;
        if (!next->instance.create(screen)) {
            next->instance.destroy();
            lv_obj_del(screen);
            screen = nullptr;
            ESP_LOGE("aiwatch.apps", "failed to create app %u", static_cast<unsigned>(id));
            return false;
        }
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
        ESP_LOGI("aiwatch.apps", "created app %u create_us=%lld", static_cast<unsigned>(id),
                 static_cast<long long>(esp_timer_get_time() - started));
#else
        ESP_LOGI("aiwatch.apps", "created app %u", static_cast<unsigned>(id));
#endif
    }
    close();
    active_ = next;
    active_->instance.onStateChanged(state_.snapshot());
    lv_scr_load(screen);
    active_->instance.onEnter();
    ESP_LOGI("aiwatch.apps", "entered app %u", static_cast<unsigned>(id));
    return true;
}

void AppHost::close()
{
    if (!active_) return;
    active_->instance.onExit();
    ESP_LOGI("aiwatch.apps", "exited app %u", static_cast<unsigned>(active_->id));
    active_ = nullptr;
}

void AppHost::notifyStateChanged()
{
    if (active_) active_->instance.onStateChanged(state_.snapshot());
}

bool AppHost::handleInput(const InputEvent& event)
{
    return active_ && active_->instance.onInput(event);
}

bool AppHost::release(AppId id)
{
    const auto* entry = registry_.find(id);
    if (!entry || !screens_ || entry == active_) return false;
    auto& screen = screens_[entry - registry_.begin()];
    if (!screen) return true;
    // close() alone does not replace the display's active screen.
    if (lv_scr_act() == screen) return false;
    entry->instance.destroy();
    lv_obj_del(screen);
    screen = nullptr;
    return true;
}
} // namespace aiwatch
