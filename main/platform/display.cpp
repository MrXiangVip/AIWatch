#include "platform/display.hpp"
#include "framework/ui/lvgl_lock.hpp"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "app_config.hpp"
#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
#include "esp_lcd_qemu_rgb.h"
#endif

namespace aiwatch {

static const char *TAG = "aiwatch.lvgl";

static constexpr auto BL_PWM_MODE = LEDC_LOW_SPEED_MODE;
static constexpr auto BL_PWM_TIMER = LEDC_TIMER_0;
static constexpr auto BL_PWM_CHANNEL = LEDC_CHANNEL_0;
static constexpr auto BL_PWM_RES_BITS = LEDC_TIMER_10_BIT;
static constexpr uint32_t BL_PWM_MAX_DUTY = (1U << 10) - 1U;

#ifndef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
bool Display::panelColorTransDone(esp_lcd_panel_io_handle_t panel_io,
                                   esp_lcd_panel_io_event_data_t *event_data,
                                   void *user_ctx)
{
    (void)panel_io;
    (void)event_data;
    lv_disp_drv_t *disp_drv = static_cast<lv_disp_drv_t*>(user_ctx);
    lv_disp_flush_ready(disp_drv);
    return false;
}
#endif

void Display::flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_map)
{
    auto& self = *static_cast<Display*>(disp_drv->user_data);
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    const auto started = esp_timer_get_time();
#endif
    esp_err_t err = esp_lcd_panel_draw_bitmap(self.panel_, area->x1, area->y1,
                                               area->x2 + 1, area->y2 + 1, color_map);
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    const auto elapsed = static_cast<std::uint32_t>(esp_timer_get_time() - started);
    ++self.frame_flush_count_;
    self.frame_submit_us_ += elapsed;
    portENTER_CRITICAL(&self.perf_mux_);
    self.perf_.flush.add(elapsed);
    if (lv_disp_flush_is_last(disp_drv)) {
        self.perf_.frame_submit.add(self.frame_submit_us_);
        if (self.frame_flush_count_ > self.perf_.max_flushes_per_frame)
            self.perf_.max_flushes_per_frame = self.frame_flush_count_;
        self.frame_flush_count_ = 0;
        self.frame_submit_us_ = 0;
    }
    portEXIT_CRITICAL(&self.perf_mux_);
#endif
#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    // The QEMU RGB driver hands pixels to the emulator synchronously; there
    // is no SPI transfer-done interrupt, so LVGL can recycle the buffer now.
    (void)err;
    lv_disp_flush_ready(disp_drv);
#else
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "panel draw failed: %s", esp_err_to_name(err));
        lv_disp_flush_ready(disp_drv);
    }
    // On success flush_ready() is called from panelColorTransDone().
#endif
}

void Display::tickCallback(void *arg)
{
    (void)arg;
    lv_tick_inc(1);
}

/* Must be called while holding the LVGL lock, or from the LVGL timer task. */
void Display::applyBacklightLocked(bool dimmed)
{
    dimmed_ = dimmed;
    uint32_t percent = dimmed ? config::DimPercent : 100U;

#ifndef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    // Real ST7789 board: backlight is driven by LEDC PWM on the configured GPIO.
    uint32_t duty = (BL_PWM_MAX_DUTY * percent) / 100U;
    ESP_ERROR_CHECK(ledc_set_duty(BL_PWM_MODE, BL_PWM_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(BL_PWM_MODE, BL_PWM_CHANNEL));
#endif

    // QEMU RGB has no PWM/backlight model. A translucent black layer gives a
    // visual dimming approximation while keeping the framebuffer contents.
    if (dim_layer_ != nullptr) {
        if (dimmed) {
            lv_obj_clear_flag(dim_layer_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(dim_layer_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    ESP_LOGI(TAG, "backlight %s (%lu%%)", dimmed ? "dim" : "normal",
             static_cast<unsigned long>(percent));
}

void Display::dimLayerEvent(lv_event_t *event)
{
    auto& self = *static_cast<Display*>(lv_event_get_user_data(event));
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && self.dimmed_) {
        // Consume the first touch as a wake/activity event, not as a UI click.
        self.applyBacklightLocked(false);
        lv_disp_trig_activity(nullptr);
    }
}

void Display::inactivityTimer(lv_timer_t *timer)
{
    auto& self = *static_cast<Display*>(timer->user_data);

    if (config::ScreenTimeoutMs == 0 || self.dimmed_) {
        return;
    }

    // LVGL activity is updated by registered input devices or explicitly by
    // notifyActivity(). Periodic UI/network updates do not
    // reset it.
    if (lv_disp_get_inactive_time(nullptr) >= config::ScreenTimeoutMs) {
        self.applyBacklightLocked(true);
    }
}

void Display::taskEntry(void *arg)
{
    auto& self = *static_cast<Display*>(arg);
    while (true) {
        uint32_t delay_ms = 5;
        {
            LvglLock guard{self, 20};
            if (guard) {
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
                const auto started = esp_timer_get_time();
                const auto previous_flushes = self.perf_.flush.count;
#endif
                delay_ms = lv_timer_handler();
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
                const auto elapsed = static_cast<std::uint32_t>(esp_timer_get_time() - started);
                portENTER_CRITICAL(&self.perf_mux_);
                self.perf_.handler.add(elapsed);
                if (self.perf_.flush.count != previous_flushes) self.perf_.render.add(elapsed);
                portEXIT_CRITICAL(&self.perf_mux_);
#endif
                if (delay_ms < 5) delay_ms = 5;
                if (delay_ms > 50) delay_ms = 50;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

void Display::init()
{
    lvgl_mutex_ = xSemaphoreCreateMutex();
    configASSERT(lvgl_mutex_ != nullptr);

#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    esp_lcd_rgb_qemu_config_t qemu_panel_cfg{};
    qemu_panel_cfg.width = config::DisplayWidth;
    qemu_panel_cfg.height = config::DisplayHeight;
    qemu_panel_cfg.bpp = RGB_QEMU_BPP_16;
    ESP_ERROR_CHECK(esp_lcd_new_rgb_qemu(&qemu_panel_cfg, &panel_));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_));
#else
    spi_bus_config_t bus_cfg{};
    bus_cfg.sclk_io_num = CONFIG_AIWATCH_LCD_SCLK_GPIO;
    bus_cfg.mosi_io_num = CONFIG_AIWATCH_LCD_MOSI_GPIO;
    bus_cfg.miso_io_num = -1;
    bus_cfg.quadwp_io_num = -1;
    bus_cfg.quadhd_io_num = -1;
    bus_cfg.max_transfer_sz = config::DisplayWidth * 40 * sizeof(lv_color_t);
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg{};
    io_cfg.cs_gpio_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_LCD_CS_GPIO);
    io_cfg.dc_gpio_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_LCD_DC_GPIO);
    io_cfg.spi_mode = 0;
    io_cfg.lcd_cmd_bits = 8;
    io_cfg.lcd_param_bits = 8;
    io_cfg.pclk_hz = 40 * 1000 * 1000;
    io_cfg.trans_queue_depth = 10;
    io_cfg.on_color_trans_done = panelColorTransDone;
    io_cfg.user_ctx = &disp_drv_;
    esp_lcd_panel_io_handle_t io_handle = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST),
                                             &io_cfg, &io_handle));

    esp_lcd_panel_dev_config_t panel_cfg{};
    panel_cfg.reset_gpio_num = GPIO_NUM_NC;
    panel_cfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_cfg.bits_per_pixel = 16;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_cfg, &panel_));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_, 0, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

    ledc_timer_config_t backlight_timer_cfg{};
    backlight_timer_cfg.speed_mode = BL_PWM_MODE;
    backlight_timer_cfg.duty_resolution = BL_PWM_RES_BITS;
    backlight_timer_cfg.timer_num = BL_PWM_TIMER;
    backlight_timer_cfg.freq_hz = 5000;
    backlight_timer_cfg.clk_cfg = LEDC_AUTO_CLK;
    ESP_ERROR_CHECK(ledc_timer_config(&backlight_timer_cfg));

    ledc_channel_config_t backlight_channel_cfg{};
    backlight_channel_cfg.gpio_num = CONFIG_AIWATCH_LCD_BL_GPIO;
    backlight_channel_cfg.speed_mode = BL_PWM_MODE;
    backlight_channel_cfg.channel = BL_PWM_CHANNEL;
    backlight_channel_cfg.intr_type = LEDC_INTR_DISABLE;
    backlight_channel_cfg.timer_sel = BL_PWM_TIMER;
    backlight_channel_cfg.duty = BL_PWM_MAX_DUTY;
    backlight_channel_cfg.hpoint = 0;
    ESP_ERROR_CHECK(ledc_channel_config(&backlight_channel_cfg));
#endif

    lv_init();
    size_t buffer_pixels = config::DisplayWidth * 40;
#if CONFIG_AIWATCH_QEMU_FULL_FRAME
    static_assert(sizeof(lv_color_t) == 2, "QEMU RGB565 requires LVGL 16-bit color");
    const size_t full_pixels = config::DisplayWidth * config::DisplayHeight;
    const size_t full_bytes = full_pixels * sizeof(lv_color_t);
    buf1_ = static_cast<lv_color_t*>(heap_caps_malloc(full_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (buf1_) {
        qemu_full_frame_ = true;
        buffer_pixels = full_pixels;
    } else {
        ESP_LOGW(TAG, "QEMU full-frame allocation failed (%zu bytes, largest=%zu); using 40-line buffers",
            full_bytes, heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
#endif
    if (!buf1_) {
        // Real SPI panels retain the original DMA-capable partial double buffer.
        // QEMU also uses this path for A/B comparison or allocation fallback.
        buf1_ = static_cast<lv_color_t*>(heap_caps_malloc(buffer_pixels * sizeof(lv_color_t), MALLOC_CAP_DMA));
        buf2_ = static_cast<lv_color_t*>(heap_caps_malloc(buffer_pixels * sizeof(lv_color_t), MALLOC_CAP_DMA));
        if (!buf1_ || !buf2_) {
            heap_caps_free(buf1_);
            heap_caps_free(buf2_);
            buf1_ = buf2_ = nullptr;
            ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
        }
    }
    lv_disp_draw_buf_init(&draw_buf_, buf1_, buf2_, buffer_pixels);
    lv_disp_drv_init(&disp_drv_);
    disp_drv_.hor_res = config::DisplayWidth;
    disp_drv_.ver_res = config::DisplayHeight;
    disp_drv_.flush_cb = flush;
    disp_drv_.draw_buf = &draw_buf_;
    disp_drv_.user_data = this;
#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    disp_drv_.full_refresh = qemu_full_frame_;
    ESP_LOGI(TAG, "QEMU render mode=%s buffer_bytes=%zu buffers=%u",
        qemu_full_frame_ ? "full" : "chunked", buffer_pixels * sizeof(lv_color_t), buf2_ ? 2U : 1U);
#endif
    lv_disp_drv_register(&disp_drv_);

    dim_layer_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(dim_layer_, config::DisplayWidth,
                    config::DisplayHeight);
    lv_obj_set_pos(dim_layer_, 0, 0);
    lv_obj_set_style_bg_color(dim_layer_, lv_color_black(), 0);
    // Approximate a 5% PWM backlight in QEMU while keeping the UI outline visible.
    lv_obj_set_style_bg_opa(dim_layer_, LV_OPA_70, 0);
    lv_obj_set_style_border_width(dim_layer_, 0, 0);
    lv_obj_set_style_radius(dim_layer_, 0, 0);
    lv_obj_clear_flag(dim_layer_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(dim_layer_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(dim_layer_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(dim_layer_, dimLayerEvent, LV_EVENT_CLICKED, this);

    lv_disp_trig_activity(nullptr);
    lv_timer_create(inactivityTimer, 500, this);

    esp_timer_create_args_t tick_args{};
    tick_args.callback = tickCallback;
    tick_args.name = "lvgl_tick";
    esp_timer_handle_t tick_timer = nullptr;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 1000));
    BaseType_t task_result = xTaskCreatePinnedToCore(taskEntry, "lvgl",
#if CONFIG_AIWATCH_MQCHAT_ENABLE
        6144,
#else
        4096,
#endif
        this, 4, nullptr, 1);
    configASSERT(task_result == pdPASS);
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    ESP_ERROR_CHECK(xTaskCreate(performanceTaskEntry, "qemu_perf", 3072, this, 1, nullptr)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    ESP_LOGI(TAG, "LVGL display ready (%dx%d)", config::DisplayWidth, config::DisplayHeight);
}

bool Display::lock(unsigned int timeout_ms)
{
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    const auto started = esp_timer_get_time();
#endif
    const TickType_t timeout = timeout_ms == DisplayControl::WaitForever
        ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    const bool acquired = xSemaphoreTake(lvgl_mutex_, timeout) == pdTRUE;
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    const auto elapsed = static_cast<std::uint32_t>(esp_timer_get_time() - started);
    portENTER_CRITICAL(&perf_mux_);
    perf_.lock_wait.add(elapsed);
    portEXIT_CRITICAL(&perf_mux_);
#endif
    return acquired;
}

void Display::unlock()
{
    xSemaphoreGive(lvgl_mutex_);
}

void Display::notifyActivity()
{
    LvglLock guard{*this, DisplayControl::WaitForever};
    if (!guard) {
        return;
    }

    if (dimmed_) {
        applyBacklightLocked(false);
    }
    lv_disp_trig_activity(nullptr);
}

void Display::setDimmed(bool dimmed)
{
    LvglLock guard{*this, DisplayControl::WaitForever};
    if (!guard) {
        return;
    }

    if (dimmed != dimmed_) {
        applyBacklightLocked(dimmed);
    }
    if (!dimmed) {
        lv_disp_trig_activity(nullptr);
    }
}

bool Display::isDimmed() const
{
    return dimmed_;
}

void Display::recordInputDuration(std::uint32_t duration_us)
{
#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
    portENTER_CRITICAL(&perf_mux_);
    perf_.input.add(duration_us);
    portEXIT_CRITICAL(&perf_mux_);
#else
    (void)duration_us;
#endif
}

#if CONFIG_AIWATCH_QEMU_PERF_ENABLE
void Display::performanceTaskEntry(void* arg)
{
    auto& self = *static_cast<Display*>(arg);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        // Low-priority observer: serial output never stalls the LVGL task.
        self.reportPerformance();
    }
}

void Display::reportPerformance()
{
    portENTER_CRITICAL(&perf_mux_);
    const auto stats = perf_;
    portEXIT_CRITICAL(&perf_mux_);
    // Cumulative microseconds, not FPS: a static page is intentionally idle.
    ESP_LOGI("aiwatch.perf", "frames=%lu flushes=%lu max_flushes=%lu "
        "flush_avg_us=%lu flush_max_us=%lu frame_submit_avg_us=%lu frame_submit_max_us=%lu",
        static_cast<unsigned long>(stats.frame_submit.count),
        static_cast<unsigned long>(stats.flush.count),
        static_cast<unsigned long>(stats.max_flushes_per_frame),
        static_cast<unsigned long>(stats.flush.average()),
        static_cast<unsigned long>(stats.flush.max_us),
        static_cast<unsigned long>(stats.frame_submit.average()),
        static_cast<unsigned long>(stats.frame_submit.max_us));
    ESP_LOGI("aiwatch.perf", "handlers=%lu handler_avg_us=%lu handler_max_us=%lu "
        "renders=%lu render_avg_us=%lu render_max_us=%lu "
        "inputs=%lu input_avg_us=%lu input_max_us=%lu lock_avg_us=%lu lock_max_us=%lu",
        static_cast<unsigned long>(stats.handler.count),
        static_cast<unsigned long>(stats.handler.average()),
        static_cast<unsigned long>(stats.handler.max_us),
        static_cast<unsigned long>(stats.render.count),
        static_cast<unsigned long>(stats.render.average()),
        static_cast<unsigned long>(stats.render.max_us),
        static_cast<unsigned long>(stats.input.count),
        static_cast<unsigned long>(stats.input.average()),
        static_cast<unsigned long>(stats.input.max_us),
        static_cast<unsigned long>(stats.lock_wait.average()),
        static_cast<unsigned long>(stats.lock_wait.max_us));
    ESP_LOGI("aiwatch.perf", "heap_free=%u heap_min=%u heap_largest=%u",
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
}
#endif

} // namespace aiwatch
