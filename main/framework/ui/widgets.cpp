#include "framework/ui/widgets.hpp"

namespace aiwatch::ui {
lv_obj_t* createScreen()
{
    auto* screen = lv_obj_create(nullptr);
    if (screen) {
        lv_obj_set_style_bg_color(screen, lv_color_hex(0x0B1020), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);
    }
    return screen;
}

lv_obj_t* makeLabel(lv_obj_t* parent, const char* text, lv_align_t align,
                    lv_coord_t x, lv_coord_t y, lv_color_t color)
{
    auto* label = lv_label_create(parent);
    if (!label) return nullptr;
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    lv_obj_align(label, align, x, y);
    return label;
}

void setLabelText(lv_obj_t* label, const char* text)
{
    if (label && text) lv_label_set_text(label, text);
}

lv_obj_t* createDetailBody(lv_obj_t* parent, const char* title, const char* text)
{
    if (!makeLabel(parent, title, LV_ALIGN_TOP_MID, 0, 24, lv_color_hex(0xF5F7FF)))
        return nullptr;
    auto* body = makeLabel(parent, text, LV_ALIGN_CENTER, 0, 8, lv_color_hex(0xB5C7FF));
    if (!body) return nullptr;
    lv_obj_set_width(body, 204);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    if (!makeLabel(parent, "Back / Home: app list", LV_ALIGN_BOTTOM_MID,
                   0, -10, lv_color_hex(0x7180A6))) return nullptr;
    return body;
}
} // namespace aiwatch::ui
