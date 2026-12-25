#pragma once
#include <atomic>
#include "sdkconfig.h"
#include "framework/services/display_control.hpp"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"

namespace aiwatch {
class Display final : public DisplayControl {
public:
    Display() = default;
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
    void init();
    bool lock(unsigned int timeout_ms) override;
    void unlock() override;
    void notifyActivity() override;
    void setDimmed(bool dimmed) override;
    bool isDimmed() const override;
    void recordInputDuration(std::uint32_t duration_us) override;
private:
    static bool panelColorTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void*);
    static void flush(lv_disp_drv_t*, const lv_area_t*, lv_color_t*);
    static void tickCallback(void*);
    static void dimLayerEvent(lv_event_t*);
    static void inactivityTimer(lv_timer_t*);
    static void taskEntry(void*);
    void applyBacklightLocked(bool dimmed);
    SemaphoreHandle_t lvgl_mutex_{};
    esp_lcd_panel_handle_t panel_{};
    lv_disp_draw_buf_t draw_buf_{};
    lv_disp_drv_t disp_drv_{};
    lv_color_t* buf1_{};
    lv_color_t* buf2_{};
    lv_obj_t* dim_layer_{};
    std::atomic_bool dimmed_{false};
#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    bool qemu_full_frame_{};
#endif
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    struct Timing {
        std::uint32_t count{};
        std::uint32_t max_us{};
        std::uint64_t total_us{};
        void add(std::uint32_t us) {
            ++count;
            total_us += us;
            if (us > max_us) max_us = us;
        }
        std::uint32_t average() const { return count ? total_us / count : 0; }
    };
    struct Performance {
        Timing lock_wait;
        Timing input;
        Timing handler;
        Timing render;
        Timing flush;
        Timing frame_submit;
        std::uint32_t max_flushes_per_frame{};
    };
    void reportPerformance();
    static void performanceTaskEntry(void* arg);
    portMUX_TYPE perf_mux_ = portMUX_INITIALIZER_UNLOCKED;
    Performance perf_{};
    std::uint32_t frame_flush_count_{}; // LVGL task only
    std::uint32_t frame_submit_us_{};   // LVGL task only
#endif
};
} // namespace aiwatch
