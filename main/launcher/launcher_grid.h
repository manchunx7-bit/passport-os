#pragma once
// 3x3 application grid of the soft themes (日光 / 静夜). One object draws every
// cell, so nine apps cost no more heap than the single card of the other themes.
#include "launcher/app_registry.h"
#include "ui/pixel_scene.h"
#include "ui/ui_soft.h"
#include "ui_pixel.h"
#include "app_fonts.h"
#include "app_locale.h"
#include <initializer_list>

namespace launcher_grid {

constexpr int kColumns = 3, kRows = 3;
constexpr size_t kPageSize = kColumns * kRows;
constexpr int kLeft = 12, kTop = 30, kCellW = 72, kCellH = 86;
constexpr int kTile = 50, kTileX = 11, kTileY = 6, kNameY = 60;
constexpr int kDotsY = 291;

struct Look {
    passport_app_id_t id;
    const char *icon;      // Phosphor Fill, UTF-8
    uint32_t from, to;     // tile gradient, top to bottom
    const char *name;      // fits one 72 px cell; the top bar shows the full name
};
constexpr Look kLooks[] = {
    {APP_ID_XIAOZHI, "\uE762", 0x5FD9C0, 0x25A98F, "小智"},
    {APP_ID_RADIO, "\uE77E", 0xFFB36B, 0xF5803E, PASSPORT_TR("收音机", "收音機")},
    {APP_ID_NETEASE, "\uE340", 0xFF8C8C, 0xE5484D, PASSPORT_TR("网易云", "網易雲")},
    {APP_ID_QQ_MUSIC, "\uE2A6", 0x7FD97A, 0x3BAA4E, PASSPORT_TR("QQ音乐", "QQ音樂")},
    {APP_ID_PODCAST, "\uE0F2", 0xC79BF5, 0x8F63DD, PASSPORT_TR("播客", "Podcast")},
    {APP_ID_AUDIOBOOK, "\uE0E6", 0xF7C95C, 0xE79E2B, PASSPORT_TR("听书", "聽書")},
    {APP_ID_PHONE_LISTEN, "\uE1E4", 0x7DD3FC, 0x0E93D6, PASSPORT_TR("耳机播放", "耳機播放")},
    {APP_ID_VOICE, "\uE326", 0x73B7FF, 0x2F7DF0, PASSPORT_TR("语音", "語音")},
    {APP_ID_MUSE, "\uE16C", 0xF79BD0, 0xDB5CA5, "Muse"},
    {APP_ID_POMODORO, "\uE492", 0xFF9C85, 0xEE5F47, PASSPORT_TR("番茄钟", "番茄鐘")},
    {APP_ID_STOPWATCH, "\uE2B8", 0x6FD3E8, 0x2A9DBD, PASSPORT_TR("秒表", "碼錶")},
    {APP_ID_REMINDERS, "\uE0CE", 0x8DA2FF, 0x5566E8, "提醒"},
    {APP_ID_LISTS, "\uEADC", 0x8FD0A8, 0x4A9C74, PASSPORT_TR("清单", "清單")},
    {APP_ID_TETRIS, "\uE596", 0xA6A0FF, 0x6B5CE0, PASSPORT_TR("方块", "方塊")},
    {APP_ID_GAME, "\uE74A", 0xE8BE93, 0xB97F4C, "狗叫"},
    {APP_ID_SOUND_JUMP, "\uE802", 0xFFA6B5, 0xE8607A, PASSPORT_TR("声音跳", "聲音跳")},
    {APP_ID_SETTINGS, "\uE272", 0xAAB4CC, 0x6C7896, PASSPORT_TR("设置", "設定")},
};

inline const Look &look(const passport_app_t *app) {
    for (const Look &l : kLooks) if (l.id == app->id) return l;
    // New plugins without an entry still get a readable tile.
    static Look other{APP_ID_COUNT, "\uE464", 0xAAB4CC, 0x6C7896, ""};
    other.name = app->name ? app->name : "";
    return other;
}

inline lv_obj_t *s_grid = nullptr, *s_title = nullptr;
inline size_t s_shown = 0, s_count = 0;
inline int s_press = 0;  // the pressed tile shrinks by this many pixels per side

inline void cell_area(size_t index, lv_area_t *out) {
    const int slot = static_cast<int>(index % kPageSize);
    out->x1 = kLeft + slot % kColumns * kCellW;
    out->y1 = kTop + slot / kColumns * kCellH;
    out->x2 = out->x1 + kCellW - 1;
    out->y2 = out->y1 + kCellH - 1;
}

inline void draw(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    lv_layer_t *layer = ink.layer;
    const size_t first = s_shown / kPageSize * kPageSize;
    lv_draw_rect_dsc_t rect;
    lv_draw_label_dsc_t text;
    for (size_t i = first; i < s_count && i < first + kPageSize; ++i) {
        lv_area_t cell;
        cell_area(i, &cell);
        if (!ink.visible(cell)) continue;
        const passport_app_t *app = app_registry_get_by_index(i);
        if (!app) continue;
        const Look &l = look(app);
        const bool on = i == s_shown;
        if (on) {
            lv_draw_rect_dsc_init(&rect);
            rect.bg_color = lv_color_hex(ui_soft_select_color());
            rect.bg_opa = ui_soft_select_opa();
            rect.radius = 20;
            lv_draw_rect(layer, &rect, &cell);
        }
        const int inset = on ? s_press : 0;
        const lv_area_t tile{cell.x1 + kTileX + inset, cell.y1 + kTileY + inset,
                             cell.x1 + kTileX + kTile - 1 - inset, cell.y1 + kTileY + kTile - 1 - inset};
        if (ink.visible(tile)) {
            lv_draw_rect_dsc_init(&rect);
            rect.bg_opa = LV_OPA_COVER;
            rect.radius = 15;
            rect.bg_color = lv_color_hex(l.from);
            rect.bg_grad.dir = LV_GRAD_DIR_VER;
            rect.bg_grad.stops_count = 2;
            rect.bg_grad.stops[0] = {lv_color_hex(l.from), LV_OPA_COVER, 0};
            rect.bg_grad.stops[1] = {lv_color_hex(l.to), LV_OPA_COVER, 255};
            lv_draw_rect(layer, &rect, &tile);
            lv_draw_label_dsc_init(&text);
            text.font = &ui_soft_icons;
            text.color = lv_color_white();
            text.align = LV_TEXT_ALIGN_CENTER;
            text.text = l.icon;
            const int h = lv_font_get_line_height(&ui_soft_icons);
            const int y = cell.y1 + kTileY + (kTile - h) / 2;
            const lv_area_t glyph{tile.x1, y, tile.x2, y + h - 1};
            lv_draw_label(layer, &text, &glyph);
        }
        const lv_area_t name{cell.x1 - 4, cell.y1 + kNameY, cell.x2 + 4, cell.y1 + kNameY + 20};
        if (ink.visible(name)) {
            lv_draw_label_dsc_init(&text);
            text.font = &buddy_font_16;
            text.color = lv_color_hex(on ? UI_TEXT : UI_TEXT_DIM);
            text.align = LV_TEXT_ALIGN_CENTER;
            text.text = l.name;
            lv_draw_label(layer, &text, &name);
        }
    }
    const int pages = static_cast<int>((s_count + kPageSize - 1) / kPageSize);
    const int page = static_cast<int>(s_shown / kPageSize);
    int x = (240 - (pages * 10 + 4)) / 2;
    for (int p = 0; pages > 1 && p < pages; ++p) {
        const int w = p == page ? 14 : 6;
        ink.rbox(x, kDotsY, w - 2, 4, p == page ? UI_TEXT : UI_TEXT_DIM, 2);
        x += w + 4;
    }
}

inline void create(lv_obj_t *screen) {
    s_title = ui_pixel_label(screen, "", &buddy_font_16, UI_TEXT);
    ui_pixel_status_text_align(s_title, 42, 112, LV_TEXT_ALIGN_CENTER);
    s_grid = lv_obj_create(screen);
    lv_obj_remove_style_all(s_grid);
    lv_obj_remove_flag(s_grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_grid, 240, 320);
    lv_obj_add_event_cb(s_grid, draw, LV_EVENT_DRAW_MAIN, nullptr);
    s_count = 0;
    s_press = 0;
}

inline void destroyed() { s_grid = s_title = nullptr; }

// Repaint only the two cells that changed, or the page when it turns.
inline void show(size_t index, const char *full_name) {
    const size_t count = app_registry_get_count();
    if (count != s_count || index / kPageSize != s_shown / kPageSize) {
        lv_obj_invalidate(s_grid);
    } else if (index != s_shown) {
        for (size_t i : {s_shown, index}) {
            lv_area_t cell;
            cell_area(i, &cell);
            lv_obj_invalidate_area(s_grid, &cell);
        }
    }
    s_count = count;
    s_shown = index;
    ui_pixel_label_set_text(s_title, full_name);
}

inline void press_step(void *grid, int32_t value) {
    if (value == s_press) return;
    s_press = value;
    lv_area_t cell;
    cell_area(s_shown, &cell);
    lv_obj_invalidate_area(static_cast<lv_obj_t *>(grid), &cell);
}

inline void press() {
    lv_anim_delete(s_grid, press_step);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_grid);
    lv_anim_set_exec_cb(&a, press_step);
    lv_anim_set_values(&a, 3, 0);
    lv_anim_set_duration(&a, 140);
    lv_anim_start(&a);
}

}  // namespace launcher_grid
