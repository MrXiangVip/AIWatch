#pragma once
#include "lvgl.h"

namespace aiwatch::ui {
lv_obj_t* createScreen();
lv_obj_t* makeLabel(lv_obj_t* parent, const char* text, lv_align_t align,
                    lv_coord_t x, lv_coord_t y, lv_color_t color);
void setLabelText(lv_obj_t* label, const char* text);
// Common visual layout only; each application owns its own controls and behavior.
lv_obj_t* createDetailBody(lv_obj_t* parent, const char* title, const char* text);
} // namespace aiwatch::ui
