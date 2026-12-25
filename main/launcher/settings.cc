// System settings: shared terminal rows and amber focus.
#include "launcher/settings.h"

#include "companion_auth.h"

#include "apps/podcast/media_visuals.h"
#include "launcher/app_registry.h"
#include "launcher/wifi_picker.h"
#include "launcher/network_diagnostics.h"
#include "esp_timer.h"
#include <atomic>
#include "bsp_audio.h"
#include "ui_sfx.h"
#include "bsp_battery.h"
#include "launcher/battery_guard.h"
#include "bsp_display.h"
#include "ui/pixel_scene.h"
#include "ui_pixel.h"
#include "app_fonts.h"
#include "esp_log.h"
#include "wifi_manager.h"
#include "lvgl.h"
#include "nvs.h"

#include <algorithm>
#include <cstdio>
#include "app_locale.h"

namespace {

constexpr char kTag[] = "settings";
constexpr char kNvsNamespace[] = "system_prefs";

// Volume is adjusted in place: OK enters, UP/DOWN step and stop at the ends,
// OK leaves. Cycling made one press past 100% go silent, easy to miss in a
// noisy street.
constexpr uint8_t kVolumeStep = 10;
constexpr uint8_t kBrightness[] = {20, 40, 60, 80, 100};
constexpr uint16_t kTimeouts[] = {0, 15, 30, 60, 120, 300};
constexpr size_t kRowCount = 13;
constexpr size_t kAppsRow = 11, kMaxAppRows = APP_ID_COUNT, kVisibleRows = 7;
constexpr size_t kVoiceRow = 8;
constexpr size_t kPomodoroRow = 9, kReminderRow = 10, kResetRow = 12;
std::atomic<uint8_t> s_alert_volumes[2]{UI_SFX_ALARM_VOLUME, UI_SFX_ALARM_VOLUME};
std::atomic<bool> s_voice_tap{false};
// App volume keys apply at once and persist once the presses stop. Without SPI
// flash auto-suspend every NVS commit stalls drawing and audio for its length,
// so a burst of presses must not mean a burst of commits.
constexpr int64_t kVolumeSaveDelayUs = 1500 * 1000;
std::atomic<int64_t> s_volume_dirty_us{0};

uint8_t s_volume = 80;
uint8_t s_brightness = 80;
uint16_t s_timeout = 60;
ui_theme_t s_theme = UI_THEME_CLASSIC;
size_t s_selected = 0;
bool s_volume_editing = false;
lv_obj_t *s_screen;
lv_obj_t *s_rows[kRowCount];
lv_obj_t *s_values[kRowCount];
lv_obj_t *s_names[kRowCount];
lv_obj_t *s_hint, *s_help, *s_confirm, *s_scroll;
size_t s_scroll_first = 0;
uint8_t s_seen_vol = 255, s_seen_bri = 255;
bool s_seen_sfx = false, s_seen_vol_edit = false;
size_t s_seen_sel = kRowCount;
lv_timer_t *s_battery_timer;
ui_pixel_battery_t s_battery{};
lv_obj_t *s_wifi_bars[3] = {nullptr, nullptr, nullptr};
bool s_reset_pending = false;
std::atomic<int64_t> s_outdoor_until_us{0};
std::atomic<uint8_t> s_outdoor_restore{80};

template <typename T, size_t N>
T validated(const T (&values)[N], T value, T fallback) {
    for (T candidate : values) {
        if (candidate == value) return value;
    }
    return fallback;
}

template <typename T, size_t N>
T next_value(const T (&values)[N], T current) {
    for (size_t i = 0; i < N; ++i) {
        if (values[i] > current) return values[i];
    }
    return values[0];
}

bool s_apps_open = false;
size_t s_apps_selected = 0;
size_t s_app_count = 0;
passport_app_id_t s_app_ids[kMaxAppRows] = {};
lv_obj_t *s_apps_screen;
lv_obj_t *s_apps_rows[kMaxAppRows];
lv_obj_t *s_apps_names[kMaxAppRows];
lv_obj_t *s_apps_values[kMaxAppRows];
lv_obj_t *s_apps_hint, *s_apps_help;
ui_pixel_battery_t s_apps_battery{};
lv_obj_t *s_apps_wifi_bars[3] = {nullptr, nullptr, nullptr};
size_t first_visible(size_t selected, size_t count) {
    if (count <= kVisibleRows || selected < kVisibleRows) return 0;
    return std::min(selected - (kVisibleRows - 1), count - kVisibleRows);
}

void wifi_status(int *bars, uint32_t *color) {
    *bars = 0;
    *color = UI_TEXT_DIM;
    if (!WifiManager::GetInstance().IsConnected()) return;
    const int rssi = WifiManager::GetInstance().GetRssi();
    *bars = rssi >= -60 ? 3 : (rssi >= -75 ? 2 : 1);
    *color = UI_TEXT;
}

void dispose_apps_ui() {
    lv_obj_t *screen = s_apps_screen;
    s_apps_screen = nullptr;
    s_apps_open = false;
    s_apps_hint = s_apps_help = nullptr;
    s_apps_battery = {};
    for (size_t i = 0; i < kMaxAppRows; ++i) {
        s_apps_rows[i] = nullptr;
        s_apps_names[i] = nullptr;
        s_apps_values[i] = nullptr;
    }
    s_apps_wifi_bars[0] = s_apps_wifi_bars[1] = s_apps_wifi_bars[2] = nullptr;
    if (screen) lv_obj_delete(screen);
}

void save_all() {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    esp_err_t result = nvs_set_u8(handle, "volume", s_volume);
    if (result == ESP_OK) result = nvs_set_u8(handle, "brightness", s_brightness);
    if (result == ESP_OK) result = nvs_set_u16(handle, "timeout", s_timeout);
    if (result == ESP_OK) result = nvs_set_u8(handle, "theme", static_cast<uint8_t>(s_theme));
    if (result == ESP_OK) result = nvs_set_u8(handle, "key_sound", ui_sfx_enabled() ? 1 : 0);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    if (result != ESP_OK) ESP_LOGW(kTag, "Failed to save settings: %s", esp_err_to_name(result));
    else s_volume_dirty_us = 0;
}

void apply_settings() {
    s_outdoor_until_us = 0;
    bsp_audio_set_master_volume(s_volume);
    bsp_display_set_master_brightness(battery_brightness(bsp_battery_soc(), s_brightness));
    app_registry_set_screen_timeout(s_timeout);
    ui_theme_set(s_theme);
}

void draw_scroll(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_scrollbar(ink, 201, static_cast<unsigned>(s_scroll_first), 7, kRowCount, UI_ACCENT);
}

void draw_row_widget(lv_event_t *event) {
    const auto idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    const bool selected = idx == s_selected;
    const bool studio = ui_theme_is_studio();
    pixel_scene::Ink ink(event);
    if (idx == 0 || idx == 1) {
        if (idx == 0 && s_volume_editing) return;
        const uint8_t pct = idx == 0 ? s_volume : s_brightness;
        const int bx = 104, by = 12, bw = 38, bh = 4;
        const int rad = studio ? 2 : 0;
        ink.rbox(bx, by, bw, bh, selected ? UI_SURFACE : UI_BORDER, rad);
        if (pct > 0) {
            const int fw = std::max(3, bw * int(pct) / 100);
            ink.rbox(bx, by, fw, bh, selected ? UI_ON_ACCENT : UI_ACCENT, rad);
        }
    } else if (idx == 4) {
        const bool on = ui_sfx_enabled();
        const int sx = 176, sy = 7, sw = 24, sh = 12;
        const int rad = studio ? 6 : 0;
        const uint32_t track = selected ? UI_SURFACE : (on ? UI_SUCCESS : UI_BORDER);
        ink.rbox(sx, sy, sw, sh, track, rad);
        const int kx = on ? (sx + sw - 10) : (sx + 2);
        const uint32_t knob = selected ? (on ? UI_ACCENT : UI_TEXT_DIM) : UI_TEXT;
        ink.rbox(kx, sy + 2, 8, 8, knob, studio ? 4 : 0);
    }
}

void refresh_ui() {
    if (!s_screen) return;
    const size_t first = s_selected < 7 ? 0 : kRowCount - 7;
    for (size_t i = 0; i < kRowCount; ++i) {
        const bool selected = i == s_selected;
        lv_obj_set_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN, s_reset_pending || i < first || i >= first + 7);
        if (i >= first) lv_obj_set_y(s_rows[i], 38 + static_cast<int>(i - first) * 29);
        const uint32_t focus = s_reset_pending && i == kResetRow ? UI_DANGER : UI_ACCENT;
        ui_pixel_bg_color(s_rows[i], selected ? focus : UI_BG);
        ui_pixel_text_color(s_names[i], selected ? UI_ON_ACCENT : UI_TEXT);
        ui_pixel_text_color(s_values[i], selected ? UI_ON_ACCENT : UI_TEXT_DIM);
    }
    if (s_scroll) {
        lv_obj_set_flag(s_scroll, LV_OBJ_FLAG_HIDDEN, s_reset_pending);
        if (first != s_scroll_first) {
            s_scroll_first = first;
            lv_obj_invalidate(s_scroll);
        }
    }
    if (s_volume != s_seen_vol || s_volume_editing != s_seen_vol_edit || s_selected != s_seen_sel) {
        if (s_rows[0]) lv_obj_invalidate(s_rows[0]);
    }
    if (s_brightness != s_seen_bri || s_selected != s_seen_sel) {
        if (s_rows[1]) lv_obj_invalidate(s_rows[1]);
    }
    if (ui_sfx_enabled() != s_seen_sfx || s_selected != s_seen_sel) {
        if (s_rows[4]) lv_obj_invalidate(s_rows[4]);
    }
    s_seen_vol = s_volume;
    s_seen_bri = s_brightness;
    s_seen_sfx = ui_sfx_enabled();
    s_seen_vol_edit = s_volume_editing;
    s_seen_sel = s_selected;

    char value[20];
    std::snprintf(value, sizeof(value), s_volume_editing && s_selected == 0 ? "- %u%% +" : "%u%%",
                  static_cast<unsigned>(s_volume));
    lv_label_set_text(s_values[0], value);
    std::snprintf(value, sizeof(value), "%u%%", static_cast<unsigned>(s_brightness));
    lv_label_set_text(s_values[1], value);
    if (s_timeout == 0) {
        lv_label_set_text(s_values[2], "常亮");
    } else {
        std::snprintf(value, sizeof(value), "%u 秒", static_cast<unsigned>(s_timeout));
        lv_label_set_text(s_values[2], value);
    }
    lv_label_set_text(s_values[3], ui_theme_name(s_theme));
    lv_label_set_text(s_values[4], ui_sfx_enabled() ? PASSPORT_TR("开", "開") : PASSPORT_TR("关", "關"));
    lv_label_set_text(s_values[5], PASSPORT_TR("打开", "開啟"));
    lv_label_set_text(s_values[6], PASSPORT_TR("打开", "開啟"));
    lv_label_set_text(s_values[7], "查看");
    ui_pixel_label_set_text(s_values[kVoiceRow], s_voice_tap ? PASSPORT_TR("点按切换", "點按切換") : PASSPORT_TR("按住说话", "按住說話"));
    for (size_t row : {kPomodoroRow, kReminderRow}) {
        std::snprintf(value, sizeof(value), s_volume_editing && s_selected == row ? "- %u%% +" : "%u%%",
                      unsigned(settings_get_alert_volume(row == kReminderRow)));
        lv_label_set_text(s_values[row], value);
    }
    const uint32_t manageable = app_registry_manageable_mask();
    snprintf(value, sizeof(value), "%d/%d", __builtin_popcount(manageable & ~app_registry_disabled_mask()),
             __builtin_popcount(manageable));
    lv_label_set_text(s_values[kAppsRow], value);
    lv_label_set_text(s_values[kResetRow], s_reset_pending ? PASSPORT_TR("再次确定", "再次確定") : PASSPORT_TR("恢复", "恢復"));
    static const char *hints[kRowCount] = {
        PASSPORT_TR("确定后上下调音量", "確定後上下調音量"), PASSPORT_TR("长按下键满亮两分钟", "長按下鍵全亮兩分鐘"),
        PASSPORT_TR("确定切换熄屏时间", "確定切換關閉螢幕時間"), PASSPORT_TR("确定切换主题", "確定切換主題"),
        PASSPORT_TR("轻触反馈", "輕觸回饋"), PASSPORT_TR("手机配网、资料与名片", "手機設定、資料與名片"), PASSPORT_TR("设备选网与已存网络", "裝置選網與已存網路"), PASSPORT_TR("查看网络、时间与电量", "查看網路、時間與電量"), PASSPORT_TR("确定切换上键录音方式", "確定切換上鍵錄音方式"), PASSPORT_TR("确定后上下调音量", "確定後上下調音量"), PASSPORT_TR("确定后上下调音量", "確定後上下調音量"), PASSPORT_TR("选择要开启的应用", "選擇要開啟的應用"), PASSPORT_TR("仅恢复设备设置", "僅恢復裝置設定")
    };
    lv_obj_set_flag(s_confirm, LV_OBJ_FLAG_HIDDEN, !s_reset_pending);
    lv_obj_set_flag(s_help, LV_OBJ_FLAG_HIDDEN, s_reset_pending);
    ui_pixel_label_set_text(s_help, s_volume_editing ? PASSPORT_TR("上键加 · 下键减", "上鍵加 · 下鍵減") : hints[s_selected]);
    ui_pixel_label_set_text(s_hint, s_reset_pending ? PASSPORT_TR("再次确定恢复", "再次確定恢復")
                                    : s_volume_editing ? PASSPORT_TR("确定完成", "確定完成")
                                    : PASSPORT_TR("上下选择 · 确定调整", "上下選擇 · 確定調整"));

    const bool wifi_ok = WifiManager::GetInstance().IsConnected();
    int bars = 0;
    uint32_t wifi_col = UI_TEXT_DIM;
    if (wifi_ok) {
        int rssi = WifiManager::GetInstance().GetRssi();
        bars = rssi >= -60 ? 3 : (rssi >= -75 ? 2 : 1);
        wifi_col = UI_TEXT;
    }
    ui_pixel_wifi_bars_set(s_wifi_bars, bars, wifi_col);
}

void refresh_apps_ui() {
    if (!s_apps_screen || !s_app_count) return;
    const size_t first = first_visible(s_apps_selected, s_app_count);
    for (size_t i = 0; i < s_app_count; ++i) {
        const bool selected = i == s_apps_selected;
        lv_obj_set_flag(s_apps_rows[i], LV_OBJ_FLAG_HIDDEN, i < first || i >= first + kVisibleRows);
        if (i >= first) lv_obj_set_y(s_apps_rows[i], 38 + static_cast<int>(i - first) * 29);
        ui_pixel_bg_color(s_apps_rows[i], selected ? UI_ACCENT : UI_BG);
        ui_pixel_text_color(s_apps_names[i], selected ? UI_ON_ACCENT : UI_TEXT);
        ui_pixel_text_color(s_apps_values[i], selected ? UI_ON_ACCENT : UI_TEXT_DIM);
        lv_label_set_text(s_apps_values[i],
                          app_registry_enabled(s_app_ids[i]) ? PASSPORT_TR("开", "開") : PASSPORT_TR("关", "關"));
    }
    ui_pixel_label_set_text(s_apps_help, PASSPORT_TR("确定开启或关闭此应用", "確定開啟或關閉此應用"));
    ui_pixel_label_set_text(s_apps_hint, PASSPORT_TR("上下选择 · 确定切换", "上下選擇 · 確定切換"));

    int bars = 0;
    uint32_t wifi_col = UI_TEXT_DIM;
    wifi_status(&bars, &wifi_col);
    ui_pixel_wifi_bars_set(s_apps_wifi_bars, bars, wifi_col);
}

void draw_neon_focus(lv_event_t *event) {
    auto *row = static_cast<lv_obj_t *>(lv_event_get_target(event));
    if (ui_theme_get() != UI_THEME_NEON ||
        !lv_color_eq(lv_obj_get_style_bg_color(row, LV_PART_MAIN), lv_color_hex(UI_ACCENT))) return;
    lv_area_t bounds;
    lv_obj_get_coords(row, &bounds);
    lv_draw_rect_dsc_t paint;
    lv_draw_rect_dsc_init(&paint);
    paint.bg_color = lv_color_hex(UI_BG);
    paint.bg_opa = LV_OPA_COVER;
    auto *layer = lv_event_get_layer(event);
    for (int y = 0; y < 6; ++y) {
        const lv_area_t top = {bounds.x1, bounds.y1 + y, bounds.x1 + 5 - y, bounds.y1 + y};
        const lv_area_t bottom = {bounds.x2 - 5 + y, bounds.y2 - y, bounds.x2, bounds.y2 - y};
        lv_draw_rect(layer, &paint, &top);
        lv_draw_rect(layer, &paint, &bottom);
    }
}

void create_ui() {
    s_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    ui_pixel_background(s_screen);

    lv_obj_t *top = ui_pixel_top_bar(s_screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    lv_obj_t *title = ui_pixel_label(top, PASSPORT_TR("设置", "設定"), &buddy_font_16, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
    s_battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());

    const bool studio = ui_theme_is_studio();
    s_scroll_first = 0;
    s_seen_vol = s_seen_bri = 255;
    s_seen_sfx = s_seen_vol_edit = false;
    s_seen_sel = kRowCount;

    static const char *labels[kRowCount] = {
        "音量", PASSPORT_TR("屏幕亮度", "螢幕亮度"), PASSPORT_TR("自动熄屏", "自動關閉螢幕"), PASSPORT_TR("外观主题", "外觀主題"), PASSPORT_TR("按键音效", "按鍵音效"), PASSPORT_TR("手机设置", "手機設定"), PASSPORT_TR("无线网络", "無線網路"), PASSPORT_TR("网络与时间", "網路與時間"), PASSPORT_TR("随身语音", "隨身語音"), PASSPORT_TR("番茄钟音量", "番茄鐘音量"), "提醒音量", PASSPORT_TR("应用开关", "應用開關"), PASSPORT_TR("恢复默认", "恢復預設")
    };
    for (size_t i = 0; i < kRowCount; ++i) {
        const int y = 38 + static_cast<int>(i) * 29;
        s_rows[i] = lv_obj_create(s_screen);
        lv_obj_set_size(s_rows[i], 212, 27);
        lv_obj_set_pos(s_rows[i], 12, y);
        lv_obj_set_style_radius(s_rows[i], studio ? 6 : 0, 0);
        lv_obj_set_style_bg_color(s_rows[i], lv_color_hex(UI_PAPER), 0);
        lv_obj_set_style_bg_opa(s_rows[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_rows[i], 0, 0);
        lv_obj_set_style_border_color(s_rows[i], lv_color_hex(UI_BORDER), 0);
        lv_obj_set_style_pad_hor(s_rows[i], 12, 0);
        lv_obj_set_style_pad_ver(s_rows[i], 0, 0);
        lv_obj_clear_flag(s_rows[i], LV_OBJ_FLAG_SCROLLABLE);
        if (ui_theme_get() == UI_THEME_NEON)
            lv_obj_add_event_cb(s_rows[i], draw_neon_focus, LV_EVENT_DRAW_MAIN, nullptr);
        if (i == 0 || i == 1 || i == 4)
            lv_obj_add_event_cb(s_rows[i], draw_row_widget, LV_EVENT_DRAW_MAIN_END,
                                reinterpret_cast<void *>(i));

        s_names[i] = ui_pixel_label(s_rows[i], labels[i], &buddy_font_16, UI_TEXT);
        lv_obj_align(s_names[i], LV_ALIGN_LEFT_MID, 0, 0);

        s_values[i] = ui_pixel_label(s_rows[i], "", &buddy_font_16, UI_SKY_DARK);
        lv_obj_align(s_values[i], LV_ALIGN_RIGHT_MID, i == 4 ? -30 : 0, 0);
    }

    s_scroll = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_scroll);
    lv_obj_clear_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_scroll, 231, 38);
    lv_obj_set_size(s_scroll, 3, 201);
    lv_obj_add_event_cb(s_scroll, draw_scroll, LV_EVENT_DRAW_MAIN, nullptr);

    s_help = ui_pixel_label(s_screen, "", &buddy_font_16, UI_TEXT_DIM);
    // Aligned with the row labels (row x 12 + 12 px inner padding).
    lv_obj_set_pos(s_help, 24, 244); lv_obj_set_size(s_help, 192, 22);
    lv_label_set_long_mode(s_help, LV_LABEL_LONG_DOT);
    s_hint = ui_pixel_footer(s_screen, "", PASSPORT_TR("长按确定返回", "長按確定返回"), &buddy_font_16);
    s_confirm = lv_obj_create(s_screen); lv_obj_remove_style_all(s_confirm);
    lv_obj_remove_flag(s_confirm, LV_OBJ_FLAG_SCROLLABLE); lv_obj_set_pos(s_confirm, 12, 42); lv_obj_set_size(s_confirm, 216, 214);
    lv_obj_set_style_bg_opa(s_confirm, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_confirm, lv_color_hex(UI_SURFACE), 0);
    lv_obj_set_style_border_width(s_confirm, 1, 0);
    lv_obj_set_style_border_color(s_confirm, lv_color_hex(UI_DANGER), 0);
    if (studio) lv_obj_set_style_radius(s_confirm, 8, 0);
    auto *question = ui_pixel_label(s_confirm, PASSPORT_TR("恢复默认设置？", "恢復預設設定？"), &ui_font_20, UI_DANGER);
    lv_obj_set_pos(question, 14, 14); lv_obj_set_width(question, 188);
    auto *consequence = ui_pixel_label(s_confirm, PASSPORT_TR("音量、亮度设为 80%\n60 秒自动熄屏\n主题恢复经典绿\n按键音效和应用全开\n电脑配对将清除\nWi-Fi 与个人资料保留\n上下键取消", "音量、亮度設為 80%\n60 秒自動關閉螢幕\n主題恢復經典綠\n按鍵音效和應用全開\n電腦配對將清除\nWi-Fi 與個人資料保留\n上下鍵取消"), &buddy_font_16, UI_TEXT);
    lv_obj_set_pos(consequence, 14, 52); lv_obj_set_width(consequence, 188);
    lv_obj_set_style_text_line_space(consequence, 5, 0);

    refresh_ui();
}

void create_apps_ui() {
    s_apps_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(s_apps_screen, LV_OBJ_FLAG_SCROLLABLE);
    ui_pixel_background(s_apps_screen);

    lv_obj_t *top = ui_pixel_top_bar(s_apps_screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, s_apps_wifi_bars);
    lv_obj_t *title = ui_pixel_label(top, PASSPORT_TR("应用开关", "應用開關"), &buddy_font_16, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
    s_apps_battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT,
                                             &lv_font_montserrat_14);
    ui_pixel_battery_set(&s_apps_battery, bsp_battery_soc());

    for (size_t i = 0; i < s_app_count; ++i) {
        const passport_app_t *app = app_registry_get_by_id(s_app_ids[i]);
        s_apps_rows[i] = lv_obj_create(s_apps_screen);
        lv_obj_set_size(s_apps_rows[i], 216, 27);
        lv_obj_set_pos(s_apps_rows[i], 12, 38 + static_cast<int>(i) * 29);
        lv_obj_set_style_radius(s_apps_rows[i], ui_theme_is_studio() ? 6 : 0, 0);
        lv_obj_set_style_bg_color(s_apps_rows[i], lv_color_hex(UI_PAPER), 0);
        lv_obj_set_style_bg_opa(s_apps_rows[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_apps_rows[i], 0, 0);
        lv_obj_set_style_border_color(s_apps_rows[i], lv_color_hex(UI_BORDER), 0);
        lv_obj_set_style_pad_hor(s_apps_rows[i], 12, 0);
        lv_obj_set_style_pad_ver(s_apps_rows[i], 0, 0);
        lv_obj_clear_flag(s_apps_rows[i], LV_OBJ_FLAG_SCROLLABLE);
        if (ui_theme_get() == UI_THEME_NEON)
            lv_obj_add_event_cb(s_apps_rows[i], draw_neon_focus, LV_EVENT_DRAW_MAIN, nullptr);

        s_apps_names[i] = ui_pixel_label(s_apps_rows[i],
                                         app && app->name ? app->name : "",
                                         &buddy_font_16, UI_TEXT);
        lv_obj_align(s_apps_names[i], LV_ALIGN_LEFT_MID, 0, 0);

        s_apps_values[i] = ui_pixel_label(s_apps_rows[i], "", &buddy_font_16, UI_SKY_DARK);
        lv_obj_align(s_apps_values[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }

    s_apps_help = ui_pixel_label(s_apps_screen, "", &buddy_font_16, UI_TEXT_DIM);
    lv_obj_set_pos(s_apps_help, 24, 244); lv_obj_set_size(s_apps_help, 192, 22);
    lv_label_set_long_mode(s_apps_help, LV_LABEL_LONG_DOT);
    s_apps_hint = ui_pixel_footer(s_apps_screen, "", PASSPORT_TR("长按确定返回", "長按確定返回"), &buddy_font_16);
    refresh_apps_ui();
}

void open_apps_menu() {
    bsp_lvgl_lock(-1);
    s_apps_selected = 0;
    s_app_count = std::min(app_registry_toggle_count(), kMaxAppRows);
    for (size_t i = 0; i < s_app_count; ++i) {
        const passport_app_t *app = app_registry_get_toggleable(i);
        s_app_ids[i] = app ? app->id : APP_ID_COUNT;
    }
    create_apps_ui();
    s_apps_open = true;
    lv_scr_load(s_apps_screen);
    bsp_lvgl_unlock();
}

void close_apps_menu() {
    bsp_lvgl_lock(-1);
    if (s_screen) lv_scr_load(s_screen);
    dispose_apps_ui();
    if (s_screen) refresh_ui();
    bsp_lvgl_unlock();
}

void settings_init() {
    // 启动配置已由 settings_bootstrap 恢复；这里不创建 UI，保持惰性加载。
}

void settings_start() {
    bsp_lvgl_lock(-1);
    s_reset_pending = false;
    s_volume_editing = false;
    if (!s_screen) create_ui();
    refresh_ui();
    lv_scr_load(s_screen);
    if (!s_battery_timer) s_battery_timer = lv_timer_create([](lv_timer_t *) {
        if (s_screen && app_registry_screen_is_on()) {
            ui_pixel_battery_set(&s_battery, bsp_battery_soc());
            if (s_apps_screen) {
                ui_pixel_battery_set(&s_apps_battery, bsp_battery_soc());
                refresh_apps_ui();
            }
            ui_pixel_label_set_text(s_values[kVoiceRow], s_voice_tap ? PASSPORT_TR("点按切换", "點按切換") : PASSPORT_TR("按住说话", "按住說話"));
        }
    }, 5000, nullptr);
    bsp_lvgl_unlock();
}

void settings_stop() {
    wifi_picker_close();
    network_diagnostics_close();
    if (s_volume_editing) {
        s_volume_editing = false;
        if (s_selected == 0) save_all();
    }
    bsp_lvgl_lock(-1);
    if (s_battery_timer) {lv_timer_delete(s_battery_timer);s_battery_timer = nullptr;}
    if (s_apps_screen) dispose_apps_ui();
    if (s_screen) {
        lv_obj_delete(s_screen);
        s_screen = nullptr;
        for (size_t i = 0; i < kRowCount; ++i) {
            s_rows[i] = nullptr;
            s_names[i] = nullptr;
            s_values[i] = nullptr;
        }
        s_scroll = s_help = s_hint = s_confirm = nullptr;
        s_wifi_bars[0] = s_wifi_bars[1] = s_wifi_bars[2] = nullptr;
    }
    bsp_lvgl_unlock();
}

void settings_on_key(uint8_t btn, app_btn_event_t event, uint16_t) {
    if (wifi_picker_active()) {
        wifi_picker_key(btn, event);
        if (!wifi_picker_active()) settings_start();
        return;
    }
    if (network_diagnostics_active()) {
        if (btn == BSP_BTN_OK && event == BTN_EVT_CLICK) { network_diagnostics_close(); settings_start(); }
        return;
    }
    if (s_apps_open) {
        if (event != BTN_EVT_CLICK || !s_app_count) return;
        if (btn == BSP_BTN_UP) {
            s_apps_selected = (s_apps_selected + s_app_count - 1) % s_app_count;
        } else if (btn == BSP_BTN_DOWN) {
            s_apps_selected = (s_apps_selected + 1) % s_app_count;
        } else if (btn == BSP_BTN_OK) {
            const passport_app_id_t id = s_app_ids[s_apps_selected];
            if (app_registry_set_enabled(id, !app_registry_enabled(id))) {
                bsp_lvgl_lock(-1);
                ui_pixel_label_set_text(s_apps_help, PASSPORT_TR("保存失败，请重试", "儲存失敗，請重試"));
                bsp_lvgl_unlock();
                return;
            }
        } else {
            return;
        }
        bsp_lvgl_lock(-1);
        refresh_apps_ui();
        ui_pixel_focus_feedback(s_apps_rows[s_apps_selected]);
        bsp_lvgl_unlock();
        return;
    }
    if (s_selected == 1 && btn == BSP_BTN_DOWN && event == BTN_EVT_LONG) {
        if (bsp_battery_soc() >= 0 && bsp_battery_soc() < 10) return;
        s_outdoor_restore = s_brightness;
        s_outdoor_until_us = esp_timer_get_time() + 120000000;
        bsp_display_set_master_brightness(100);
        return;
    }
    if (event != BTN_EVT_CLICK) return;
    bool rebuild = false;
    if (s_volume_editing && (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN)) {
        if (s_selected == kPomodoroRow || s_selected == kReminderRow) {
            const bool reminder = s_selected == kReminderRow;
            const int step = btn == BSP_BTN_UP ? kVolumeStep : -kVolumeStep;
            const auto level = std::clamp(settings_get_alert_volume(reminder) + step, 0, 100);
            settings_save_alert_volume(reminder, static_cast<uint8_t>(level));
        } else {
            const int step = btn == BSP_BTN_UP ? kVolumeStep : -kVolumeStep;
            s_volume = std::clamp(s_volume + step, 0, 100);
            apply_settings(); // audible at once; saved when editing ends
        }
    } else if (s_volume_editing && btn == BSP_BTN_OK) {
        s_volume_editing = false;
        if (s_selected == 0) save_all();
    } else if (btn == BSP_BTN_UP) {
        s_reset_pending = false;
        s_selected = (s_selected + kRowCount - 1) % kRowCount;
    } else if (btn == BSP_BTN_DOWN) {
        s_reset_pending = false;
        s_selected = (s_selected + 1) % kRowCount;
    } else if (btn == BSP_BTN_OK) {
        switch (s_selected) {
            case 0:
            case kPomodoroRow:
            case kReminderRow:
                s_volume_editing = true;
                bsp_lvgl_lock(-1);
                refresh_ui();
                bsp_lvgl_unlock();
                return;
            case 1: s_brightness = next_value(kBrightness, s_brightness); break;
            case 2: s_timeout = next_value(kTimeouts, s_timeout); break;
            case 3:
                s_theme = static_cast<ui_theme_t>((static_cast<unsigned>(s_theme) + 1) % UI_THEME_COUNT);
                rebuild = true;
                break;
            case 4:
                ui_sfx_set_enabled(!ui_sfx_enabled());
                break;
            case 5:
                app_registry_switch_to(APP_ID_WIFI);
                return;
            case 6:
                settings_stop();
                if (!wifi_picker_open()) settings_start();
                return;
            case 7:
                settings_stop(); network_diagnostics_open(); return;
            case kVoiceRow:
                settings_save_voice_tap(!settings_get_voice_tap());
                bsp_lvgl_lock(-1);
                refresh_ui();
                bsp_lvgl_unlock();
                return;
            case kAppsRow:
                open_apps_menu();
                return;
            case kResetRow:
                if (!s_reset_pending) {
                    s_reset_pending = true;
                    bsp_lvgl_lock(-1);
                    refresh_ui();
                    bsp_lvgl_unlock();
                    return;
                }
                s_reset_pending = false;
                if (!app_registry_reset_toggles()) {
                    bsp_lvgl_lock(-1);
                    refresh_ui();
                    ui_pixel_label_set_text(s_help, PASSPORT_TR("保存失败，请重试", "儲存失敗，請重試"));
                    bsp_lvgl_unlock();
                    return;
                }
                settings_save_alert_volume(false, UI_SFX_ALARM_VOLUME);
                settings_save_alert_volume(true, UI_SFX_ALARM_VOLUME);
                s_volume = 80;
                s_brightness = 80;
                s_timeout = 60;
                s_theme = UI_THEME_CLASSIC;
                ui_sfx_set_enabled(true);
                settings_save_voice_tap(false);
                if (!companion_auth::clear_all() && !companion_auth::clear_all()) {
                    ESP_LOGE("settings", "Factory reset: companion pairings not erased from NVS");
                }
                rebuild = true;
                break;
        }
        apply_settings();
        save_all();
    } else {
        return;
    }

    bsp_lvgl_lock(-1);
    if (rebuild) {
        // Load the replacement before deleting the currently active screen.
        lv_obj_t *old_screen = s_screen;
        s_screen = nullptr;
        for (size_t i = 0; i < kRowCount; ++i) {
            s_rows[i] = nullptr;
            s_names[i] = nullptr;
            s_values[i] = nullptr;
        }
        s_scroll = s_help = s_hint = s_confirm = nullptr;
        s_wifi_bars[0] = s_wifi_bars[1] = s_wifi_bars[2] = nullptr;
        create_ui();
        lv_scr_load(s_screen);
        lv_obj_delete(old_screen);
    } else {
        refresh_ui();
        ui_pixel_focus_feedback(s_rows[s_selected]);
    }
    bsp_lvgl_unlock();
}

}  // namespace

void settings_tick(void) {
    const int64_t dirty = s_volume_dirty_us.load();
    if (dirty && esp_timer_get_time() - dirty >= kVolumeSaveDelayUs) settings_flush_pending();
    const int64_t until = s_outdoor_until_us.load();
    if (until && esp_timer_get_time() >= until) {
        s_outdoor_until_us = 0;
        bsp_display_set_master_brightness(battery_brightness(bsp_battery_soc(), s_outdoor_restore.load()));
    }
}

void settings_bootstrap(void) {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) == ESP_OK) {
        nvs_get_u8(handle, "volume", &s_volume);
        for (unsigned i = 0; i < 2; ++i) {
            uint8_t level = 0;
            s_alert_volumes[i] = nvs_get_u8(handle, i ? "reminder_vol" : "pomodoro_vol", &level) == ESP_OK && level <= 100
                ? level : UI_SFX_ALARM_VOLUME;
        }
        nvs_get_u8(handle, "brightness", &s_brightness);
        nvs_get_u16(handle, "timeout", &s_timeout);
        uint8_t theme = static_cast<uint8_t>(UI_THEME_CLASSIC);
        uint8_t tap = 0;
        s_voice_tap = nvs_get_u8(handle, "voice_tap", &tap) == ESP_OK && tap == 1;
        uint8_t key_sound = 1;
        if (nvs_get_u8(handle, "key_sound", &key_sound) == ESP_OK)
            ui_sfx_set_enabled(key_sound != 0);
        if (nvs_get_u8(handle, "theme", &theme) == ESP_OK && theme < UI_THEME_COUNT) {
            s_theme = static_cast<ui_theme_t>(theme);
        }
        nvs_close(handle);
    }
    if (s_volume > 100) s_volume = 80;
    if (s_brightness < 10 || s_brightness > 100) s_brightness = 80;
    s_timeout = validated(kTimeouts, s_timeout, static_cast<uint16_t>(60));
    ui_theme_set(s_theme);
    apply_settings();
    ESP_LOGI(kTag, "Loaded volume=%u brightness=%u timeout=%u theme=%s",
             static_cast<unsigned>(s_volume), static_cast<unsigned>(s_brightness),
             static_cast<unsigned>(s_timeout), ui_theme_name(s_theme));
}

namespace {
bool save_percent(const char *key, uint8_t percent) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, key, percent);
        if (result == ESP_OK) result = nvs_commit(handle);
        nvs_close(handle);
    }
    if (result != ESP_OK) ESP_LOGW(kTag, "Failed to save %s: %s", key, esp_err_to_name(result));
    return result == ESP_OK;
}
bool save_u16(const char *key, uint16_t value) {
    nvs_handle_t handle;
    esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u16(handle, key, value);
        if (result == ESP_OK) result = nvs_commit(handle);
        nvs_close(handle);
    }
    if (result != ESP_OK) ESP_LOGW(kTag, "Failed to save %s: %s", key, esp_err_to_name(result));
    return result == ESP_OK;
}
}
uint8_t settings_get_volume(void) { return s_volume; }
uint8_t settings_get_brightness(void) { return s_brightness; }
uint16_t settings_get_timeout(void) { return s_timeout; }
ui_theme_t settings_get_theme(void) { return s_theme; }
bool settings_get_key_sound(void) { return ui_sfx_enabled(); }
uint8_t settings_get_alert_volume(bool reminder) { return s_alert_volumes[reminder].load(); }
bool settings_save_alert_volume(bool reminder, uint8_t percent) {
    if (percent > 100 || !save_percent(reminder ? "reminder_vol" : "pomodoro_vol", percent)) return false;
    s_alert_volumes[reminder] = percent;
    return true;
}
bool settings_save_volume(uint8_t percent) {
    if (percent > 100 || !save_percent("volume", percent)) return false;
    s_volume_dirty_us = 0;
    s_volume = percent;
    bsp_audio_set_master_volume(percent);
    return true;
}
bool settings_save_brightness(uint8_t percent) {
    if (percent < 10 || percent > 100 || !save_percent("brightness", percent)) return false;
    s_brightness = percent;
    s_outdoor_until_us = 0;
    s_outdoor_restore = percent;
    bsp_display_set_master_brightness(battery_brightness(bsp_battery_soc(), percent));
    return true;
}
bool settings_save_theme(ui_theme_t theme) {
    if (theme >= UI_THEME_COUNT || !save_percent("theme", static_cast<uint8_t>(theme))) return false;
    s_theme = theme;
    ui_theme_set(theme);
    return true;
}
bool settings_save_timeout(uint16_t seconds) {
    if (validated(kTimeouts, seconds, static_cast<uint16_t>(0xFFFF)) == 0xFFFF) return false;
    if (!save_u16("timeout", seconds)) return false;
    s_timeout = seconds;
    app_registry_set_screen_timeout(seconds);
    return true;
}
bool settings_get_voice_tap(void) { return s_voice_tap.load(); }
bool settings_save_voice_tap(bool tap) {
    if (s_voice_tap == tap) return true;
    if (!save_percent("voice_tap", tap ? 1 : 0)) return false;
    s_voice_tap = tap;
    return true;
}
bool settings_save_key_sound(bool enabled) {
    if (!save_percent("key_sound", enabled ? 1 : 0)) return false;
    ui_sfx_set_enabled(enabled);
    return true;
}
void settings_set_volume(uint8_t percent) {
    percent = std::min<uint8_t>(percent, 100);
    if (s_volume == percent) return;
    s_volume = percent;
    bsp_audio_set_master_volume(percent);
    s_volume_dirty_us = std::max<int64_t>(esp_timer_get_time(), 1);
}

void settings_flush_pending(void) {
    if (!s_volume_dirty_us.exchange(0)) return;
    save_percent("volume", s_volume);  // logs a failure; the applied volume stays
}

// Long-press OK leaves one layer at a time; only the plain list exits Settings,
// so a Wi-Fi password being typed is not thrown away with the whole app.
bool settings_on_back() {
    if (s_apps_open) { close_apps_menu(); return true; }
    if (wifi_picker_active()) {
        wifi_picker_back();
        if (!wifi_picker_active()) settings_start();
        return true;
    }
    if (network_diagnostics_active()) {
        network_diagnostics_close();
        settings_start();
        return true;
    }
    if (!s_volume_editing && !s_reset_pending) return false;
    if (s_volume_editing) {
        s_volume_editing = false;
        if (s_selected == 0) save_all();
    }
    s_reset_pending = false;
    bsp_lvgl_lock(-1);
    refresh_ui();
    bsp_lvgl_unlock();
    return true;
}

const passport_app_t g_settings_app = {
    .id = APP_ID_SETTINGS,
    .name = PASSPORT_TR("设置", "設定"),
    .en_name = "SETTINGS",
    .desc = PASSPORT_TR("音量、亮度与主题\n调整设备使用习惯", "音量、亮度與主題\n調整裝置使用習慣"),
    .tag = "DEVICE",
    .theme_color = 0x181B1C,
    .init = settings_init,
    .start = settings_start,
    .stop = settings_stop,
    .on_key = settings_on_key,
    .prepare_stop = []() { return !wifi_picker_busy(); },
    .on_back = settings_on_back,
    .key = "settings", .in_launcher = true, .openable = true, .allow_toast = true,
};
