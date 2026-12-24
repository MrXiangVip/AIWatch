#include "touch_input.h"

#include "esp_err.h"
#include "esp_log.h"

#include "lvgl.h"

#include "lvgl_port.h"

#if CONFIG_AIWATCH_TOUCH_ENABLE
#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_touch.h"

#if CONFIG_AIWATCH_TOUCH_IC_CST816S
#include "esp_lcd_touch_cst816s.h"
#elif CONFIG_AIWATCH_TOUCH_IC_FT5X06
#include "esp_lcd_touch_ft5x06.h"
#endif

static const char *TAG = "aiwatch.touch";

/* Disabled Kconfig bools are absent from sdkconfig.h rather than defined as 0. */
#ifdef CONFIG_AIWATCH_TOUCH_SWAP_XY
#define AIWATCH_TOUCH_SWAP_XY_BOOL 1
#else
#define AIWATCH_TOUCH_SWAP_XY_BOOL 0
#endif
#ifdef CONFIG_AIWATCH_TOUCH_MIRROR_X
#define AIWATCH_TOUCH_MIRROR_X_BOOL 1
#else
#define AIWATCH_TOUCH_MIRROR_X_BOOL 0
#endif
#ifdef CONFIG_AIWATCH_TOUCH_MIRROR_Y
#define AIWATCH_TOUCH_MIRROR_Y_BOOL 1
#else
#define AIWATCH_TOUCH_MIRROR_Y_BOOL 0
#endif

static esp_lcd_touch_handle_t s_touch;
static lv_indev_drv_t s_indev_drv;
static lv_indev_t *s_indev;
static int16_t s_last_x;
static int16_t s_last_y;

static void touch_read_cb(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    (void)driver;
    if (s_touch == NULL || data == NULL) {
        return;
    }

    uint16_t x = 0;
    uint16_t y = 0;
    uint8_t point_count = 0;

    esp_lcd_touch_read_data(s_touch);
    bool pressed = esp_lcd_touch_get_coordinates(s_touch, &x, &y, NULL,
                                                &point_count, 1);

    if (pressed && point_count > 0) {
        s_last_x = (int16_t)x;
        s_last_y = (int16_t)y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }

    data->point.x = s_last_x;
    data->point.y = s_last_y;
}

bool touch_input_init(void)
{
    if (CONFIG_AIWATCH_TOUCH_SDA_GPIO < 0 || CONFIG_AIWATCH_TOUCH_SCL_GPIO < 0) {
        ESP_LOGI(TAG, "touch I2C pins not configured; pointer input disabled");
        return true;
    }

    i2c_master_bus_config_t bus_config = {
        .i2c_port = CONFIG_AIWATCH_TOUCH_I2C_PORT,
        .sda_io_num = CONFIG_AIWATCH_TOUCH_SDA_GPIO,
        .scl_io_num = CONFIG_AIWATCH_TOUCH_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags = {
            .enable_internal_pullup = true,
        },
    };

    i2c_master_bus_handle_t i2c_bus = NULL;
    esp_err_t err = i2c_new_master_bus(&bus_config, &i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C master bus init failed: %s", esp_err_to_name(err));
        return false;
    }

#if CONFIG_AIWATCH_TOUCH_IC_CST816S
    const esp_lcd_panel_io_i2c_config_t io_config =
        ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
#elif CONFIG_AIWATCH_TOUCH_IC_FT5X06
    const esp_lcd_panel_io_i2c_config_t io_config =
        ESP_LCD_TOUCH_IO_I2C_FT5X06_CONFIG();
#else
    ESP_LOGW(TAG, "no touch controller selected");
    return false;
#endif

    esp_lcd_panel_io_handle_t panel_io = NULL;
    err = esp_lcd_new_panel_io_i2c(i2c_bus, &io_config, &panel_io);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch panel IO init failed: %s", esp_err_to_name(err));
        return false;
    }

    esp_lcd_touch_config_t touch_config = {
        .x_max = CONFIG_AIWATCH_TOUCH_X_MAX,
        .y_max = CONFIG_AIWATCH_TOUCH_Y_MAX,
        .rst_gpio_num = CONFIG_AIWATCH_TOUCH_RST_GPIO,
        .int_gpio_num = CONFIG_AIWATCH_TOUCH_INT_GPIO,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = AIWATCH_TOUCH_SWAP_XY_BOOL,
            .mirror_x = AIWATCH_TOUCH_MIRROR_X_BOOL,
            .mirror_y = AIWATCH_TOUCH_MIRROR_Y_BOOL,
        },
    };

#if CONFIG_AIWATCH_TOUCH_IC_CST816S
    err = esp_lcd_touch_new_i2c_cst816s(panel_io, &touch_config, &s_touch);
#elif CONFIG_AIWATCH_TOUCH_IC_FT5X06
    err = esp_lcd_touch_new_i2c_ft5x06(panel_io, &touch_config, &s_touch);
#endif

    if (err != ESP_OK || s_touch == NULL) {
        ESP_LOGW(TAG, "touch controller init failed: %s", esp_err_to_name(err));
        s_touch = NULL;
        return false;
    }

    if (!lvgl_port_lock(1000)) {
        ESP_LOGW(TAG, "LVGL lock timeout while registering touch");
        return false;
    }

    lv_indev_drv_init(&s_indev_drv);
    s_indev_drv.type = LV_INDEV_TYPE_POINTER;
    s_indev_drv.read_cb = touch_read_cb;
    s_indev = lv_indev_drv_register(&s_indev_drv);
    lvgl_port_unlock();

    if (s_indev == NULL) {
        ESP_LOGW(TAG, "LVGL touch indev registration failed");
        return false;
    }

    ESP_LOGI(TAG, "touch input ready (SDA=%d SCL=%d)",
             CONFIG_AIWATCH_TOUCH_SDA_GPIO, CONFIG_AIWATCH_TOUCH_SCL_GPIO);
    return true;
}

#else

bool touch_input_init(void)
{
    return true;
}

#endif
