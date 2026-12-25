// Xiaozhi: shared terminal conversation view and bounded UTF-8 replies.
#include "apps/xiaozhi/xiaozhi_ui.h"
#include "apps/xiaozhi/xiaozhi_face.h"
#include "apps/xiaozhi/xiaozhi_audio.h"
#include "bsp_display.h"
#include "bsp_battery.h"
#include "launcher/app_registry.h"
#include "ui_pixel.h"
#include "ui_palette.h"
#include "display_text.h"
#include "utf8_tail.h"
#include "app_fonts.h"
#include "wifi_manager.h"
#include "lvgl.h"
#include <esp_log.h>
#include <cstdio>
#include <cstring>
#include "app_locale.h"

namespace xiaozhi {

namespace {

// 小智回复偶尔含字体子集里没有的字符(生僻字、箭头、带圈数字、某些符号等),
// LVGL 会把它们画成方框。按实际字形表逐字检查,缺字换成 '?',其余原样保留。
// 比手工枚举 emoji 区间可靠:display_text.h 的 display_drops() 只覆盖常见 emoji。
static bool has_glyph(uint32_t cp) {
    lv_font_glyph_dsc_t dsc{};
    return lv_font_get_glyph_dsc(&buddy_font_16, &dsc, cp, 0) && !dsc.is_placeholder;
}

static std::string sanitize_font(const std::string &text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const size_t len = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 :
                           (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        bool valid = len != 0 && i + len <= text.size();
        uint32_t cp = len == 1 ? lead : len == 2 ? (lead & 0x1F) :
                      len == 3 ? (lead & 0x0F) : (lead & 0x07);
        for (size_t k = 1; valid && k < len; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            valid = (next & 0xC0) == 0x80;
            cp = (cp << 6) | (next & 0x3F);
        }
        if (!valid) {  // 坏字节原样透传,交给 LVGL 处理
            out.push_back(text[i++]);
            continue;
        }
        if (cp < 0x20 || cp == 0x7F) { i += len; continue; }  // 控制字符
        if (has_glyph(cp)) out.append(text.data() + i, len);
        else out.push_back('?');
        i += len;
    }
    return out;
}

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
// 首次进入小智提示一次"长按上键可翻看记录";非空表示提示还在显示,
// 这段时间内 ui_set_state() 不改写底部文案,否则会被状态流转冲掉。
lv_timer_t *s_tip_timer = nullptr;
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

constexpr size_t kMaxTextBytes = 1200;  // up to 400 three-byte Han characters
constexpr int kTextLineSpace = 4;

// ---- 对话回顾 ----
// 只放 RAM:SPIFFS 空间不够(分区余量约 10KB),而且"回顾本次对话"是临时需求,
// 断电清空反而符合语义。每条截到 360 字节,5 轮×2 条≈3.5KB。
constexpr int kHistoryTurns = 5;
constexpr size_t kHistoryTextBytes = 360;

struct HistoryTurn {
    std::string user;
    std::string ai;
};

HistoryTurn s_history[kHistoryTurns];
int s_history_count = 0;   // 有效轮数(<= kHistoryTurns)
int s_history_head = 0;    // 最近一轮在环形数组里的下标
int s_history_view = -1;   // -1=实时;>=0=正在看倒数第 view 轮
std::string s_live_user;   // 进入翻看前的实时内容,退出时还原
std::string s_live_ai;
// 本轮完整回复:tts 的 sentence_start 逐句替换屏幕文本,这里单独累计供回顾用。
// 新一轮用户说话(ui_set_user_text)时清空。
std::string s_turn_ai;

// view=0 是最近一轮,view=1 是上一轮
int history_index(int view) {
    return (s_history_head - view + kHistoryTurns * 2) % kHistoryTurns;
}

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
    p.screen = theme == UI_THEME_PLAYFUL ? UI_TEXT : UI_BG;
    p.eye = s_face_state == State::Error ? UI_DANGER : UI_ACCENT;
    p.glint = classic ? UI_TEXT : 0xFFFFFF;
    p.blush = classic ? UI_ACCENT : theme == UI_THEME_NEON ? UI_SECONDARY : UI_DANGER;
    p.tear = classic ? UI_TEXT : (theme == UI_THEME_PLAYFUL || theme == UI_THEME_STUDIO) ? UI_SECONDARY : 0x8FC7EF;
    p.warn = UI_WARNING;
    if (theme == UI_THEME_STUDIO) {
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
    s_face_pose = pose;
    if (s_companion && !lv_obj_has_flag(s_companion, LV_OBJ_FLAG_HIDDEN)) lv_obj_invalidate(s_companion);
    if (s_status_badge) lv_obj_invalidate(s_status_badge);
}

void set_badge_color(uint32_t color) {
    s_badge_color = color;
    if (s_status_badge) lv_obj_invalidate(s_status_badge);
}

void show_companion(bool visible) {
    if (!s_companion) return;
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

// 把倒数第 s_history_view 轮刷到屏幕上。会顺带覆盖 s_user_text/s_ai_reply_buffer,
// 让 conversation_layout() 的"有没有内容"判断自动跟着历史走。
void apply_history_locked() {
    if (s_history_view < 0 || s_history_count <= 0) return;
    const HistoryTurn &t = s_history[history_index(s_history_view)];
    s_user_text = t.user;
    s_ai_reply_buffer = t.ai;
    if (s_user_text.empty()) {
        lv_obj_add_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
        std::string u = "历史 " + std::to_string(s_history_view + 1) + "/" +
                        std::to_string(s_history_count) + " 你说: " + s_user_text;
        lv_label_set_text(s_user_text_label, u.c_str());
    }
    // 必须显式取消隐藏:ui_clear_text() 会把 ai label 藏起来,只 set_text 不解除
    // 隐藏的话,翻看时只能看到"你说",看不到"小智"(真机就是这个表现)。
    lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    std::string a = "小智: " + s_ai_reply_buffer;
    lv_label_set_text(s_ai_text_label, a.c_str());
    if (s_hint_label) lv_label_set_text(s_hint_label, "上下翻记录 · 确定返回");
    conversation_layout();
    scroll_to_bottom_locked();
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

} // namespace

void ui_init() {
    // 同 ui_show:首页刷屏期间锁竞争激烈,单次 1000ms 容易失败导致界面不建
    bool locked = false;
    for (int i = 0; i < 6 && !locked; ++i) {
        locked = bsp_lvgl_lock(pdMS_TO_TICKS(500));
    }
    if (!locked) {
        ESP_LOGW("xz_ui", "ui_init: LVGL lock timeout, UI not built");
        return;
    }

    if (s_tip_timer) {
        lv_timer_delete(s_tip_timer);
        s_tip_timer = nullptr;
    }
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
    s_face_state = State::Idle;
    s_user_text.clear();
    s_ai_reply_buffer.clear();
    // 重建界面时清掉翻看状态(历史缓冲保留,下次进来还能翻)
    s_history_view = -1;
    s_live_user.clear();
    s_live_ai.clear();
    s_text_expanded = false;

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
    // 每次进入小智提示一次可翻看记录,8 秒后回到默认文案。
    // 不做"只显示一次":错过那一次就再也没有入口,反而不如每次进来都提一句。
    ui_pixel_label_set_text(s_hint_label, PASSPORT_TR("长按上键翻看记录", "長按上鍵翻看記錄"));
    s_tip_timer = lv_timer_create([](lv_timer_t *) {
        s_tip_timer = nullptr;
        if (s_hint_label && s_history_view < 0) {
            ui_pixel_label_set_text(s_hint_label, s_default_hint);
        }
    }, 8000, nullptr);
    if (s_tip_timer) lv_timer_set_repeat_count(s_tip_timer, 1);
    s_status_timer = lv_timer_create([](lv_timer_t *) {
        if (s_screen && app_registry_screen_is_on()) refresh_status_bar();
    }, 5000, nullptr);
    s_face_animator = face::Animator{};
    s_waveform.clear();
    s_face_pose = s_face_animator.step(face_activity(s_face_state));
    s_face_timer = lv_timer_create(face_tick, face::kFramePeriodMs, nullptr);

    bsp_lvgl_unlock();
}

void ui_show() {
    // 上层(首页)切走时可能还在刷屏、长时间占着 LVGL 锁。原先只等 1000ms,
    // 抢不到就静默返回 —— 结果是 app 在后台正常运行、屏幕却还停在首页
    // (程序化切换 app 时必现,手动双击通常没事,因为那时首页已经静止)。
    bool locked = false;
    for (int i = 0; i < 6 && !locked; ++i) {
        locked = bsp_lvgl_lock(pdMS_TO_TICKS(500));
    }
    if (!locked) {
        ESP_LOGW("xz_ui", "ui_show: LVGL lock timeout, screen not switched");
        return;
    }
    if (s_screen == nullptr) {
        bsp_lvgl_unlock();
        ui_init();
        locked = false;
        for (int i = 0; i < 6 && !locked; ++i) {
            locked = bsp_lvgl_lock(pdMS_TO_TICKS(500));
        }
        if (!locked) return;
    }
    if (s_screen) lv_screen_load(s_screen);
    bsp_lvgl_unlock();
}

void ui_hide() {
    if (!bsp_lvgl_lock(1000)) return;
    if (s_tip_timer) {
        lv_timer_delete(s_tip_timer);
        s_tip_timer = nullptr;
    }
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
    // 翻看历史时保持"上下翻记录 · 确定返回";首次进入的引导提示也在这 8 秒内
    // 不能被状态流转(Idle→Listening 等)冲掉。两者都为假才写默认文案。
    if (s_history_view < 0 && s_tip_timer == nullptr) {
        ui_pixel_label_set_text(s_hint_label, s_default_hint);
    }
    ui_pixel_text_color(s_status_label,
        state == State::Error || state == State::Disconnected ? UI_DANGER :
        state == State::Connecting || state == State::Thinking ? UI_WARNING : UI_TEXT);

    switch (state) {
    case State::Disconnected:
        set_badge_color(kRedAccent);
        if (!WifiManager::GetInstance().IsConnected()) {
            lv_label_set_text(s_status_label, PASSPORT_TR("Wi-Fi 未连接，请配网", "Wi-Fi 未連線，請先設定"));
        } else {
            lv_label_set_text(s_status_label, PASSPORT_TR("未连接 · 确定重试", "未連線 · 確定重試"));
        }
        break;
    case State::Connecting:
        set_badge_color(kAmberAccent);
        lv_label_set_text(s_status_label, PASSPORT_TR("正在连接小智", "正在連線小智"));
        break;
    case State::Idle:
        set_badge_color(kGreenAccent);
        lv_label_set_text(s_status_label, PASSPORT_TR("准备就绪", "準備就緒"));
        break;
    case State::Listening:
        set_badge_color(kUserBlue);
        lv_label_set_text(s_status_label, PASSPORT_TR("正在聆听", "正在聆聽"));
        break;
    case State::Thinking:
        set_badge_color(kAmberAccent);
        lv_label_set_text(s_status_label, "正在思考");
        break;
    case State::Speaking:
        set_badge_color(kGreenAccent);
        lv_label_set_text(s_status_label, PASSPORT_TR("正在回复", "正在回覆"));
        break;
    case State::Error:
        set_badge_color(kRedAccent);
        lv_label_set_text(s_status_label, PASSPORT_TR("服务异常 · 确定重试", "服務異常 · 確定重試"));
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
    lv_label_set_text(s_status_label, text.c_str());
    bsp_lvgl_unlock();
}

void ui_set_user_text(const std::string &text) {
    if (!begin_update(200)) return;
    s_turn_ai.clear();   // 新的用户发言 = 新一轮,清掉上一轮累计的回复
    std::string built = "你说: ";
    passport::append_utf8_tail(built, sanitize_font(passport::fold_display_text(text)), kMaxTextBytes);
    if (s_history_view >= 0) {
        // 正在翻看历史:实时内容只进影子,退出翻看时再一次性接回屏幕,
        // 否则云端继续回话会把用户正在读的那一轮顶掉。
        s_live_user = built;
        bsp_lvgl_unlock();
        return;
    }
    lv_obj_remove_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
    s_user_text = built;
    lv_label_set_text(s_user_text_label, s_user_text.c_str());
    conversation_layout();
    scroll_to_bottom_locked();
    bsp_lvgl_unlock();
}

void ui_set_ai_text(const std::string &text) {
    if (!begin_update(200)) return;
    const std::string folded = sanitize_font(passport::fold_display_text(text));
    const auto tail = passport::utf8_tail(folded, kMaxTextBytes);
    if (s_history_view >= 0) {
        s_live_ai.assign(tail.data(), tail.size());
        bsp_lvgl_unlock();
        return;
    }
    lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
    s_ai_reply_buffer.assign(tail.data(), tail.size());
    std::string display = "小智: " + s_ai_reply_buffer;
    lv_label_set_text(s_ai_text_label, display.c_str());
    conversation_layout();
    scroll_to_bottom_locked();
    bsp_lvgl_unlock();
}

void ui_append_ai_text(const std::string &text) {
    if (!begin_update(200)) return;
    if (s_history_view >= 0) {
        passport::append_utf8_tail(s_live_ai, sanitize_font(passport::fold_display_text(text)), kMaxTextBytes);
        bsp_lvgl_unlock();
        return;
    }
    lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);

    passport::append_utf8_tail(s_ai_reply_buffer, sanitize_font(passport::fold_display_text(text)), kMaxTextBytes);
    std::string display = "小智: " + s_ai_reply_buffer;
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
    // 启动时会同步一次音量,若直接写会把"长按上键翻看记录"的引导提示冲掉
    // (提示只显示 5 秒,被冲掉就等于从没出现过)。
    if (s_tip_timer != nullptr) {
        bsp_lvgl_unlock();
        return;
    }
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
    // 新对话开始:退出翻看状态,否则退出时会拿空的影子内容覆盖屏幕
    s_history_view = -1;
    s_live_user.clear();
    s_live_ai.clear();
    s_turn_ai.clear();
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

// ---- 对话回顾 ----

void ui_append_turn_ai(const std::string &text) {
    if (!begin_update(200)) return;
    const std::string folded = sanitize_font(passport::fold_display_text(text));
    // 句间补一个空格,避免两个句子直接粘在一起(不额外加换行,历史区高度有限)
    if (!s_turn_ai.empty()) passport::append_utf8_tail(s_turn_ai, " ", kHistoryTextBytes + 8);
    passport::append_utf8_tail(s_turn_ai, folded, kHistoryTextBytes);
    bsp_lvgl_unlock();
}

void ui_commit_turn(void) {
    if (!begin_update(200)) return;
    if (!s_user_text.empty() || !s_ai_reply_buffer.empty() || !s_turn_ai.empty()) {
        // 状态抖动可能让同一条提交两次,内容相同就跳过
        // s_user_text 带"你说: "前缀(ui_set_user_text 写入时加的),存历史要剥掉,
        // 否则历史里再加一次前缀会变成"你说: 你说: ..."
        std::string user_only = s_user_text;
        const char *kUserPrefix = "你说: ";
        if (user_only.rfind(kUserPrefix, 0) == 0) user_only.erase(0, std::strlen(kUserPrefix));
        // 优先用整轮累计(s_turn_ai):s_ai_reply_buffer 只是最后一句
        const std::string &ai_full = s_turn_ai.empty() ? s_ai_reply_buffer : s_turn_ai;
        const bool dup = s_history_count > 0 &&
                         s_history[history_index(0)].user == user_only &&
                         s_history[history_index(0)].ai == ai_full;
        if (!dup) {
            s_history_head = (s_history_head + 1) % kHistoryTurns;
            HistoryTurn &slot = s_history[s_history_head];
            const auto u = passport::utf8_tail(user_only, kHistoryTextBytes);
            const auto a = passport::utf8_tail(ai_full, kHistoryTextBytes);
            slot.user.assign(u.data(), u.size());
            slot.ai.assign(a.data(), a.size());
            if (s_history_count < kHistoryTurns) ++s_history_count;
        }
        // 本轮已入账,立刻清空累计。不能只靠 ui_set_user_text 清:服务端主动说话
        // (告别语、提醒播报)没有 stt 报文,那样会把上一轮的回复粘到这一轮里。
        s_turn_ai.clear();
    }
    bsp_lvgl_unlock();
}

bool ui_history_active(void) { return s_history_view >= 0; }

bool ui_history_toggle(void) {
    if (!begin_update(200)) return false;
    bool entered = false;
    if (s_history_view >= 0) {
        // 退出翻看:还原实时内容。翻看期间实时更新都写在 s_live_*,这里一次性接回。
        s_history_view = -1;
        s_user_text = s_live_user;
        s_ai_reply_buffer = s_live_ai;
        s_live_user.clear();
        s_live_ai.clear();
        if (s_user_text.empty()) {
            lv_obj_add_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_user_text_label, LV_OBJ_FLAG_HIDDEN);
            std::string u = "你说: " + s_user_text;
            lv_label_set_text(s_user_text_label, u.c_str());
        }
        if (s_ai_reply_buffer.empty()) {
            lv_obj_add_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN);
            std::string a = "小智: " + s_ai_reply_buffer;
            lv_label_set_text(s_ai_text_label, a.c_str());
        }
        if (s_hint_label) lv_label_set_text(s_hint_label, s_default_hint);
        conversation_layout();
        scroll_to_bottom_locked();
    } else if (s_history_count > 0) {
        s_live_user = s_user_text;
        s_live_ai = s_ai_reply_buffer;
        s_history_view = 0;
        apply_history_locked();
        entered = true;
    }
    bsp_lvgl_unlock();
    return entered;
}

void ui_history_move(int delta) {
    if (s_history_view < 0) return;
    if (!begin_update(200)) return;
    const int next = s_history_view + delta;
    if (next >= 0 && next < s_history_count) {
        s_history_view = next;
        apply_history_locked();
    }
    bsp_lvgl_unlock();
}

void ui_refresh_theme() {
    if (!begin_update(200)) return;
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
