#include "framework/ui/toast.hpp"

namespace aiwatch {
void Toast::init()
{
    root_ = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(root_);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x24345C), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(root_, 14, LV_PART_MAIN);
    lv_obj_set_style_pad_all(root_, 10, LV_PART_MAIN);
    lv_obj_set_size(root_, 216, 42);
    lv_obj_align(root_, LV_ALIGN_BOTTOM_MID, 0, -42);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
    label_ = lv_label_create(root_);
    lv_obj_set_style_text_color(label_, lv_color_hex(0xF5F7FF), LV_PART_MAIN);
    lv_obj_set_width(label_, 196);
    lv_label_set_long_mode(label_, LV_LABEL_LONG_DOT);
    lv_obj_center(label_);
}

void Toast::show(const char* message)
{
    if (!root_ || !message) return;
    lv_label_set_text(label_, message);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_HIDDEN);
    if (timer_) lv_timer_del(timer_);
    timer_ = lv_timer_create(timerCallback, 1800, this);
    if (timer_) lv_timer_set_repeat_count(timer_, 1);
}

void Toast::timerCallback(lv_timer_t* timer)
{
    auto& self = *static_cast<Toast*>(timer->user_data);
    lv_obj_add_flag(self.root_, LV_OBJ_FLAG_HIDDEN);
    self.timer_ = nullptr; // LVGL deletes a one-shot timer after its callback.
}
} // namespace aiwatch
