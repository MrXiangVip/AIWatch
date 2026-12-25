#pragma once
#include "sdkconfig.h"
#include "platform/display.hpp"
#if CONFIG_AIWATCH_TOUCH_ENABLE
#include "esp_lcd_touch.h"
#endif
namespace aiwatch {
class TouchInput final {
public:
    explicit TouchInput(Display& display) : display_(display) {}
    TouchInput(const TouchInput&) = delete;
    TouchInput& operator=(const TouchInput&) = delete;
    bool init();
private:
#if CONFIG_AIWATCH_TOUCH_ENABLE
    static void readCallback(lv_indev_drv_t*, lv_indev_data_t*);
    esp_lcd_touch_handle_t touch_{};
    lv_indev_drv_t indev_drv_{};
    lv_indev_t* indev_{};
    int16_t last_x_{};
    int16_t last_y_{};
#endif
    Display& display_;
};
} // namespace aiwatch
