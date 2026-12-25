// Xiaozhi: shared terminal conversation view and bounded UTF-8 replies.
#include "apps/xiaozhi/xiaozhi_ui.h"
#include "apps/xiaozhi/xiaozhi_face.h"
#include "apps/xiaozhi/xiaozhi_audio.h"
#include "bsp_display.h"
#include "bsp_battery.h"
#include "launcher/app_registry.h"
#include "ui_pixel.h"
#include "ui_palette.h"
#include "ui_soft.h"
#include "apps/xiaozhi/orb_art.h"
#include "display_text.h"
#include "utf8_tail.h"
#include "app_fonts.h"
#include "wifi_manager.h"
#include "lvgl.h"
#include <esp_log.h>
#include <algorithm>
#include <cstdio>
#include "app_locale.h"

namespace xiaozhi {

namespace {

// 状态点颜色:与整机状态色语义一致(墨/纸/草/黄/红/天蓝)
#define kTextMain (UI_TEXT)
#define kTextMuted (UI_SUB)
#define kUserBlue (UI_SKY_DARK)
#define kGreenAccent (UI_GRASS_DARK)
#define kAmberAccent (UI_WARNING)
#define kRedAccent (UI_RED)

lv_obj_t *s_screen = nullptr;
lv_obj_t *s_header = nullptr;
lv_obj_t *s_title_label = nullptr;
lv_obj_t *s_top_bar = nullptr;
lv_obj_t *s_status_badge = nullptr;
lv_obj_t *s_status_label = nullptr;
lv_obj_t *s_msg_container = nullptr;
lv_obj_t *s_user_text_label = nullptr;
lv_obj_t *s_ai_text_label = nullptr;
lv_obj_t *s_hint_label = nullptr;
lv_obj_t *s_companion = nullptr;
State s_face_state = State::Idle;
uint32_t s_badge_color = 0;
face::Animator s_face_animator;
face::Pose s_face_pose{};
face::Waveform s_waveform;
lv_timer_t *s_face_timer = nullptr;
lv_timer_t *s_volume_timer = nullptr;
lv_timer_t *s_status_timer = nullptr;
ui_pixel_battery_t s_battery{};
lv_obj_t *s_wifi_bars[3]{};
const char *s_default_hint = PASSPORT_TR("确定说话 · 上下音量", "確定說話 · 上下音量");

// 文本内容也只在持锁时读写，避免与 lv_label 生命周期脱节。
std::string s_user_text;
std::string s_ai_reply_buffer;
bool s_text_expanded = false;

// Soft themes (日光 / 静夜) only: ball, halo, status dot, text card, waveform.
lv_obj_t *s_halo = nullptr;
lv_obj_t *s_halo_outer = nullptr;
lv_obj_t *s_dot = nullptr;
lv_obj_t *s_card = nullptr;
lv_obj_t *s_wave = nullptr;

constexpr size_t kMaxTextBytes = 1200;  // up to 400 three-byte Han characters
constexpr int kTextLineSpace = 4;

int text_height_for_lines(int lines) {
    return lines * buddy_font_16.line_height + (lines - 1) * kTextLineSpace;
}

void refresh_status_bar() {
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    auto &wifi = WifiManager::GetInstance();
    const bool connected = wifi.IsConnected();
    const int rssi = connected ? wifi.GetRssi() : -127;
    const int bars = !connected ? 0 : rssi >= -60 ? 3 : rssi >= -75 ? 2 : 1;
    ui_pixel_wifi_bars_set(s_wifi_bars, bars, connected ? UI_TEXT : UI_TEXT_DIM);
}

face::Activity face_activity(State state) {
    switch (state) {
    case State::Disconnected: return face::Activity::Offline;
    case State::Connecting:   return face::Activity::Connecting;
    case State::Listening:    return face::Activity::Listening;
    case State::Thinking:     return face::Activity::Thinking;
    case State::Speaking:     return face::Activity::Speaking;
    case State::Error:        return face::Activity::Error;
    default:                  return face::Activity::Idle;
    }
}

face::Palette face_palette() {
    const ui_theme_t theme = ui_theme_get();
    const bool classic = theme == UI_THEME_CLASSIC;
    face::Palette p{};
    p.shell = UI_SURFACE;
    p.edge = UI_BORDER;
    // The light theme gets a dark visor so the eyes still glow.
    p.screen = ui_theme_is_light() ? UI_TEXT : UI_BG;
    p.eye = s_face_state == State::Error ? UI_DANGER : UI_ACCENT;
    p.glint = classic ? UI_TEXT : 0xFFFFFF;
    p.blush = classic ? UI_ACCENT : theme == UI_THEME_NEON ? UI_SECONDARY : UI_DANGER;
    p.tear = classic ? UI_TEXT : (theme == UI_THEME_PLAYFUL || ui_theme_is_studio()) ? UI_SECONDARY : 0x8FC7EF;
    p.warn = UI_WARNING;
    if (ui_theme_is_studio()) {
        p.wave_mid = UI_SECONDARY;
        p.wave_alt = UI_SUCCESS;
    }
    return p;
}

void draw_companion(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(event)), &area);
    face::draw_big(lv_event_get_layer(event), area, s_face_pose, face_palette());
}

void draw_badge(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(event)), &area);
    face::draw_mini(lv_event_get_layer(event), area, s_face_pose, face_palette(), s_badge_color);
}

void invalidate_wave(lv_obj_t *companion) {
    lv_area_t area;
    lv_obj_get_coords(companion, &area);
    const lv_area_t strip = face::wave_strip(area);
    lv_obj_invalidate_area(companion, &strip);
}

void draw_orb(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(event)), &area);
    lv_draw_image_dsc_t ball;
    lv_draw_image_dsc_init(&ball);
    ball.src = &xiaozhi_orb_big;
    lv_draw_image(lv_event_get_layer(event), &ball, &area);
    face::draw_orb(lv_event_get_layer(event), area, s_face_pose);
}

// Small ball beside the status while the conversation fills the page.
void draw_orb_mini(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(event)), &area);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_image_dsc_t ball;
    lv_draw_image_dsc_init(&ball);
    ball.src = &xiaozhi_orb_mini;
    lv_draw_image(layer, &ball, &area);
    lv_draw_rect_dsc_t eye;
    lv_draw_rect_dsc_init(&eye);
    eye.bg_color = lv_color_white();
    eye.radius = 2;
    const int h = std::max(1, 8 * s_face_pose.open / 100);
    for (int x : {9, 17}) {
        const lv_area_t a{area.x1 + x + s_face_pose.gaze_x / 3, area.y1 + 15 - h / 2,
                          area.x1 + x + 3 + s_face_pose.gaze_x / 3, area.y1 + 15 - h / 2 + h - 1};
        lv_draw_rect(layer, &eye, &a);
    }
}

// The measured loudness history, centred on the middle of its box.
void draw_wave(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(event)), &area);
    const int height = lv_area_get_height(&area), step = lv_area_get_width(&area) / face::kWaveBars;
    const int width = step > 10 ? 6 : 4;
    lv_draw_rect_dsc_t bar;
    lv_draw_rect_dsc_init(&bar);
    bar.radius = width / 2;
    for (int i = 0; i < face::kWaveBars; ++i) {
        const int h = width + (height - width) * std::min<int>(s_face_pose.bars[i], 100) / 100;
        const int x = area.x1 + (step - width) / 2 + i * step, y = area.y1 + (height - h) / 2;
        const lv_area_t a{x, y, x + width - 1, y + h - 1};
        bar.bg_color = lv_color_hex(i % 3 == 1 ? UI_ACCENT : ui_soft_accent_color());
        bar.bg_opa = s_face_pose.bars[i] ? LV_OPA_COVER : LV_OPA_50;
        lv_draw_rect(lv_event_get_layer(event), &bar, &a);
    }
}

// Soft themes repaint only what the new pose changes. Consumes the pose.
bool soft_repaint(const face::Pose &pose) {
    if (!s_wave) return false;
    if (!lv_obj_has_flag(s_wave, LV_OBJ_FLAG_HIDDEN) &&
        !std::equal(pose.bars, pose.bars + face::kWaveBars, s_face_pose.bars)) lv_obj_invalidate(s_wave);
    if (!lv_obj_has_flag(s_companion, LV_OBJ_FLAG_HIDDEN)) {
        lv_area_t area;
        lv_obj_get_coords(s_companion, &area);
        const lv_area_t changed = face::orb_change(area, s_face_pose, pose);
        if (changed.x2 >= changed.x1) lv_obj_invalidate_area(s_companion, &changed);
    } else if (pose.open != s_face_pose.open || pose.gaze_x / 3 != s_face_pose.gaze_x / 3) {
        lv_obj_invalidate(s_status_badge);
    }
    s_face_pose = pose;
    return true;
}

// Runs inside lv_timer_handler (LVGL lock held). Redraw only when the pose
// changed, and not at all while the panel sleeps.
void face_tick(lv_timer_t *timer) {
    // Like the radio and music timers: idle at 1 Hz while the panel is off.
    const bool visible = app_registry_screen_is_on();
    lv_timer_set_period(timer, visible ? face::kFramePeriodMs : 1000);
    if (!s_screen || !visible) return;
    face::Pose pose = s_face_animator.step(face_activity(s_face_state));
    const bool audio_active = s_face_state == State::Listening || s_face_state == State::Speaking;
    if (audio_active) s_waveform.step(AudioService::VisualLevel());
    else s_waveform.clear();
    for (int i = 0; i < face::kWaveBars; ++i) pose.bars[i] = s_waveform.bars[i];
    if (pose == s_face_pose) return;
    // While listening/speaking the bars move every 50 ms but the expression far
    // less often: repaint only their strip then, not the whole face and badge.
    const bool bars_only = pose.same_face(s_face_pose);
    if (soft_repaint(pose)) return;
    s_face_pose = pose;
    if (s_companion && !lv_obj_has_flag(s_companion, LV_OBJ_FLAG_HIDDEN)) {
        if (bars_only) invalidate_wave(s_companion);
        else lv_obj_invalidate(s_companion);
    }
    if (s_status_badge && !bars_only) lv_obj_invalidate(s_status_badge);
}

void set_badge_color(uint32_t color) {
    s_badge_color = color;
    if (s_dot) ui_pixel_bg_color(s_dot, color);
    if (s_status_badge) lv_obj_invalidate(s_status_badge);
}

bool companion_needed();

int soft_text_height(const std::string &text, int width) {
    if (text.empty()) return 0;
    lv_point_t size;
    lv_text_get_size(&size, text.c_str(), &buddy_font_16, 0, kTextLineSpace, width, LV_TEXT_FLAG_NONE);
    return size.y;
}

// Soft page geometry. Face view: ball, centred status, two lines in a card.
// Reading view: small ball and status on one row, bubbles below.
constexpr int kSoftCardText = 192, kSoftBubbleText = 178, kSoftBubblePad = 9;
constexpr int kSoftBodyY = 66;

void soft_place_status() {
    if (!s_wave) return;
    const bool face_view = !lv_obj_has_flag(s_companion, LV_OBJ_FLAG_HIDDEN);
    const bool audio = s_face_state == State::Listening || s_face_state == State::Speaking;
    const bool has_text = !s_user_text.empty() || !s_ai_reply_buffer.empty();
    const bool beside = audio && has_text;                // waveform next to the status
    const bool in_card = audio && !has_text && face_view;  // waveform instead of the text
    constexpr int kBeside = 78;
    lv_point_t text;
    lv_text_get_size(&text, lv_label_get_text(s_status_label), &buddy_font_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int room = (face_view ? 196 : 174) - (beside ? kBeside + 12 : 0);
    const int width = std::min<int>(text.x + 1, room);
    const int row = face_view ? 184 : 35;
    const int total = 15 + width + (beside ? 12 + kBeside : 0);
    const int x = face_view ? (240 - total) / 2 : 38;
    lv_obj_set_flag(s_dot, LV_OBJ_FLAG_HIDDEN, !face_view);
    lv_obj_set_pos(s_dot, x, row + 6);
    lv_obj_set_pos(s_status_label, x + 15, row);
    lv_obj_set_width(s_status_label, width);
    lv_obj_set_flag(s_wave, LV_OBJ_FLAG_HIDDEN, !beside && !in_card);
    if (in_card) {
        lv_obj_set_pos(s_wave, 22, 221);
        lv_obj_set_size(s_wave, 15 * face::kWaveBars, 36);
    } else {
        lv_obj_set_pos(s_wave, face_view ? x + 15 + width + 12 : 228 - kBeside, row);
        lv_obj_set_size(s_wave, 6 * face::kWaveBars, 20);
    }
    lv_obj_set_flag(s_msg_container, LV_OBJ_FLAG_HIDDEN, in_card);
    // Nothing to say, e.g. an error after the text was cleared: no empty card.
    const bool blank = !has_text && lv_obj_has_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_flag(s_card, LV_OBJ_FLAG_HIDDEN, !face_view || (blank && !in_card));
}

void soft_bubble(lv_obj_t *label, bool on, uint32_t color, lv_opa_t opa, uint32_t text) {
    lv_obj_set_style_pad_hor(label, on ? kSoftBubblePad : 0, 0);
    lv_obj_set_style_pad_ver(label, on ? 6 : 0, 0);
    lv_obj_set_style_radius(label, 14, 0);
    lv_obj_set_style_bg_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(label, on ? opa : LV_OPA_TRANSP, 0);
    ui_pixel_text_color(label, text);
}

void soft_conversation_layout() {
    const bool empty = s_user_text.empty() && s_ai_reply_buffer.empty();
    const int user_h = soft_text_height(s_user_text, kSoftCardText), ai_h = soft_text_height(s_ai_reply_buffer, kSoftCardText);
    s_text_expanded = !empty && user_h + ai_h + (user_h && ai_h ? kTextLineSpace : 0) > text_height_for_lines(2);
    const bool face_view = companion_needed();
    const bool listening = s_face_state == State::Listening;
    for (lv_obj_t *obj : {s_companion, s_halo, s_card}) lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !face_view);
    lv_obj_set_flag(s_halo_outer, LV_OBJ_FLAG_HIDDEN, !face_view || !listening);
    lv_obj_set_flag(s_status_badge, LV_OBJ_FLAG_HIDDEN, face_view);

    const bool night = !ui_theme_is_light();
    soft_bubble(s_user_text_label, !face_view, ui_soft_bubble_color(), LV_OPA_COVER,
                face_view ? ui_soft_accent_text_color() : 0xFFFFFF);
    soft_bubble(s_ai_text_label, !face_view, night ? 0xA9BCFF : 0xFFFFFF, night ? 34 : 190, UI_TEXT);
    lv_obj_set_style_text_align(s_ai_text_label, face_view && !user_h ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    if (face_view) {
        lv_obj_set_pos(s_msg_container, 24, 219);
        lv_obj_set_size(s_msg_container, kSoftCardText, text_height_for_lines(2));
        lv_obj_set_width(s_user_text_label, kSoftCardText);
        lv_obj_set_width(s_ai_text_label, kSoftCardText);
        lv_obj_set_pos(s_user_text_label, 0, 0);
        lv_obj_set_pos(s_ai_text_label, 0, user_h ? user_h + kTextLineSpace : 0);
    } else {
        lv_obj_set_pos(s_msg_container, 12, kSoftBodyY);
        // Bottom-following text is then cut between two lines, never through one.
        int height = 0;
        for (int lines = 1; 6 + text_height_for_lines(lines) <= 206; ++lines) height = 6 + text_height_for_lines(lines);
        lv_obj_set_size(s_msg_container, 216, height);
        int y = 0;
        if (!s_user_text.empty()) {
            lv_point_t size;
            lv_text_get_size(&size, s_user_text.c_str(), &buddy_font_16, 0, kTextLineSpace, kSoftBubbleText, LV_TEXT_FLAG_NONE);
            const int width = std::min<int>(size.x + 1, kSoftBubbleText) + 2 * kSoftBubblePad;
            lv_obj_set_width(s_user_text_label, width);
            lv_obj_set_pos(s_user_text_label, 216 - width, 0);
            y = size.y + 12 + 6;
        }
        lv_obj_set_width(s_ai_text_label, kSoftBubbleText + 2 * kSoftBubblePad);
        lv_obj_set_pos(s_ai_text_label, 0, y);
    }
    soft_place_status();
}

void set_status(const char *text) {
    lv_label_set_text(s_status_label, text);
    soft_place_status();
}

void show_companion(bool visible) {
    if (!s_companion) return;
    if (s_wave) {
        soft_conversation_layout();
        return;
    }
    if (visible) {
        lv_obj_remove_flag(s_companion, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(s_msg_container, 12, 212);
        lv_obj_set_height(s_msg_container, text_height_for_lines(2));
    } else {
        lv_obj_add_flag(s_companion, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(s_msg_container, 12, 76);
        lv_obj_set_height(s_msg_container, text_height_for_lines(8));
    }
}

bool companion_needed() {
    return !s_text_expanded && (s_face_state == State::Listening ||
           s_face_state == State::Thinking || s_face_state == State::Speaking ||
           (s_user_text.empty() && s_ai_reply_buffer.empty()));
}

void conversation_layout() {
    if (s_wave) {
        soft_conversation_layout();
        return;
    }
    if (s_user_text.empty() && s_ai_reply_buffer.empty()) {
        lv_obj_set_flex_align(s_msg_container, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                             LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_text_align(s_ai_text_label, LV_TEXT_ALIGN_CENTER, 0);
        s_text_expanded = false;
        show_companion(true);
        return;
    }
    lv_obj_set_flex_align(s_msg_container, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                         LV_FLEX_ALIGN_START);
    lv_obj_set_style_text_align(s_ai_text_label, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_update_layout(s_msg_container);
    // Measure the wrapped labels, including the gap between user and AI.
    // More than two lines gets the full reading area even while speaking.
    const bool have_ai = !lv_obj_has_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    int content_height = have_ai ? lv_obj_get_height(s_ai_text_label) : 0;
    if (!lv_obj_has_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN)) {
        content_height += lv_obj_get_height(s_user_text_label) + (have_ai ? kTextLineSpace : 0);
    }
    s_text_expanded = content_height > text_height_for_lines(2);
    show_companion(companion_needed());
}

// 滚动到消息区底部，保证最新一轮对话可见
void scroll_to_bottom_locked() {
    if (s_msg_container) {
        lv_obj_update_layout(s_msg_container);
        lv_obj_scroll_to_y(s_msg_container, LV_COORD_MAX, LV_ANIM_OFF);
    }
}

// 所有"改文案"的操作都走这里：先加锁、再加一次指针校验。
// 返回 false 表示控件已销毁（应用正在退出），调用方静默丢弃即可。
bool begin_update(uint32_t timeout_ms) {
    if (!bsp_lvgl_lock(timeout_ms)) return false;
    if (s_screen == nullptr) {                      // 加锁期间被 ui_hide 销毁
        bsp_lvgl_unlock();
        return false;
    }
    return true;
}

void start_timers() {
    s_status_timer = lv_timer_create([](lv_timer_t *) {
        if (s_screen && app_registry_screen_is_on()) refresh_status_bar();
    }, 5000, nullptr);
    s_face_animator = face::Animator{};
    s_waveform.clear();
    s_face_pose = s_face_animator.step(face_activity(s_face_state));
    s_face_timer = lv_timer_create(face_tick, face::kFramePeriodMs, nullptr);
}

lv_obj_t *soft_box(int x, int y, int w, int h, int radius, uint32_t color, lv_opa_t opa) {
    lv_obj_t *box = lv_obj_create(s_screen);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_radius(box, radius, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(box, opa, 0);
    return box;
}

void build_soft() {
    s_screen = ui_soft_page("小智 AI", s_wifi_bars, &s_battery);
    refresh_status_bar();

    constexpr int cx = 120, cy = 105;
    const uint32_t glow = ui_soft_accent_color();
    s_halo_outer = soft_box(cx - 78, cy - 76, 156, 156, 78, glow, 22);
    s_halo = soft_box(cx - 67, cy - 67, 134, 134, 67, glow, 28);
    s_companion = soft_box(cx - face::kOrbSize / 2, cy - face::kOrbSize / 2, face::kOrbSize, face::kOrbSize, 0, 0, LV_OPA_TRANSP);
    lv_obj_add_event_cb(s_companion, draw_orb, LV_EVENT_DRAW_MAIN, nullptr);
    s_status_badge = soft_box(16, 30, 30, 30, 0, 0, LV_OPA_TRANSP);
    lv_obj_add_event_cb(s_status_badge, draw_orb_mini, LV_EVENT_DRAW_MAIN, nullptr);

    s_badge_color = kAmberAccent;
    s_dot = soft_box(0, 0, 8, 8, 4, s_badge_color, LV_OPA_COVER);
    s_status_label = ui_pixel_label(s_screen, PASSPORT_TR("准备中...", "準備中..."), &buddy_font_16, kTextMain);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(s_status_label, 20);

    s_card = ui_soft_card(s_screen, 12, 212, 216, 54, 18);
    s_msg_container = soft_box(24, 219, kSoftCardText, text_height_for_lines(2), 0, 0, LV_OPA_TRANSP);
    lv_obj_add_flag(s_msg_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_msg_container, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_msg_container, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_text_line_space(s_msg_container, kTextLineSpace, 0);
    s_user_text_label = ui_pixel_label(s_msg_container, "", &buddy_font_16, kTextMain);
    lv_label_set_long_mode(s_user_text_label, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
    s_ai_text_label = ui_pixel_label(s_msg_container, PASSPORT_TR("确定开始说话\n再按确定结束", "確定開始說話\n再按確定結束"),
                                     &buddy_font_16, kTextMain);
    lv_label_set_long_mode(s_ai_text_label, LV_LABEL_LONG_WRAP);

    s_wave = soft_box(0, 0, 6 * face::kWaveBars, 20, 0, 0, LV_OPA_TRANSP);
    lv_obj_add_event_cb(s_wave, draw_wave, LV_EVENT_DRAW_MAIN, nullptr);

    s_default_hint = PASSPORT_TR("确定说话 · 上下音量", "確定說話 · 上下音量");
    s_hint_label = ui_soft_footer(s_screen, s_default_hint, PASSPORT_TR("长按确定返回", "長按確定返回"));
    start_timers();
    soft_conversation_layout();
}

} // namespace

void ui_init() {
    if (!bsp_lvgl_lock(1000)) return;

    if (s_volume_timer) {
        lv_timer_delete(s_volume_timer);
        s_volume_timer = nullptr;
    }
    if (s_status_timer) {
        lv_timer_delete(s_status_timer);
        s_status_timer = nullptr;
    }
    if (s_face_timer) {
        lv_timer_delete(s_face_timer);
        s_face_timer = nullptr;
    }

    if (s_screen) {
        lv_obj_delete(s_screen);
        s_screen = nullptr;
    }
    s_header = nullptr;
    s_title_label = nullptr;
    s_top_bar = nullptr;
    s_status_badge = nullptr;
    s_status_label = nullptr;
    s_msg_container = nullptr;
    s_user_text_label = nullptr;
    s_ai_text_label = nullptr;
    s_hint_label = nullptr;
    s_companion = nullptr;
    s_halo = s_halo_outer = s_dot = s_card = s_wave = nullptr;
    s_face_state = State::Idle;
    s_user_text.clear();
    s_ai_reply_buffer.clear();
    s_text_expanded = false;

    if (ui_theme_is_soft()) {
        build_soft();
        bsp_lvgl_unlock();
        return;
    }

    s_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    ui_pixel_background(s_screen);

    s_header = ui_pixel_top_bar(s_screen);
    ui_pixel_wifi_bars_create(s_header, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    s_title_label = ui_pixel_label(s_header, "小智 AI", &buddy_font_16, UI_TEXT);
    lv_obj_align(s_title_label, LV_ALIGN_LEFT_MID, 42, 0);
    s_battery = ui_pixel_battery_create(s_header, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);
    refresh_status_bar();

    s_top_bar = lv_obj_create(s_screen);
    lv_obj_set_size(s_top_bar, 216, 28);
    lv_obj_set_pos(s_top_bar, 12, 42);
    lv_obj_set_style_bg_color(s_top_bar, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_top_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_top_bar, 0, 0);
    lv_obj_set_style_border_width(s_top_bar, 1, 0);
    lv_obj_set_style_border_side(s_top_bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(s_top_bar, lv_color_hex(UI_BORDER), 0);
    lv_obj_set_style_pad_hor(s_top_bar, 0, 0);
    lv_obj_set_style_pad_ver(s_top_bar, 0, 0);
    lv_obj_clear_flag(s_top_bar, LV_OBJ_FLAG_SCROLLABLE);

    // Mini face keeps the expression visible once the conversation hides the big one.
    s_status_badge = lv_obj_create(s_top_bar);
    lv_obj_remove_style_all(s_status_badge);
    lv_obj_set_size(s_status_badge, face::kMiniW, face::kMiniH);
    lv_obj_align(s_status_badge, LV_ALIGN_LEFT_MID, 0, -1);
    lv_obj_remove_flag(s_status_badge, LV_OBJ_FLAG_SCROLLABLE);
    s_badge_color = kAmberAccent;
    lv_obj_add_event_cb(s_status_badge, draw_badge, LV_EVENT_DRAW_MAIN, nullptr);

    s_status_label = lv_label_create(s_top_bar);
    lv_obj_set_style_text_font(s_status_label, &buddy_font_16, 0);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(kTextMain), 0);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s_status_label, 216 - face::kMiniW - 8, 20);
    lv_label_set_text(s_status_label, PASSPORT_TR("准备中...", "準備中..."));
    lv_obj_align(s_status_label, LV_ALIGN_LEFT_MID, face::kMiniW + 8, 0);

    // Keep the conversation open and reserve the shared two-line key footer.
    s_msg_container = lv_obj_create(s_screen);
    lv_obj_set_size(s_msg_container, 216, 186);
    lv_obj_set_pos(s_msg_container, 12, 78);
    lv_obj_set_style_bg_color(s_msg_container, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_msg_container, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_msg_container, 0, 0);
    lv_obj_set_style_border_width(s_msg_container, 0, 0);
    lv_obj_set_style_border_color(s_msg_container, lv_color_hex(UI_BORDER), 0);
    lv_obj_set_style_pad_all(s_msg_container, 0, 0);
    // Match the gap between labels to the gap between wrapped lines, so
    // bottom-follow always leaves complete rows at the top and bottom.
    lv_obj_set_style_pad_row(s_msg_container, kTextLineSpace, 0);
    lv_obj_set_style_text_line_space(s_msg_container, kTextLineSpace, 0);
    lv_obj_set_flex_flow(s_msg_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_msg_container, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(s_msg_container, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_msg_container, LV_SCROLLBAR_MODE_AUTO);

    s_user_text_label = lv_label_create(s_msg_container);
    lv_obj_set_width(s_user_text_label, 216);
    lv_obj_set_height(s_user_text_label, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(s_user_text_label, &buddy_font_16, 0);
    lv_obj_set_style_text_color(s_user_text_label, lv_color_hex(kUserBlue), 0);
    lv_label_set_long_mode(s_user_text_label, LV_LABEL_LONG_WRAP);
    s_user_text.clear();
    lv_label_set_text(s_user_text_label, s_user_text.c_str());
    lv_obj_add_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);

    s_ai_text_label = lv_label_create(s_msg_container);
    lv_obj_set_width(s_ai_text_label, 216);
    lv_obj_set_height(s_ai_text_label, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(s_ai_text_label, &buddy_font_16, 0);
    lv_obj_set_style_text_color(s_ai_text_label, lv_color_hex(kTextMain), 0);
    lv_label_set_long_mode(s_ai_text_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_ai_text_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_ai_text_label, PASSPORT_TR("确定开始说话\n再按确定结束", "確定開始說話\n再按確定結束"));

    s_companion = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_companion);
    lv_obj_set_pos(s_companion, (240 - face::kBigW) / 2, 88);
    lv_obj_set_size(s_companion, face::kBigW, face::kBigH);
    lv_obj_remove_flag(s_companion, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_companion, draw_companion, LV_EVENT_DRAW_MAIN, nullptr);
    show_companion(true);

    s_default_hint = PASSPORT_TR("确定说话 · 上下音量", "確定說話 · 上下音量");
    s_hint_label = ui_pixel_footer(s_screen, s_default_hint, PASSPORT_TR("长按确定返回", "長按確定返回"), &buddy_font_16);
    start_timers();

    bsp_lvgl_unlock();
}

void ui_show() {
    if (!bsp_lvgl_lock(1000)) return;
    if (s_screen == nullptr) {
        bsp_lvgl_unlock();
        ui_init();
        if (!bsp_lvgl_lock(1000)) return;
    }
    if (s_screen) lv_screen_load(s_screen);
    bsp_lvgl_unlock();
}

void ui_hide() {
    if (!bsp_lvgl_lock(1000)) return;
    if (s_volume_timer) {
        lv_timer_delete(s_volume_timer);
        s_volume_timer = nullptr;
    }
    if (s_status_timer) {
        lv_timer_delete(s_status_timer);
        s_status_timer = nullptr;
    }
    if (s_face_timer) {
        lv_timer_delete(s_face_timer);
        s_face_timer = nullptr;
    }
    if (s_screen) {
        lv_obj_delete(s_screen);
        s_screen = nullptr;
        s_header = nullptr;
        s_title_label = nullptr;
        s_top_bar = nullptr;
        s_status_badge = nullptr;
        s_status_label = nullptr;
        s_msg_container = nullptr;
        s_user_text_label = nullptr;
        s_ai_text_label = nullptr;
        s_hint_label = nullptr;
        s_companion = nullptr;
        s_halo = s_halo_outer = s_dot = s_card = s_wave = nullptr;
        s_battery = {};
        for (auto &bar : s_wifi_bars) bar = nullptr;
    }
    std::string().swap(s_user_text);
    std::string().swap(s_ai_reply_buffer);
    bsp_lvgl_unlock();
}

void ui_set_state(State state) {
    if (!begin_update(200)) return;
    if (s_face_state != state) s_waveform.clear();
    s_face_state = state;
    conversation_layout();
    scroll_to_bottom_locked();
    if (s_companion) lv_obj_invalidate(s_companion);  // palette may change (error eyes)
    s_default_hint = state == State::Listening ? PASSPORT_TR("确定结束 · 上下音量", "確定結束 · 上下音量") :
                     state == State::Speaking || state == State::Thinking ?
                     PASSPORT_TR("确定停止 · 上下音量", "確定停止 · 上下音量") : PASSPORT_TR("确定说话 · 上下音量", "確定說話 · 上下音量");
    ui_pixel_label_set_text(s_hint_label, s_default_hint);
    ui_pixel_text_color(s_status_label,
        state == State::Error || state == State::Disconnected ? UI_DANGER :
        state == State::Connecting || state == State::Thinking ? UI_WARNING : UI_TEXT);

    switch (state) {
    case State::Disconnected:
        set_badge_color(kRedAccent);
        if (!WifiManager::GetInstance().IsConnected()) {
            set_status(PASSPORT_TR("Wi-Fi 未连接，请配网", "Wi-Fi 未連線，請先設定"));
        } else {
            set_status(PASSPORT_TR("未连接 · 确定重试", "未連線 · 確定重試"));
        }
        break;
    case State::Connecting:
        set_badge_color(kAmberAccent);
        set_status(PASSPORT_TR("正在连接小智", "正在連線小智"));
        break;
    case State::Idle:
        set_badge_color(kGreenAccent);
        set_status(PASSPORT_TR("准备就绪", "準備就緒"));
        break;
    case State::Listening:
        set_badge_color(kUserBlue);
        set_status(PASSPORT_TR("正在聆听", "正在聆聽"));
        break;
    case State::Thinking:
        set_badge_color(kAmberAccent);
        set_status("正在思考");
        break;
    case State::Speaking:
        set_badge_color(kGreenAccent);
        set_status(PASSPORT_TR("正在回复", "正在回覆"));
        break;
    case State::Error:
        set_badge_color(kRedAccent);
        set_status(PASSPORT_TR("服务异常 · 确定重试", "服務異常 · 確定重試"));
        break;
    }

    bsp_lvgl_unlock();
}

void ui_set_emotion(const char *emotion) {
    if (!begin_update(200)) return;
    s_face_animator.set_mood(face::mood_from_emotion(emotion));
    bsp_lvgl_unlock();
}

void ui_set_status_text(const std::string &text) {
    if (!begin_update(200)) return;
    set_status(text.c_str());
    bsp_lvgl_unlock();
}

void ui_set_user_text(const std::string &text) {
    if (!begin_update(200)) return;
    lv_obj_remove_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
    s_user_text = s_wave ? "" : PASSPORT_TR("你说: ", "你說: ");
    passport::append_utf8_tail(s_user_text, passport::fold_display_text(text), kMaxTextBytes);
    lv_label_set_text(s_user_text_label, s_user_text.c_str());
    conversation_layout();
    scroll_to_bottom_locked();
    bsp_lvgl_unlock();
}

void ui_set_ai_text(const std::string &text) {
    if (!begin_update(200)) return;
    lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    const std::string folded = passport::fold_display_text(text);
    const auto tail = passport::utf8_tail(folded, kMaxTextBytes);
    s_ai_reply_buffer.assign(tail.data(), tail.size());
    std::string display = (s_wave ? "" : "小智: ") + s_ai_reply_buffer;
    lv_label_set_text(s_ai_text_label, display.c_str());
    conversation_layout();
    scroll_to_bottom_locked();
    bsp_lvgl_unlock();
}

void ui_append_ai_text(const std::string &text) {
    if (!begin_update(200)) return;
    lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);

    passport::append_utf8_tail(s_ai_reply_buffer, passport::fold_display_text(text), kMaxTextBytes);
    std::string display = (s_wave ? "" : "小智: ") + s_ai_reply_buffer;
    lv_label_set_text(s_ai_text_label, display.c_str());
    conversation_layout();
    scroll_to_bottom_locked();
    bsp_lvgl_unlock();
}

void ui_set_hint(const std::string &text) {
    if (!begin_update(200)) return;
    lv_label_set_text(s_hint_label, text.c_str());
    bsp_lvgl_unlock();
}

void ui_set_volume(unsigned percent) {
    if (!begin_update(200)) return;
    lv_label_set_text_fmt(s_hint_label, "音量 %u%%", percent);
    if (s_volume_timer) {
        lv_timer_reset(s_volume_timer);
    } else {
        s_volume_timer = lv_timer_create([](lv_timer_t *) {
            s_volume_timer = nullptr;
            if (s_hint_label) {
                lv_label_set_text(s_hint_label, s_default_hint);
            }
        }, 1200, nullptr);
        if (s_volume_timer) lv_timer_set_repeat_count(s_volume_timer, 1);
    }
    bsp_lvgl_unlock();
}

void ui_clear_text() {
    if (!begin_update(200)) return;
    s_ai_reply_buffer.clear();
    s_user_text.clear();
    lv_label_set_text(s_user_text_label, s_user_text.c_str());
    lv_obj_add_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_ai_text_label, "");
    lv_obj_add_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    s_text_expanded = false;
    show_companion(true);
    lv_obj_scroll_to_y(s_msg_container, 0, LV_ANIM_OFF);
    bsp_lvgl_unlock();
}

// The soft pages have a different structure, so a theme change that involves
// one rebuilds the page and puts the conversation back.
static void rebuild_for_theme() {
    lv_obj_t *old = s_screen;
    const bool shown = lv_screen_active() == old;
    const State state = s_face_state;
    const std::string status = lv_label_get_text(s_status_label);
    const std::string old_prefix = s_wave ? "" : PASSPORT_TR("你说: ", "你說: ");
    std::string user = s_user_text.size() >= old_prefix.size() ? s_user_text.substr(old_prefix.size()) : std::string();
    std::string reply = s_ai_reply_buffer;
    s_screen = nullptr;  // keep the visible page until the new one is loaded
    ui_init();
    if (!s_screen) {
        s_screen = old;
        return;
    }
    if (!user.empty()) ui_set_user_text(user);
    if (!reply.empty()) ui_set_ai_text(reply);
    ui_set_state(state);
    if (s_wave) set_status(status.c_str());
    else lv_label_set_text(s_status_label, status.c_str());
    if (shown) lv_screen_load(s_screen);
    lv_obj_delete(old);
}

void ui_refresh_theme() {
    if (!begin_update(200)) return;
    if (s_wave || ui_theme_is_soft()) {
        rebuild_for_theme();
        bsp_lvgl_unlock();
        return;
    }
    ui_pixel_bg_color(s_screen, UI_BG);
    if (s_header) {
        ui_pixel_bg_color(s_header, ui_theme_get() == UI_THEME_NEON ? UI_BG : UI_SURFACE);
        lv_obj_set_style_border_color(s_header, lv_color_hex(UI_BORDER), 0);
        if (s_battery.fill) {
            lv_obj_t *frame = lv_obj_get_parent(s_battery.fill);
            if (frame) {
                lv_obj_set_style_border_color(frame, lv_color_hex(UI_TEXT), 0);
                lv_obj_t *nub = lv_obj_get_child(s_header, lv_obj_get_index(frame) + 1);
                if (nub) ui_pixel_bg_color(nub, UI_TEXT);
            }
        }
        if (s_battery.label) ui_pixel_text_color(s_battery.label, UI_TEXT);
    }
    ui_pixel_text_color(s_title_label, UI_TEXT);
    if (s_top_bar) {
        ui_pixel_bg_color(s_top_bar, UI_BG);
        lv_obj_set_style_border_color(s_top_bar, lv_color_hex(UI_BORDER), 0);
    }
    ui_pixel_text_color(s_status_label,
        s_face_state == State::Error || s_face_state == State::Disconnected ? UI_DANGER :
        s_face_state == State::Connecting || s_face_state == State::Thinking ? UI_WARNING : UI_TEXT);
    set_badge_color(
        s_face_state == State::Error || s_face_state == State::Disconnected ? kRedAccent :
        s_face_state == State::Listening ? kUserBlue :
        s_face_state == State::Idle || s_face_state == State::Speaking ? kGreenAccent : kAmberAccent);
    if (s_msg_container) {
        ui_pixel_bg_color(s_msg_container, UI_BG);
        lv_obj_set_style_border_color(s_msg_container, lv_color_hex(UI_BORDER), 0);
    }
    ui_pixel_text_color(s_user_text_label, kUserBlue);
    ui_pixel_text_color(s_ai_text_label, kTextMain);
    if (s_hint_label) {
        const int32_t idx = lv_obj_get_index(s_hint_label);
        lv_obj_t *divider = idx > 0 ? lv_obj_get_child(s_screen, idx - 1) : nullptr;
        lv_obj_t *secondary = lv_obj_get_child(s_screen, idx + 1);
        if (divider) ui_pixel_bg_color(divider, UI_BORDER);
        ui_pixel_text_color(s_hint_label, UI_TEXT_DIM);
        if (secondary) ui_pixel_text_color(secondary, UI_TEXT_DIM);
    }
    refresh_status_bar();
    if (s_companion) lv_obj_invalidate(s_companion);
    lv_obj_invalidate(s_screen);
    bsp_lvgl_unlock();
}

} // namespace xiaozhi
