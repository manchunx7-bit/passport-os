// 设置 → 功能选择:设备本地的功能可见性开关。
// 隐藏只移除菜单入口,应用数据与设置都保留;首页/设置/配网入口不可隐藏。
#include "launcher/feature_picker.h"

#include "launcher/app_registry.h"
#include "apps/podcast/media_visuals.h"
#include "bsp_battery.h"
#include "bsp_display.h"
#include "ui/pixel_scene.h"
#include "ui_pixel.h"
#include "app_fonts.h"
#include "wifi_manager.h"
#include "esp_log.h"
#include "lvgl.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

constexpr char kTag[] = "features";
constexpr size_t kVisibleRows = 7;
constexpr int kRowX = 12;
constexpr int kRowY = 38;
constexpr int kRowH = 27;
constexpr int kRowPitch = 29;
constexpr size_t kMaxRows = 24;

// 游戏类的成员。总开关一次改这一组,单个游戏仍可单独设置。
constexpr passport_app_id_t kGames[] = {APP_ID_TETRIS, APP_ID_GAME, APP_ID_SOUND_JUMP};

enum class RowKind { MASTER, APP, RESET };

struct Row {
    RowKind kind;
    passport_app_id_t id;
};

Row s_rows[kMaxRows];
size_t s_row_count = 0;
size_t s_selected = 0;
size_t s_first = 0;

lv_obj_t *s_screen = nullptr;
lv_obj_t *s_row_objs[kMaxRows];
lv_obj_t *s_names[kMaxRows];
lv_obj_t *s_values[kMaxRows];
lv_obj_t *s_scroll = nullptr;
lv_obj_t *s_help = nullptr;
lv_obj_t *s_hint = nullptr;
lv_obj_t *s_wifi[3] = {nullptr, nullptr, nullptr};
ui_pixel_battery_t s_battery{};

bool hidden(passport_app_id_t id) {
    return (app_registry_disabled_mask() & (1u << static_cast<unsigned>(id))) != 0;
}

size_t games_total() { return sizeof(kGames) / sizeof(kGames[0]); }

size_t games_hidden() {
    size_t count = 0;
    for (passport_app_id_t game : kGames) {
        if (hidden(game)) ++count;
    }
    return count;
}

size_t visible_count() {
    return app_registry_manageable_count() - __builtin_popcount(
        app_registry_disabled_mask() & app_registry_manageable_mask());
}

void build_rows() {
    s_row_count = 0;
    s_rows[s_row_count++] = {RowKind::MASTER, APP_ID_COUNT};
    for (size_t i = 0; i < app_registry_manageable_count() && s_row_count < kMaxRows - 1; ++i) {
        const passport_app_t *app = app_registry_manageable_at(i);
        if (app) s_rows[s_row_count++] = {RowKind::APP, app->id};
    }
    s_rows[s_row_count++] = {RowKind::RESET, APP_ID_COUNT};
}

void draw_scroll(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_scrollbar(ink, 201, static_cast<unsigned>(s_first),
                                  static_cast<unsigned>(kVisibleRows),
                                  static_cast<unsigned>(s_row_count), UI_ACCENT);
}

const char *row_name(size_t index) {
    const Row &row = s_rows[index];
    if (row.kind == RowKind::MASTER) return "游戏类";
    if (row.kind == RowKind::RESET) return "恢复默认";
    const passport_app_t *app = app_registry_get_by_id(row.id);
    return (app && app->name) ? app->name : "";
}

void format_value(size_t index, char *out, size_t size) {
    const Row &row = s_rows[index];
    if (row.kind == RowKind::MASTER) {
        const size_t off = games_hidden();
        std::snprintf(out, size, "%s", off == 0 ? "全部显示"
                                     : off == games_total() ? "全部隐藏" : "部分隐藏");
    } else if (row.kind == RowKind::RESET) {
        std::snprintf(out, size, "全部显示");
    } else {
        std::snprintf(out, size, "%s", hidden(row.id) ? "隐藏" : "显示");
    }
}

void refresh_rows() {
    if (!s_screen) return;
    const size_t first = s_selected < kVisibleRows ? 0 : s_selected + 1 - kVisibleRows;
    s_first = first;
    char value[16];
    for (size_t i = 0; i < s_row_count; ++i) {
        const bool selected = i == s_selected;
        const bool visible = i >= first && i < first + kVisibleRows;
        lv_obj_set_flag(s_row_objs[i], LV_OBJ_FLAG_HIDDEN, !visible);
        if (visible) lv_obj_set_y(s_row_objs[i], kRowY + static_cast<int>(i - first) * kRowPitch);
        ui_pixel_bg_color(s_row_objs[i], selected ? UI_ACCENT : UI_BG);
        const bool off = s_rows[i].kind == RowKind::APP && hidden(s_rows[i].id);
        ui_pixel_text_color(s_names[i], selected ? UI_ON_ACCENT : (off ? UI_TEXT_DIM : UI_TEXT));
        format_value(i, value, sizeof(value));
        ui_pixel_label_set_text(s_values[i], value);
        ui_pixel_text_color(s_values[i], selected ? UI_ON_ACCENT
                                        : off ? UI_DANGER : UI_TEXT_DIM);
    }
    if (s_scroll) lv_obj_invalidate(s_scroll);
    const Row &row = s_rows[s_selected];
    ui_pixel_label_set_text(s_help, row.kind == RowKind::MASTER ? "一次隐藏或恢复全部游戏"
                                    : row.kind == RowKind::RESET ? "重新显示全部可选功能"
                                    : "隐藏后从菜单移除，数据保留");
}

void create_ui() {
    s_screen = lv_obj_create(nullptr);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    ui_pixel_background(s_screen);

    lv_obj_t *top = ui_pixel_top_bar(s_screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, s_wifi);
    lv_obj_t *title = ui_pixel_label(top, "功能选择", &buddy_font_16, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
    s_battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());

    const bool studio = ui_theme_is_studio();
    for (size_t i = 0; i < s_row_count; ++i) {
        s_row_objs[i] = lv_obj_create(s_screen);
        lv_obj_set_size(s_row_objs[i], 212, kRowH);
        lv_obj_set_pos(s_row_objs[i], kRowX, kRowY);
        lv_obj_set_style_radius(s_row_objs[i], studio ? 6 : 0, 0);
        lv_obj_set_style_bg_color(s_row_objs[i], lv_color_hex(UI_BG), 0);
        lv_obj_set_style_bg_opa(s_row_objs[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_row_objs[i], 0, 0);
        lv_obj_set_style_pad_hor(s_row_objs[i], 12, 0);
        lv_obj_set_style_pad_ver(s_row_objs[i], 0, 0);
        lv_obj_clear_flag(s_row_objs[i], LV_OBJ_FLAG_SCROLLABLE);

        s_names[i] = ui_pixel_label(s_row_objs[i], row_name(i), &buddy_font_16, UI_TEXT);
        lv_obj_align(s_names[i], LV_ALIGN_LEFT_MID, 0, 0);
        s_values[i] = ui_pixel_label(s_row_objs[i], "", &buddy_font_16, UI_TEXT_DIM);
        lv_obj_align(s_values[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }

    s_scroll = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_scroll);
    lv_obj_clear_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_scroll, 231, kRowY);
    lv_obj_set_size(s_scroll, 3, 201);
    lv_obj_add_event_cb(s_scroll, draw_scroll, LV_EVENT_DRAW_MAIN, nullptr);

    s_help = ui_pixel_label(s_screen, "", &buddy_font_16, UI_TEXT_DIM);
    lv_obj_set_pos(s_help, 24, 244);
    lv_obj_set_size(s_help, 192, 22);
    lv_label_set_long_mode(s_help, LV_LABEL_LONG_DOT);
    s_hint = ui_pixel_footer(s_screen, "上下选择 · 确定切换", "长按确定返回", &buddy_font_16);
}

void refresh_status() {
    if (!s_screen) return;
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    const bool connected = WifiManager::GetInstance().IsConnected();
    int bars = 0;
    uint32_t color = UI_TEXT_DIM;
    if (connected) {
        const int rssi = WifiManager::GetInstance().GetRssi();
        bars = rssi >= -60 ? 3 : (rssi >= -75 ? 2 : 1);
        color = UI_TEXT;
    }
    ui_pixel_wifi_bars_set(s_wifi, bars, color);
}

void toggle_row(size_t index) {
    const Row &row = s_rows[index];
    if (row.kind == RowKind::RESET) {
        app_registry_restore_all_features();
        return;
    }
    if (row.kind == RowKind::MASTER) {
        // 只要还有游戏显示就整体隐藏,全隐藏后按一次整体恢复。
        const bool hide = games_hidden() != games_total();
        for (passport_app_id_t game : kGames) {
            if (hide && visible_count() <= 1 && !hidden(game)) continue;
            app_registry_set_enabled(game, !hide);
        }
        return;
    }
    const bool show = hidden(row.id);
    // 菜单至少要留一张卡,否则启动器会停在空轮播上。
    if (!show && visible_count() <= 1) return;
    app_registry_set_enabled(row.id, show);
}

void destroy_ui() {
    if (!s_screen) return;
    lv_obj_delete(s_screen);
    s_screen = nullptr;
    s_scroll = s_help = s_hint = nullptr;
    s_battery = {};
    for (size_t i = 0; i < kMaxRows; ++i) {
        s_row_objs[i] = nullptr;
        s_names[i] = nullptr;
        s_values[i] = nullptr;
    }
    s_wifi[0] = s_wifi[1] = s_wifi[2] = nullptr;
}

}  // namespace

bool feature_picker_open() {
    if (s_screen) return true;
    build_rows();
    s_selected = 0;
    s_first = 0;
    bsp_lvgl_lock(-1);
    create_ui();
    refresh_rows();
    refresh_status();
    lv_scr_load(s_screen);
    bsp_lvgl_unlock();
    ESP_LOGI(kTag, "Feature picker opened with %u rows", static_cast<unsigned>(s_row_count));
    return true;
}

bool feature_picker_active() { return s_screen != nullptr; }

void feature_picker_close() {
    if (!s_screen) return;
    bsp_lvgl_lock(-1);
    destroy_ui();
    bsp_lvgl_unlock();
}

void feature_picker_key(uint8_t btn, app_btn_event_t event) {
    if (!s_screen || s_row_count == 0) return;
    if (btn == BSP_BTN_OK && event == BTN_EVT_LONG) {
        feature_picker_close();
        return;
    }
    if (event != BTN_EVT_CLICK) return;

    if (btn == BSP_BTN_UP) {
        s_selected = (s_selected + s_row_count - 1) % s_row_count;
    } else if (btn == BSP_BTN_DOWN) {
        s_selected = (s_selected + 1) % s_row_count;
    } else if (btn == BSP_BTN_OK) {
        const size_t before = app_registry_disabled_mask();
        toggle_row(s_selected);
        ESP_LOGI(kTag, "Row %u toggled: mask %08x -> %08x", static_cast<unsigned>(s_selected),
                 static_cast<unsigned>(before),
                 static_cast<unsigned>(app_registry_disabled_mask()));
    } else {
        return;
    }

    bsp_lvgl_lock(-1);
    refresh_rows();
    refresh_status();
    ui_pixel_focus_feedback(s_row_objs[s_selected]);
    bsp_lvgl_unlock();
}
