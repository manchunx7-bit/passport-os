#include "launcher/system_overlay.h"

#include "app_fonts.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "lvgl.h"
#include "ui_pixel.h"

namespace {

lv_obj_t *s_card;
lv_obj_t *s_label;
lv_timer_t *s_timer;
lv_obj_t *s_mic_dot = nullptr;
// 三层光晕,由外到内。单层纯色圆的边缘是硬的,叠三层才有"光在扩散"的渐隐感;
// 最外层要够大,不然外围根本看不出来(上一版 16px 单层就是这个毛病)。
constexpr int kMicDotSize = 10;
constexpr int kMicDotX = 220;   // 中心 225 = 电池正极头(224..226)的中心
constexpr int kMicDotY = 8;     // 26px 状态栏里居中
struct HaloRing {
    int size;
    lv_opa_t dim;     // 呼吸最暗
    lv_opa_t bright;  // 呼吸最亮 / 按住说话时常亮
};
constexpr HaloRing kHaloRings[] = {
    {26, 40, 85},     // 外:16% ~ 33%  —— 尺寸取 26 而不是 28:28px 会让 y 算成 -1,
                      //                   越过屏幕顶边后整层都画不出来(实测只剩 20px 那圈)
    {20, 70, 120},    // 中:27% ~ 47%
    {14, 105, 165},   // 内:41% ~ 65%
};
constexpr int kHaloCount = static_cast<int>(sizeof(kHaloRings) / sizeof(kHaloRings[0]));
lv_obj_t *s_mic_halo[kHaloCount] = {};
lv_timer_t *s_mic_pulse = nullptr;
bool s_mic_steady = false;
uint8_t s_mic_phase = 0;

// 红点占了 220..229,电池(200..226)必须让位,否则会叠在一起。
constexpr int kBatteryShift = -18;  // 触点到 208,和红点之间留 12px
constexpr uint32_t kMicDotColor = 0xFF3B30;  // 收音中=红,录音/通话指示的通用语义
constexpr uint32_t kMicPulseMs = 100;
constexpr uint8_t kMicPulseSteps = 12;       // 12 * 100ms ≈ 1.2s 一次呼吸

// 电池左移腾出右端。百分比跟着一起平移就行 —— 实测首页标题只到 x=119,
// 让位 18px 后百分比落在 149..176,还有 30px 余量,不需要藏起来。
void mic_battery_make_room(bool on) {
    ui_pixel_battery_shift(on ? kBatteryShift : 0, false);
}

void mic_dot_delete() {
    if (s_mic_pulse) { lv_timer_delete(s_mic_pulse); s_mic_pulse = nullptr; }
    for (int i = 0; i < kHaloCount; ++i) {
        if (s_mic_halo[i]) { lv_obj_delete(s_mic_halo[i]); s_mic_halo[i] = nullptr; }
    }
    if (s_mic_dot) { lv_obj_delete(s_mic_dot); s_mic_dot = nullptr; }
    mic_battery_make_room(false);
    s_mic_phase = 0;
}

// 三层一起呼吸,外圈幅度最大 —— 半透明闪烁在深色状态栏上等于看不见,
// 所以圆点本身始终不透明,只让光晕明暗变化。
void mic_halo_apply() {
    const uint8_t half = kMicPulseSteps / 2;
    const uint8_t tri = s_mic_phase < half ? s_mic_phase : kMicPulseSteps - s_mic_phase;
    for (int i = 0; i < kHaloCount; ++i) {
        if (!s_mic_halo[i]) continue;
        const HaloRing &ring = kHaloRings[i];
        const lv_opa_t opa = s_mic_steady
            ? ring.bright
            : static_cast<lv_opa_t>(ring.dim +
                (ring.bright - ring.dim) * tri / half);
        lv_obj_set_style_opa(s_mic_halo[i], opa, 0);
    }
}

void mic_dot_pulse(lv_timer_t *) {
    if (!s_mic_halo[0]) return;
    s_mic_phase = static_cast<uint8_t>((s_mic_phase + 1) % kMicPulseSteps);
    mic_halo_apply();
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
        // 由外到内创建,后建的盖在上面;全是 lv_layer_top 上的圆,不拦点击。
        for (int i = 0; i < kHaloCount; ++i) {
            const int size = kHaloRings[i].size;
            const int pad = (size - kMicDotSize) / 2;
            lv_obj_t *h = lv_obj_create(lv_layer_top());
            lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(h, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(h, size, size);
            lv_obj_set_pos(h, kMicDotX - pad, kMicDotY - pad);
            lv_obj_set_style_radius(h, size / 2, 0);
            lv_obj_set_style_bg_color(h, lv_color_hex(kMicDotColor), 0);
            // 背景必须不透明,透明度统一交给对象级 opa —— 两处都设的话 LVGL 会相乘,
            // 40x40/255 只剩 2%,最外层直接变成背景色(这就是"外围看不出来"的原因)。
            lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
            lv_obj_set_style_opa(h, kHaloRings[i].dim, 0);
            lv_obj_set_style_border_width(h, 0, 0);
            lv_obj_set_style_pad_all(h, 0, 0);
            s_mic_halo[i] = h;
            // 光晕尺寸必须能落在屏幕内:y 为负时整层会被跳过(28px 那次就是这么丢的)。
            ESP_LOGI("overlay", "mic halo %d: size=%d pos=(%d,%d) opa=%d",
                     i, size, kMicDotX - pad, kMicDotY - pad, (int)kHaloRings[i].dim);
        }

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
    mic_halo_apply();
    // 应用刚切换过来时状态栏是新建的,每次点亮都重新让位(幂等)。
    mic_battery_make_room(true);
    bsp_lvgl_unlock();
    return true;
}

extern "C" void passport_internet_notice(bool captive) {
    system_overlay_show(captive ? "该网络可能需网页登录" : "已连 Wi-Fi，外网未确认", 5000);
}
