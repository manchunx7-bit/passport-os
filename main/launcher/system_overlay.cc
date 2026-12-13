#include "launcher/system_overlay.h"

#include "app_fonts.h"
#include "bsp_display.h"
#include "lvgl.h"
#include "ui_pixel.h"

namespace {

lv_obj_t *s_card;
lv_obj_t *s_label;
lv_timer_t *s_timer;
lv_obj_t *s_mic_dot = nullptr;
lv_timer_t *s_mic_blink = nullptr;
bool s_mic_steady = false;
bool s_mic_lit = true;

// 状态栏右侧:电池描边 200..224 + 右缘触点 224..227,240 宽屏只剩 13 px,
// 所以点放 230..236(右留 4 px),垂直居中在 26 px 顶栏里。
constexpr int kMicDotSize = 6;
constexpr int kMicDotX = 230;
constexpr int kMicDotY = 9;
constexpr uint32_t kMicDotColor = 0xFF3B30;  // 收音中=红,和录音/通话指示的通用语义一致
constexpr uint32_t kMicBlinkMs = 450;

void mic_dot_delete() {
    if (s_mic_blink) { lv_timer_delete(s_mic_blink); s_mic_blink = nullptr; }
    if (s_mic_dot) { lv_obj_delete(s_mic_dot); s_mic_dot = nullptr; }
    s_mic_lit = true;
}

void mic_dot_blink(lv_timer_t *) {
    if (!s_mic_dot) return;
    s_mic_lit = !s_mic_lit;
    lv_obj_set_style_opa(s_mic_dot, (s_mic_steady || s_mic_lit) ? LV_OPA_COVER : LV_OPA_20, 0);
}

void delete_card() {
    if (s_timer) { lv_timer_delete(s_timer); s_timer = nullptr; }
    if (s_card) { lv_obj_delete(s_card); s_card = nullptr; s_label = nullptr; }
}

}  // namespace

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
        mic_dot_delete();
        bsp_lvgl_unlock();
        return true;
    }
    if (!s_mic_dot) {
        // 只留一个 6 px 圆点,不再占中上方的横幅:手机上的收音指示就是这个位置和体积。
        s_mic_dot = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(s_mic_dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_mic_dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_mic_dot, kMicDotSize, kMicDotSize);
        lv_obj_set_pos(s_mic_dot, kMicDotX, kMicDotY);
        lv_obj_set_style_radius(s_mic_dot, kMicDotSize / 2, 0);
        lv_obj_set_style_bg_color(s_mic_dot, lv_color_hex(kMicDotColor), 0);
        lv_obj_set_style_bg_opa(s_mic_dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_mic_dot, 0, 0);
        lv_obj_set_style_pad_all(s_mic_dot, 0, 0);
        s_mic_lit = true;
        s_mic_blink = lv_timer_create(mic_dot_blink, kMicBlinkMs, nullptr);
    }
    // 按住说话时保持常亮(确认"现在在录"),只是环境收音才闪烁。
    s_mic_steady = hw_ptt;
    if (s_mic_steady) lv_obj_set_style_opa(s_mic_dot, LV_OPA_COVER, 0);
    bsp_lvgl_unlock();
    return true;
}

extern "C" void passport_internet_notice(bool captive) {
    system_overlay_show(captive ? "该网络可能需网页登录" : "已连 Wi-Fi，外网未确认", 5000);
}
