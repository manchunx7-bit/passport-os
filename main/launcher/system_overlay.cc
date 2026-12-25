#include "launcher/system_overlay.h"

#include "app_fonts.h"
#include "bsp_display.h"
#include "lvgl.h"
#include "ui_pixel.h"
#include "app_locale.h"

#include <atomic>

namespace {

lv_obj_t *s_card;
lv_obj_t *s_label;
lv_timer_t *s_timer;
lv_obj_t *s_mic_badge = nullptr;
lv_obj_t *s_mic_lbl = nullptr;
std::atomic<uint32_t> s_serial{0};

void delete_card() {
    if (s_timer) { lv_timer_delete(s_timer); s_timer = nullptr; }
    if (s_card) { lv_obj_delete(s_card); s_card = nullptr; s_label = nullptr; }
}

}  // namespace

uint32_t system_overlay_serial(void) { return s_serial.load(); }

void system_overlay_show(const char *text, uint32_t ms) {
    if (!bsp_lvgl_lock(500)) return;
    if (!s_card) {
        // Created on demand and deleted when hidden: the C3 heap has no room
        // for a permanent layer that is shown a few times a day.
        s_card = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_card, 200, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(s_card, 0, 0);
        lv_obj_set_style_bg_color(s_card, lv_color_hex(UI_PAPER), 0);
        lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(s_card, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_border_width(s_card, 2, 0);
        lv_obj_set_style_pad_all(s_card, 12, 0);
        lv_obj_align(s_card, LV_ALIGN_CENTER, 0, 0);
        s_label = ui_pixel_label(s_card, "", &buddy_font_16, UI_TEXT);
        lv_obj_set_width(s_label, LV_PCT(100));
        lv_obj_set_style_text_align(s_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(s_label, 6, 0);
    }
    lv_label_set_text(s_label, text);
    ++s_serial;
    if (s_timer) { lv_timer_delete(s_timer); s_timer = nullptr; }
    if (ms) {
        s_timer = lv_timer_create([](lv_timer_t *) { delete_card(); }, ms, nullptr);
        lv_timer_set_repeat_count(s_timer, 1);
    }
    bsp_lvgl_unlock();
}

void system_overlay_hide(void) {
    if (!bsp_lvgl_lock(500)) return;
    delete_card();
    bsp_lvgl_unlock();
}

bool system_overlay_mic_badge(bool active, bool hw_ptt) {
    if (!bsp_lvgl_lock(200)) return false;
    if (!active) {
        if (s_mic_badge) {
            lv_obj_delete(s_mic_badge);
            s_mic_badge = nullptr;
            s_mic_lbl = nullptr;
        }
        bsp_lvgl_unlock();
        return true;
    }
    if (!s_mic_badge) {
        ++s_serial;
        s_mic_badge = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(s_mic_badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_mic_badge, LV_SIZE_CONTENT, 24);
        lv_obj_set_style_radius(s_mic_badge, 12, 0);
        lv_obj_set_style_bg_color(s_mic_badge, lv_color_hex(0x280B0C), 0);
        lv_obj_set_style_bg_opa(s_mic_badge, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(s_mic_badge, lv_color_hex(0xFF3B30), 0);
        lv_obj_set_style_border_width(s_mic_badge, 1, 0);
        lv_obj_set_style_pad_hor(s_mic_badge, 10, 0);
        lv_obj_set_style_pad_ver(s_mic_badge, 2, 0);
        lv_obj_set_flex_flow(s_mic_badge, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_mic_badge, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(s_mic_badge, 6, 0);
        lv_obj_align(s_mic_badge, LV_ALIGN_TOP_MID, 0, 4);

        lv_obj_t *dot = lv_obj_create(s_mic_badge);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_radius(dot, 4, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(0xFF3B30), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, 0, 0);

        s_mic_lbl = ui_pixel_label(s_mic_badge, "", &buddy_font_16, 0xFFFFFF);
    }
    if (s_mic_lbl) {
        lv_label_set_text(s_mic_lbl, hw_ptt ? PASSPORT_TR("说话中 松开结束", "說話中 放開結束") : PASSPORT_TR("无线麦收音中", "無線麥收音中"));
    }
    bsp_lvgl_unlock();
    return true;
}

extern "C" void passport_internet_notice(bool captive) {
    system_overlay_show(captive ? PASSPORT_TR("该网络可能需网页登录", "該網路可能需網頁登入") : PASSPORT_TR("已连 Wi-Fi，外网未确认", "已連 Wi-Fi，外網未確認"), 5000);
}
