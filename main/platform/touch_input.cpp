#include "platform/touch_input.hpp"
#include "framework/ui/lvgl_lock.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "lvgl.h"
#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_cst816s.h"
#include "esp_lcd_touch_ft5x06.h"

namespace aiwatch {

#if CONFIG_AIWATCH_TOUCH_ENABLE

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

void TouchInput::readCallback(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    auto& self = *static_cast<TouchInput*>(driver->user_data);
    if (self.touch_ == nullptr || data == nullptr) {
        return;
    }

    uint16_t x = 0;
    uint16_t y = 0;
    uint8_t point_count = 0;

    esp_lcd_touch_read_data(self.touch_);
    bool pressed = esp_lcd_touch_get_coordinates(self.touch_, &x, &y, nullptr,
                                                &point_count, 1);

    if (pressed && point_count > 0) {
        self.last_x_ = static_cast<int16_t>(x);
        self.last_y_ = static_cast<int16_t>(y);
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }

    data->point.x = self.last_x_;
    data->point.y = self.last_y_;
}

bool TouchInput::init()
{
    if (CONFIG_AIWATCH_TOUCH_SDA_GPIO < 0 || CONFIG_AIWATCH_TOUCH_SCL_GPIO < 0) {
        ESP_LOGI(TAG, "touch I2C pins not configured; pointer input disabled");
        return true;
    }

    i2c_master_bus_config_t bus_config{};
    bus_config.i2c_port = CONFIG_AIWATCH_TOUCH_I2C_PORT;
    bus_config.sda_io_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_TOUCH_SDA_GPIO);
    bus_config.scl_io_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_TOUCH_SCL_GPIO);
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.intr_priority = 0;
    bus_config.trans_queue_depth = 0;
    bus_config.flags.enable_internal_pullup = true;

    i2c_master_bus_handle_t i2c_bus = nullptr;
    esp_err_t err = i2c_new_master_bus(&bus_config, &i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C master bus init failed: %s", esp_err_to_name(err));
        return false;
    }

    // The vendor macros use C designated-initializer order. Assign explicitly
    // so this remains valid C++17 across SDK field-order changes.
    esp_lcd_panel_io_i2c_config_t io_config{};
#if CONFIG_AIWATCH_TOUCH_IC_CST816S
    io_config.dev_addr = ESP_LCD_TOUCH_IO_I2C_CST816S_ADDRESS;
#elif CONFIG_AIWATCH_TOUCH_IC_FT5X06
    io_config.dev_addr = ESP_LCD_TOUCH_IO_I2C_FT5x06_ADDRESS;
#else
    ESP_LOGW(TAG, "no touch controller selected");
    return false;
#endif
    io_config.scl_speed_hz = 100000;
    io_config.control_phase_bytes = 1;
    io_config.lcd_cmd_bits = 8;
    io_config.flags.disable_control_phase = 1;

    esp_lcd_panel_io_handle_t panel_io = nullptr;
    err = esp_lcd_new_panel_io_i2c(i2c_bus, &io_config, &panel_io);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch panel IO init failed: %s", esp_err_to_name(err));
        return false;
    }

    esp_lcd_touch_config_t touch_config{};
    touch_config.x_max = CONFIG_AIWATCH_TOUCH_X_MAX;
    touch_config.y_max = CONFIG_AIWATCH_TOUCH_Y_MAX;
    touch_config.rst_gpio_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_TOUCH_RST_GPIO);
    touch_config.int_gpio_num = static_cast<gpio_num_t>(CONFIG_AIWATCH_TOUCH_INT_GPIO);
    touch_config.levels.reset = 0;
    touch_config.levels.interrupt = 0;
    touch_config.flags.swap_xy = AIWATCH_TOUCH_SWAP_XY_BOOL;
    touch_config.flags.mirror_x = AIWATCH_TOUCH_MIRROR_X_BOOL;
    touch_config.flags.mirror_y = AIWATCH_TOUCH_MIRROR_Y_BOOL;
#if CONFIG_AIWATCH_TOUCH_IC_CST816S
    err = esp_lcd_touch_new_i2c_cst816s(panel_io, &touch_config, &touch_);
#elif CONFIG_AIWATCH_TOUCH_IC_FT5X06
    err = esp_lcd_touch_new_i2c_ft5x06(panel_io, &touch_config, &touch_);
#endif

    if (err != ESP_OK || touch_ == nullptr) {
        ESP_LOGW(TAG, "touch controller init failed: %s", esp_err_to_name(err));
        touch_ = nullptr;
        return false;
    }

    LvglLock guard{display_, 1000};
    if (!guard) {
        ESP_LOGW(TAG, "LVGL lock timeout while registering touch");
        return false;
    }

    lv_indev_drv_init(&indev_drv_);
    indev_drv_.type = LV_INDEV_TYPE_POINTER;
    indev_drv_.read_cb = readCallback;
    indev_drv_.user_data = this;
    indev_ = lv_indev_drv_register(&indev_drv_);

    if (indev_ == nullptr) {
        ESP_LOGW(TAG, "LVGL touch indev registration failed");
        return false;
    }

    ESP_LOGI(TAG, "touch input ready (SDA=%d SCL=%d)",
             CONFIG_AIWATCH_TOUCH_SDA_GPIO, CONFIG_AIWATCH_TOUCH_SCL_GPIO);
    return true;
}

#else

bool TouchInput::init()
{
    return true;
}

#endif

} // namespace aiwatch
