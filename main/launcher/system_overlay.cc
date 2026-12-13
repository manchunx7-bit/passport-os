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
lv_obj_t *s_mic_halo = nullptr;
lv_timer_t *s_mic_pulse = nullptr;
bool s_mic_steady = false;
uint8_t s_mic_phase = 0;

// 面板是 240x320 直角屏,但外壳是圆角,右上角会被遮住一块:电池描边 200..223、
// 右缘触点到 226,再往右到 240 那段正好落在圆角里。所以点不能贴边,也不能太小。
// 10px 实心点放在 (227,12),纵向偏下避开圆弧;外面再套一圈 16px 光晕做呼吸。
constexpr int kMicDotSize = 10;
constexpr int kMicDotX = 227;
constexpr int kMicDotY = 12;
constexpr int kMicHaloSize = 16;
constexpr uint32_t kMicDotColor = 0xFF3B30;  // 收音中=红,录音/通话指示的通用语义
constexpr uint32_t kMicPulseMs = 100;
constexpr uint8_t kMicPulseSteps = 12;       // 12 * 100ms ≈ 1.2s 一次呼吸

void mic_dot_delete() {
    if (s_mic_pulse) { lv_timer_delete(s_mic_pulse); s_mic_pulse = nullptr; }
    if (s_mic_halo) { lv_obj_delete(s_mic_halo); s_mic_halo = nullptr; }
    if (s_mic_dot) { lv_obj_delete(s_mic_dot); s_mic_dot = nullptr; }
    s_mic_phase = 0;
}

// 只让光晕呼吸,圆点本身常亮 —— 半透明闪烁在深色状态栏上等于看不见。
void mic_dot_pulse(lv_timer_t *) {
    if (!s_mic_halo) return;
    s_mic_phase = static_cast<uint8_t>((s_mic_phase + 1) % kMicPulseSteps);
    const uint8_t half = kMicPulseSteps / 2;
    const uint8_t tri = s_mic_phase < half ? s_mic_phase : kMicPulseSteps - s_mic_phase;
    const lv_opa_t opa = s_mic_steady ? LV_OPA_70
                                      : static_cast<lv_opa_t>(LV_OPA_30 + tri * 17);
    lv_obj_set_style_opa(s_mic_halo, opa, 0);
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
        // 光晕先建,保证它在圆点下面;两个都是 lv_layer_top 上的圆,不拦点击。
        s_mic_halo = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(s_mic_halo, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_mic_halo, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_mic_halo, kMicHaloSize, kMicHaloSize);
        lv_obj_set_pos(s_mic_halo, kMicDotX - (kMicHaloSize - kMicDotSize) / 2,
                       kMicDotY - (kMicHaloSize - kMicDotSize) / 2);
        lv_obj_set_style_radius(s_mic_halo, kMicHaloSize / 2, 0);
        lv_obj_set_style_bg_color(s_mic_halo, lv_color_hex(kMicDotColor), 0);
        lv_obj_set_style_bg_opa(s_mic_halo, LV_OPA_40, 0);
        lv_obj_set_style_border_width(s_mic_halo, 0, 0);
        lv_obj_set_style_pad_all(s_mic_halo, 0, 0);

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

        s_mic_phase = 0;
        s_mic_pulse = lv_timer_create(mic_dot_pulse, kMicPulseMs, nullptr);
    }
    // 按住说话时光晕常亮(确认"现在在录"),只是环境收音才呼吸。
    s_mic_steady = hw_ptt;
    lv_obj_set_style_opa(s_mic_halo, s_mic_steady ? LV_OPA_70 : LV_OPA_40, 0);
    bsp_lvgl_unlock();
    return true;
}

extern "C" void passport_internet_notice(bool captive) {
    system_overlay_show(captive ? "该网络可能需网页登录" : "已连 Wi-Fi，外网未确认", 5000);
}
