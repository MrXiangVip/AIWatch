#include "lvgl_port.h"

#include <stdbool.h>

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

#include "app_config.h"

#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
#include "esp_lcd_qemu_rgb.h"
#endif

static const char *TAG = "aiwatch.lvgl";
static SemaphoreHandle_t s_lvgl_mutex;
static esp_lcd_panel_handle_t s_panel;
static lv_disp_draw_buf_t s_draw_buf;
static lv_disp_drv_t s_disp_drv;
static lv_color_t *s_buf1;
static lv_color_t *s_buf2;
static lv_obj_t *s_dim_layer;
static bool s_dimmed;

#define BL_PWM_MODE       LEDC_LOW_SPEED_MODE
#define BL_PWM_TIMER      LEDC_TIMER_0
#define BL_PWM_CHANNEL    LEDC_CHANNEL_0
#define BL_PWM_RES_BITS   LEDC_TIMER_10_BIT
#define BL_PWM_MAX_DUTY   ((1U << 10) - 1U)

#ifndef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
static bool panel_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                   esp_lcd_panel_io_event_data_t *event_data,
                                   void *user_ctx)
{
    (void)panel_io;
    (void)event_data;
    lv_disp_drv_t *disp_drv = (lv_disp_drv_t *)user_ctx;
    lv_disp_flush_ready(disp_drv);
    return false;
}
#endif

static void display_flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_map)
{
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1,
                                               area->x2 + 1, area->y2 + 1, color_map);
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
    // On success flush_ready() is called from panel_color_trans_done().
#endif
}

static void lvgl_tick_callback(void *arg)
{
    (void)arg;
    lv_tick_inc(1);
}

/* Must be called while holding the LVGL lock, or from the LVGL timer task. */
static void apply_backlight_locked(bool dimmed)
{
    s_dimmed = dimmed;
    uint32_t percent = dimmed ? AIWATCH_BL_DIM_PERCENT : 100U;

#ifndef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    // Real ST7789 board: backlight is driven by LEDC PWM on the configured GPIO.
    uint32_t duty = (BL_PWM_MAX_DUTY * percent) / 100U;
    ESP_ERROR_CHECK(ledc_set_duty(BL_PWM_MODE, BL_PWM_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(BL_PWM_MODE, BL_PWM_CHANNEL));
#endif

    // QEMU RGB has no PWM/backlight model. A translucent black layer gives a
    // visual dimming approximation while keeping the framebuffer contents.
    if (s_dim_layer != NULL) {
        if (dimmed) {
            lv_obj_clear_flag(s_dim_layer, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_dim_layer, LV_OBJ_FLAG_HIDDEN);
        }
    }

    ESP_LOGI(TAG, "backlight %s (%lu%%)", dimmed ? "dim" : "normal",
             (unsigned long)percent);
}

static void dim_layer_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && s_dimmed) {
        // Consume the first touch as a wake/activity event, not as a UI click.
        apply_backlight_locked(false);
        lv_disp_trig_activity(NULL);
    }
}

static void screen_inactivity_timer(lv_timer_t *timer)
{
    (void)timer;

    if (AIWATCH_SCREEN_TIMEOUT_MS == 0 || s_dimmed) {
        return;
    }

    // LVGL activity is updated by registered input devices or explicitly by
    // lvgl_port_notify_user_activity(). Periodic UI/network updates do not
    // reset it.
    if (lv_disp_get_inactive_time(NULL) >= AIWATCH_SCREEN_TIMEOUT_MS) {
        apply_backlight_locked(true);
    }
}

static void lvgl_task(void *arg)
{
    (void)arg;
    while (true) {
        if (lvgl_port_lock(20)) {
            uint32_t delay_ms = lv_timer_handler();
            lvgl_port_unlock();
            if (delay_ms < 5) {
                delay_ms = 5;
            }
            if (delay_ms > 50) {
                delay_ms = 50;
            }
            vTaskDelay(pdMS_TO_TICKS(delay_ms));
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void lvgl_port_init(void)
{
    s_lvgl_mutex = xSemaphoreCreateMutex();
    configASSERT(s_lvgl_mutex != NULL);

#ifdef CONFIG_AIWATCH_DISPLAY_QEMU_RGB
    esp_lcd_rgb_qemu_config_t qemu_panel_cfg = {
        .width = AIWATCH_DISPLAY_WIDTH,
        .height = AIWATCH_DISPLAY_HEIGHT,
        .bpp = RGB_QEMU_BPP_16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_rgb_qemu(&qemu_panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
#else
    spi_bus_config_t bus_cfg = {
        .sclk_io_num = CONFIG_AIWATCH_LCD_SCLK_GPIO,
        .mosi_io_num = CONFIG_AIWATCH_LCD_MOSI_GPIO,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = AIWATCH_DISPLAY_WIDTH * 40 * sizeof(lv_color_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = CONFIG_AIWATCH_LCD_CS_GPIO,
        .dc_gpio_num = CONFIG_AIWATCH_LCD_DC_GPIO,
        .spi_mode = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .on_color_trans_done = panel_color_trans_done,
        .user_ctx = &s_disp_drv,
    };
    esp_lcd_panel_io_handle_t io_handle = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                             &io_cfg, &io_handle));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel, 0, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    ledc_timer_config_t backlight_timer_cfg = {
        .speed_mode = BL_PWM_MODE,
        .duty_resolution = BL_PWM_RES_BITS,
        .timer_num = BL_PWM_TIMER,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&backlight_timer_cfg));

    ledc_channel_config_t backlight_channel_cfg = {
        .gpio_num = CONFIG_AIWATCH_LCD_BL_GPIO,
        .speed_mode = BL_PWM_MODE,
        .channel = BL_PWM_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BL_PWM_TIMER,
        .duty = BL_PWM_MAX_DUTY,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&backlight_channel_cfg));
#endif

    lv_init();
    size_t buffer_pixels = AIWATCH_DISPLAY_WIDTH * 40;
    s_buf1 = heap_caps_malloc(buffer_pixels * sizeof(lv_color_t), MALLOC_CAP_DMA);
    s_buf2 = heap_caps_malloc(buffer_pixels * sizeof(lv_color_t), MALLOC_CAP_DMA);
    configASSERT(s_buf1 != NULL && s_buf2 != NULL);
    lv_disp_draw_buf_init(&s_draw_buf, s_buf1, s_buf2, buffer_pixels);
    lv_disp_drv_init(&s_disp_drv);
    s_disp_drv.hor_res = AIWATCH_DISPLAY_WIDTH;
    s_disp_drv.ver_res = AIWATCH_DISPLAY_HEIGHT;
    s_disp_drv.flush_cb = display_flush;
    s_disp_drv.draw_buf = &s_draw_buf;
    lv_disp_drv_register(&s_disp_drv);

    s_dim_layer = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_dim_layer, AIWATCH_DISPLAY_WIDTH,
                    AIWATCH_DISPLAY_HEIGHT);
    lv_obj_set_pos(s_dim_layer, 0, 0);
    lv_obj_set_style_bg_color(s_dim_layer, lv_color_black(), 0);
    // Approximate a 5% PWM backlight in QEMU while keeping the UI outline visible.
    lv_obj_set_style_bg_opa(s_dim_layer, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_dim_layer, 0, 0);
    lv_obj_set_style_radius(s_dim_layer, 0, 0);
    lv_obj_clear_flag(s_dim_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_dim_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_dim_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_dim_layer, dim_layer_event_cb, LV_EVENT_CLICKED, NULL);

    lv_disp_trig_activity(NULL);
    lv_timer_create(screen_inactivity_timer, 500, NULL);

    const esp_timer_create_args_t tick_args = {
        .callback = lvgl_tick_callback,
        .name = "lvgl_tick",
    };
    esp_timer_handle_t tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 1000));
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", 4096, NULL, 4, NULL, 1);
    ESP_LOGI(TAG, "LVGL display ready (%dx%d)", AIWATCH_DISPLAY_WIDTH, AIWATCH_DISPLAY_HEIGHT);
}

bool lvgl_port_lock(unsigned int timeout_ms)
{
    return xSemaphoreTake(s_lvgl_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void lvgl_port_unlock(void)
{
    xSemaphoreGive(s_lvgl_mutex);
}

void lvgl_port_notify_user_activity(void)
{
    if (!lvgl_port_lock(100)) {
        return;
    }

    if (s_dimmed) {
        apply_backlight_locked(false);
    }
    lv_disp_trig_activity(NULL);

    lvgl_port_unlock();
}

void lvgl_port_set_dimmed(bool dimmed)
{
    if (!lvgl_port_lock(100)) {
        return;
    }

    if (dimmed != s_dimmed) {
        apply_backlight_locked(dimmed);
    }
    if (!dimmed) {
        lv_disp_trig_activity(NULL);
    }

    lvgl_port_unlock();
}

bool lvgl_port_is_dimmed(void)
{
    return s_dimmed;
}
