#include "list_service.h"
#include "apps/app_base.h"
#include "apps/podcast/media_visuals.h"
#include "launcher/app_registry.h"
#include "bsp_display.h"
#include "bsp_battery.h"
#include "app_fonts.h"
#include "ui_pixel.h"
#include "ui/pixel_scene.h"
#include "ui/status_wifi.h"
#include <algorithm>
#include <cstdio>
#include <new>
#include "app_locale.h"

namespace lists {
namespace {

constexpr size_t kCardSlots = 3;

struct View {
    Summary lists[kLists]{};
    List current{};
    size_t count = 0, selected = 0;
    uint32_t list_id = 0, item_id = 0, revision = UINT32_MAX;
    // 待确认删除的清单 id:下键长按设置,再按确定才真正删除,上键取消。
    uint32_t confirm_delete = 0;
    // 同上,但针对清单内的单条事项(条目列表里下键长按)。
    uint32_t confirm_delete_item = 0;
    bool deleting = false;
};

View *view = nullptr;
lv_obj_t *screen = nullptr, *heading = nullptr, *counter = nullptr, *progress_bar = nullptr;
lv_obj_t *cards[kCardSlots]{}, *card_titles[kCardSlots]{}, *card_metas[kCardSlots]{}, *card_item_texts[kCardSlots]{};
lv_obj_t *list_scroll = nullptr;
lv_obj_t *detail_card = nullptr, *detail_status = nullptr, *detail_body = nullptr;
lv_obj_t *empty_card = nullptr, *empty_title = nullptr, *empty_prompt = nullptr, *empty_example = nullptr, *empty_note = nullptr;
lv_obj_t *footer_primary = nullptr, *footer_secondary = nullptr;
lv_timer_t *timer = nullptr;
ui_pixel_battery_t battery{};
lv_obj_t *wifi_bars[3]{};
const char *message = nullptr;

bool card_active[kCardSlots]{};
bool card_is_item[kCardSlots]{};
bool card_done[kCardSlots]{};
unsigned card_done_cnt[kCardSlots]{};
unsigned card_total_cnt[kCardSlots]{};
unsigned bar_done = 0, bar_total = 0;
unsigned scroll_first = 0, scroll_visible = 0, scroll_total = 0;

void set_visible(lv_obj_t *obj, bool visible) {
    if (!obj) return;
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

void set_border_color(lv_obj_t *obj, uint32_t hex) {
    if (!obj) return;
    const lv_color_t next = lv_color_hex(hex);
    if (!lv_color_eq(lv_obj_get_style_border_color(obj, LV_PART_MAIN), next)) {
        lv_obj_set_style_border_color(obj, next, 0);
    }
}

lv_obj_t *make_label(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                     uint32_t color, const lv_font_t *font = &buddy_font_16,
                     lv_text_align_t align = LV_TEXT_ALIGN_LEFT,
                     lv_label_long_mode_t mode = LV_LABEL_LONG_DOT) {
    auto *o = ui_pixel_label(parent, text, font, color);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_label_set_long_mode(o, mode);
    lv_obj_set_style_text_align(o, align, 0);
    return o;
}

lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h, int radius) {
    auto *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(UI_SURFACE), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(UI_BORDER), 0);
    if (radius > 0) lv_obj_set_style_radius(c, radius, 0);
    return c;
}

void draw_progress(lv_event_t *event) {
    if (!bar_total) return;
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    const int rad = studio ? 2 : 0;
    ink.rbox(0, 0, 212, 4, UI_BORDER, rad);
    if (bar_done > 0) {
        const unsigned clamped = std::min(bar_done, bar_total);
        const int fill_w = std::max(4, static_cast<int>(212u * clamped / bar_total));
        ink.rbox(0, 0, fill_w, 4, studio ? UI_SUCCESS : UI_ACCENT, rad);
    }
}

void draw_card_deco(lv_event_t *event) {
    const auto idx = static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (idx >= kCardSlots) return;
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    const uint32_t bar_col = studio ? UI_SUCCESS : UI_ACCENT;
    if (card_active[idx]) media_visuals::draw_active_bar(ink, 58, bar_col);

    if (card_is_item[idx]) {
        const int cx = 12, cy = 23;
        if (card_done[idx]) {
            ink.rbox(cx, cy, 12, 12, bar_col, studio ? 3 : 0);
            const uint32_t tick = UI_ON_ACCENT;
            ink.box(cx + 2, cy + 6, 2, 2, tick);
            ink.box(cx + 4, cy + 8, 2, 2, tick);
            ink.box(cx + 6, cy + 6, 2, 2, tick);
            ink.box(cx + 8, cy + 4, 2, 2, tick);
        } else {
            ink.rbox(cx, cy, 12, 12, UI_BG, studio ? 3 : 0, card_active[idx] ? UI_ACCENT : UI_BORDER, 1);
        }
    } else if (card_total_cnt[idx] > 0) {
        const int mx = 132, my = 39, mw = 68;
        ink.rbox(mx, my, mw, 4, UI_BORDER, studio ? 2 : 0);
        if (card_done_cnt[idx] > 0) {
            const unsigned clamped = std::min(card_done_cnt[idx], card_total_cnt[idx]);
            const int fill_w = std::max(4, static_cast<int>(unsigned(mw) * clamped / card_total_cnt[idx]));
            ink.rbox(mx, my, fill_w, 4, bar_col, studio ? 2 : 0);
        }
    }
}

void draw_list_scroll(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_scrollbar(ink, 186, scroll_first, scroll_visible, scroll_total, UI_ACCENT);
}

void draw_detail_divider(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    ink.box(12, 33, 192, 1, UI_BORDER);
}

void draw_empty_checklist(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const int x = 100, y = 18;
    const bool studio = ui_theme_is_studio();
    ink.rbox(x, y, 16, 18, UI_SURFACE_ALT, studio ? 3 : 0, UI_ACCENT, 1);
    ink.box(x + 4, y + 5, 8, 2, UI_ACCENT);
    ink.box(x + 4, y + 9, 8, 2, UI_TEXT_DIM);
    ink.box(x + 4, y + 13, 6, 2, UI_TEXT_DIM);
}

void set_footer(const char *first, const char *second) {
    if (footer_primary) ui_pixel_label_set_text(footer_primary, first);
    if (footer_secondary) ui_pixel_label_set_text(footer_secondary, second);
}

void refresh(uint32_t focus_list = 0) {
    if (!screen) return;
    for (auto *c : cards) set_visible(c, false);
    set_visible(progress_bar, false);
    set_visible(list_scroll, false);
    set_visible(detail_card, false);
    set_visible(empty_card, false);

    if (!view) {
        ui_pixel_label_set_text(heading, PASSPORT_TR("内存不足", "記憶體不足"));
        ui_pixel_text_color(heading, UI_DANGER);
        ui_pixel_label_set_text(counter, "");
        set_visible(empty_card, true);
        ui_pixel_label_set_text(empty_title, PASSPORT_TR("内存不足", "記憶體不足"));
        ui_pixel_label_set_text(empty_prompt, PASSPORT_TR("请退出后重试", "請離開後重試"));
        ui_pixel_label_set_text(empty_example, "");
        ui_pixel_label_set_text(empty_note, "");
        set_footer(PASSPORT_TR("长按确定返回", "長按確定返回"), "");
        return;
    }

    auto &v = *view;
    if (v.revision != revision()) {
        const char *error = nullptr;
        if (v.list_id) {
            if (!read(v.list_id, &v.current, &error)) {
                v.list_id = 0;
                v.item_id = 0;
                v.deleting = false;
                v.selected = 0;
                message = error;
            }
        }
        if (!v.list_id) {
            if (!catalog(v.lists, &v.count, &error)) message = error;
            else if (focus_list) {
                for (size_t i = 0; i < v.count; ++i) {
                    if (v.lists[i].id == focus_list) { v.selected = i; break; }
                }
            }
        }
        v.revision = revision();
    }
    ui_pixel_battery_set(&battery, bsp_battery_soc());
    ui_status_wifi_refresh(wifi_bars);

    const size_t count = v.list_id ? v.current.count : v.count;
    if (v.selected >= count) v.selected = count ? count - 1 : 0;
    if (v.confirm_delete) {
        bool still_there = false;
        for (unsigned i = 0; i < v.count; ++i) {
            if (v.lists[i].id == v.confirm_delete) { still_there = true; break; }
        }
        if (!still_there) v.confirm_delete = 0;
    }
    if (v.confirm_delete_item) {
        bool still_there = false;
        for (unsigned i = 0; i < v.current.count; ++i) {
            if (v.current.items[i].id == v.confirm_delete_item) { still_there = true; break; }
        }
        if (!still_there) v.confirm_delete_item = 0;
    }

    if (v.item_id) {
        Item *item = nullptr;
        for (unsigned i = 0; i < v.current.count; ++i) {
            if (v.current.items[i].id == v.item_id) item = &v.current.items[i];
        }
        if (!item) {
            v.item_id = 0;
            v.deleting = false;
        } else {
            ui_pixel_label_set_text(heading, v.current.title);
            ui_pixel_text_color(heading, UI_ACCENT);
            ui_pixel_label_set_text(counter, "");
            set_border_color(detail_card, v.deleting ? UI_DANGER : UI_BORDER);
            ui_pixel_label_set_text(detail_status, v.deleting ? PASSPORT_TR("删除这项内容？", "刪除這項內容？") : item->done ? "已完成" : "待完成");
            ui_pixel_text_color(detail_status, v.deleting ? UI_DANGER : item->done ? UI_SUCCESS : UI_ACCENT);
            ui_pixel_label_set_text(detail_body, item->text);
            set_visible(detail_card, true);
            set_footer(message ? message : v.deleting ? PASSPORT_TR("确定删除 · 上键取消", "確定刪除 · 上鍵取消") : item->done ? PASSPORT_TR("确定改为待完成 · 长按下键删除", "確定改為待完成 · 長按下鍵刪除") : PASSPORT_TR("确定标记完成 · 长按下键删除", "確定標記完成 · 長按下鍵刪除"),
                       message ? "" : PASSPORT_TR("长按确定返回", "長按確定返回"));
            return;
        }
    }

    if (!count) {
        ui_pixel_label_set_text(heading, v.list_id ? v.current.title : PASSPORT_TR("文字清单", "文字清單"));
        ui_pixel_text_color(heading, UI_ACCENT);
        ui_pixel_label_set_text(counter, "0 / 0");
        set_visible(empty_card, true);
        ui_pixel_label_set_text(empty_title, v.list_id ? PASSPORT_TR("清单还是空的", "清單還是空的") : PASSPORT_TR("还没有清单", "還沒有清單"));
        ui_pixel_label_set_text(empty_prompt, PASSPORT_TR("对小智说：", "對小智說："));
        ui_pixel_label_set_text(empty_example, PASSPORT_TR("帮我整理一份出门清单", "幫我整理一份出門清單"));
        ui_pixel_label_set_text(empty_note, PASSPORT_TR("也可以添加购物事项", "也可以新增購物事項"));
        set_footer(message ? message : PASSPORT_TR("确定打开小智", "確定開啟小智"), PASSPORT_TR("长按确定返回", "長按確定返回"));
        return;
    }

    ui_pixel_label_set_text(heading, v.list_id ? v.current.title : PASSPORT_TR("文字清单", "文字清單"));
    ui_pixel_text_color(heading, UI_ACCENT);
    char cnt_buf[24];
    if (v.confirm_delete) {
        const char *target = "这份清单";
        for (unsigned i = 0; i < v.count; ++i) {
            if (v.lists[i].id == v.confirm_delete) { target = v.lists[i].title; break; }
        }
        ui_pixel_label_set_text(heading, target);
        ui_pixel_text_color(heading, UI_DANGER);
    } else {
        ui_pixel_label_set_text(heading, v.list_id ? v.current.title : "文字清单");
        ui_pixel_text_color(heading, UI_ACCENT);
    }
    std::snprintf(cnt_buf, sizeof(cnt_buf), "%u / %u", unsigned(v.selected + 1), unsigned(count));
    ui_pixel_label_set_text(counter, cnt_buf);

    if (v.list_id) {
        unsigned done_cnt = 0;
        for (unsigned i = 0; i < v.current.count; ++i) {
            if (v.current.items[i].done) ++done_cnt;
        }
        set_visible(progress_bar, true);
        if (done_cnt != bar_done || v.current.count != bar_total) {
            bar_done = done_cnt;
            bar_total = v.current.count;
            if (progress_bar) lv_obj_invalidate(progress_bar);
        }
    }

    const unsigned first = count <= kCardSlots ? 0u
        : std::min(v.selected > 1 ? static_cast<unsigned>(v.selected) - 1 : 0u,
                   static_cast<unsigned>(count) - static_cast<unsigned>(kCardSlots));
    const unsigned visible = count > first ? std::min<unsigned>(static_cast<unsigned>(count) - first, kCardSlots) : 0u;
    const bool studio = ui_theme_is_studio();

    for (unsigned i = 0; i < visible; ++i) {
        const size_t idx = first + i;
        const bool active = idx == v.selected;
        const bool is_item = v.list_id != 0;
        const bool danger_card =
            (is_item && v.confirm_delete_item && v.current.items[idx].id == v.confirm_delete_item) ||
            (!is_item && v.confirm_delete && v.lists[idx].id == v.confirm_delete);
        set_visible(cards[i], true);
        ui_pixel_bg_color(cards[i], active ? UI_SURFACE_ALT : UI_SURFACE);
        set_border_color(cards[i], danger_card ? UI_DANGER
                                               : active ? (studio ? UI_ACCENT : UI_AMBER) : UI_BORDER);

        set_visible(card_titles[i], !is_item);
        set_visible(card_metas[i], !is_item);
        set_visible(card_item_texts[i], is_item);

        bool dirty_card = (active != card_active[i]) || (is_item != card_is_item[i]);
        card_active[i] = active;
        card_is_item[i] = is_item;

        if (is_item) {
            const auto &item = v.current.items[idx];
            const bool done = item.done != 0;
            if (done != card_done[i]) {
                card_done[i] = done;
                dirty_card = true;
                // 完成态用删除线(而不是加符号):文字原样保留,一眼能看出哪几项已完成。
                lv_obj_set_style_text_decor(card_item_texts[i],
                                            done ? LV_TEXT_DECOR_STRIKETHROUGH : LV_TEXT_DECOR_NONE, 0);
            }
            ui_pixel_label_set_text(card_item_texts[i], item.text);
            const bool dropping = v.confirm_delete_item && item.id == v.confirm_delete_item;
            ui_pixel_text_color(card_item_texts[i],
                                dropping ? UI_DANGER : done ? UI_TEXT_DIM : (active ? UI_TEXT : UI_TEXT_DIM));
        } else {
            const auto &s = v.lists[idx];
            if (s.done != card_done_cnt[i] || s.count != card_total_cnt[i]) {
                card_done_cnt[i] = s.done;
                card_total_cnt[i] = s.count;
                dirty_card = true;
            }
            ui_pixel_label_set_text(card_titles[i], s.title);
            ui_pixel_text_color(card_titles[i], active ? UI_TEXT : UI_TEXT_DIM);
            char meta[32];
            std::snprintf(meta, sizeof(meta), "已完成 %u / %u", unsigned(s.done), unsigned(s.count));
            ui_pixel_label_set_text(card_metas[i], meta);
            ui_pixel_text_color(card_metas[i], active ? UI_ACCENT : UI_TEXT_DIM);
        }
        if (dirty_card) lv_obj_invalidate(cards[i]);
    }

    set_visible(list_scroll, count > kCardSlots);
    if (first != scroll_first || visible != scroll_visible || count != scroll_total) {
        scroll_first = first;
        scroll_visible = visible;
        scroll_total = static_cast<unsigned>(count);
        if (list_scroll) lv_obj_invalidate(list_scroll);
    }
    if (v.list_id) {
        set_footer(message ? message
                           : v.confirm_delete_item ? PASSPORT_TR("确定删除这一项？上键取消", "確定刪除這一項？上鍵取消") : PASSPORT_TR("确定=勾选 · 下键长按删除", "確定=勾選 · 下鍵長按刪除"),
                   message ? "" : v.confirm_delete_item ? PASSPORT_TR("确定=删除", "確定=刪除") : PASSPORT_TR("上下选择 · 长按返回", "上下選擇 · 長按返回"));
    } else {
        set_footer(message ? message
                           : v.confirm_delete ? PASSPORT_TR("确定删除？上键取消", "確定刪除？上鍵取消") : PASSPORT_TR("上下选择 · 确定查看", "上下選擇 · 確定查看"),
                   message ? "" : v.confirm_delete ? PASSPORT_TR("确定=删除", "確定=刪除") : PASSPORT_TR("下键长按删除 · 长按返回", "下鍵長按刪除 · 長按返回"));
    }
}

void start() {
    if (!bsp_lvgl_lock(1000)) return;
    view = new (std::nothrow) View;
    message = nullptr;
    for (size_t i = 0; i < kCardSlots; ++i) {
        card_active[i] = card_is_item[i] = card_done[i] = false;
        card_done_cnt[i] = card_total_cnt[i] = 0;
    }
    bar_done = bar_total = 0;
    scroll_first = scroll_visible = scroll_total = 0;

    screen = lv_obj_create(nullptr);
    ui_pixel_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    auto *top = ui_pixel_top_bar(screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, wifi_bars);
    auto *name = ui_pixel_label(top, PASSPORT_TR("文字清单", "文字清單"), &buddy_font_16, UI_TEXT);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 42, 0);
    battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);

    const bool studio = ui_theme_is_studio();
    const int rad = studio ? 8 : 0;

    heading = make_label(screen, "", 12, 34, 146, 20, UI_ACCENT);
    counter = make_label(screen, "", 162, 36, 66, 18, UI_TEXT_DIM, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);

    progress_bar = lv_obj_create(screen);
    lv_obj_remove_style_all(progress_bar);
    lv_obj_remove_flag(progress_bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(progress_bar, 12, 56);
    lv_obj_set_size(progress_bar, 212, 4);
    lv_obj_add_event_cb(progress_bar, draw_progress, LV_EVENT_DRAW_MAIN, nullptr);

    for (unsigned i = 0; i < kCardSlots; ++i) {
        cards[i] = make_card(screen, 12, 64 + static_cast<int>(i) * 64, 212, 58, rad);
        lv_obj_add_event_cb(cards[i], draw_card_deco, LV_EVENT_DRAW_MAIN_END,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        card_titles[i] = make_label(cards[i], "", 12, 7, 190, 20, UI_TEXT_DIM);
        card_metas[i] = make_label(cards[i], "", 12, 31, 114, 20, UI_TEXT_DIM);
        card_item_texts[i] = make_label(cards[i], "", 32, 8, 170, 42, UI_TEXT_DIM,
                                        &buddy_font_16, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(card_item_texts[i], 2, 0);
    }

    list_scroll = lv_obj_create(screen);
    lv_obj_remove_style_all(list_scroll);
    lv_obj_remove_flag(list_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(list_scroll, 230, 64);
    lv_obj_set_size(list_scroll, 3, 186);
    lv_obj_add_event_cb(list_scroll, draw_list_scroll, LV_EVENT_DRAW_MAIN, nullptr);

    detail_card = make_card(screen, 12, 60, 216, 194, rad);
    lv_obj_add_event_cb(detail_card, draw_detail_divider, LV_EVENT_DRAW_MAIN_END, nullptr);
    detail_status = make_label(detail_card, "", 12, 6, 192, 20, UI_ACCENT);
    detail_body = make_label(detail_card, "", 12, 42, 192, 140, UI_TEXT,
                             &buddy_font_16, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(detail_body, 4, 0);

    empty_card = make_card(screen, 12, 64, 216, 168, rad);
    lv_obj_add_event_cb(empty_card, draw_empty_checklist, LV_EVENT_DRAW_MAIN_END, nullptr);
    empty_title = make_label(empty_card, "", 12, 46, 192, 22, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_prompt = make_label(empty_card, "", 12, 76, 192, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_example = make_label(empty_card, "", 12, 100, 192, 22, UI_ACCENT, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_note = make_label(empty_card, "", 12, 132, 192, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_CENTER);

    footer_primary = ui_pixel_footer(screen, "", "", &buddy_font_16);
    footer_secondary = lv_obj_get_child(screen, lv_obj_get_index(footer_primary) + 1);
    lv_screen_load(screen);
    refresh();
    timer = lv_timer_create([](lv_timer_t *) {
        if (app_registry_screen_is_on()) refresh();
    }, 1000, nullptr);
    bsp_lvgl_unlock();
}

void stop() {
    if (!bsp_lvgl_lock(1000)) return;
    if (timer) { lv_timer_delete(timer); timer = nullptr; }
    if (screen) { lv_obj_delete(screen); screen = nullptr; }
    heading = counter = progress_bar = list_scroll = nullptr;
    detail_card = detail_status = detail_body = nullptr;
    empty_card = empty_title = empty_prompt = empty_example = empty_note = nullptr;
    footer_primary = footer_secondary = nullptr;
    for (size_t i = 0; i < kCardSlots; ++i) {
        cards[i] = card_titles[i] = card_metas[i] = card_item_texts[i] = nullptr;
        card_active[i] = card_is_item[i] = card_done[i] = false;
        card_done_cnt[i] = card_total_cnt[i] = 0;
    }
    bar_done = bar_total = 0;
    scroll_first = scroll_visible = scroll_total = 0;
    for (auto *&bar : wifi_bars) bar = nullptr;
    battery = {};
    delete view;
    view = nullptr;
    bsp_lvgl_unlock();
}

bool back() {
    if (!bsp_lvgl_lock(500)) return true;
    const bool handled = view && (view->list_id || view->item_id);
    if (handled) {
        const uint32_t focus_list = view->item_id ? 0 : view->list_id;
        if (view->item_id) { view->item_id = 0; view->deleting = false; }
        else { view->list_id = 0; view->selected = 0; }
        view->revision = UINT32_MAX;
        message = nullptr;
        refresh(focus_list);
    }
    bsp_lvgl_unlock();
    return handled;
}

void key(uint8_t btn, app_btn_event_t event, uint16_t) {
    if ((event != BTN_EVT_CLICK && event != BTN_EVT_LONG) || !bsp_lvgl_lock(500)) return;
    bool voice = false, change = false, drop_list = false;
    uint32_t id = 0, version = 0, item = 0;
    int done = -1;
    Action action = Action::Set;
    if (view) {
        auto &v = *view;
        message = nullptr;
        const size_t count = v.list_id ? v.current.count : v.count;
        if (event == BTN_EVT_LONG) {
            // 下键长按:清单目录里删整份清单,条目列表里删当前这一项
            if (btn == BSP_BTN_DOWN && count > 0) {
                if (v.list_id) v.confirm_delete_item = v.current.items[v.selected].id;
                else v.confirm_delete = v.lists[v.selected].id;
            } else if (btn == BSP_BTN_UP) {
                v.confirm_delete = 0;
                v.confirm_delete_item = 0;
            }
        } else if (v.confirm_delete) {
            // 确认态:确定=删除,上键取消,其余键忽略
            if (btn == BSP_BTN_OK) {
                drop_list = true;
                id = v.confirm_delete;
                v.confirm_delete = 0;
            } else if (btn == BSP_BTN_UP) {
                v.confirm_delete = 0;
            }
        } else if (v.confirm_delete_item) {
            // 条目删除确认:确定=删掉这一项,上键取消
            if (btn == BSP_BTN_OK) {
                change = true;
                id = v.list_id;
                version = v.current.revision;
                item = v.confirm_delete_item;
                action = Action::Remove;
                v.confirm_delete_item = 0;
            } else if (btn == BSP_BTN_UP) {
                v.confirm_delete_item = 0;
            }
        } else if (v.item_id) {
            if (btn == BSP_BTN_OK) {
                change = true;
                id = v.list_id;
                version = v.current.revision;
                item = v.item_id;
                action = v.deleting ? Action::Remove : Action::Set;
                for (unsigned i = 0; i < v.current.count; ++i) {
                    if (v.current.items[i].id == item) done = !v.current.items[i].done;
                }
            } else if (btn == BSP_BTN_DOWN) v.deleting = true;
            else if (btn == BSP_BTN_UP) v.deleting = false;
        } else if (!count) {
            voice = btn == BSP_BTN_OK;
        } else if (btn == BSP_BTN_OK) {
            if (v.list_id) {
                // 直接在列表里勾选/取消勾选,不再进详情层
                change = true;
                id = v.list_id;
                version = v.current.revision;
                item = v.current.items[v.selected].id;
                done = !v.current.items[v.selected].done;
                action = Action::Set;
            } else {
                v.list_id = v.lists[v.selected].id;
                v.selected = 0;
                v.revision = UINT32_MAX;
            }
        } else if (btn == BSP_BTN_DOWN) v.selected = (v.selected + 1) % count;
        else if (btn == BSP_BTN_UP) v.selected = (v.selected + count - 1) % count;
    }
    bsp_lvgl_unlock();
    if (voice) { app_registry_switch_to(APP_ID_XIAOZHI); return; }
    const char *error = nullptr;
    if (drop_list) {
        // 删除清单要先读一次拿 revision,modify 用它挡住并发改动的旧删除。
        List *detail = new (std::nothrow) List{};
        if (!detail) error = "内存不足，请稍后重试";
        else if (read(id, detail, &error) &&
                 modify(id, detail->revision, Action::Delete, 0, nullptr, -1, nullptr, 0, &error)) {
            if (bsp_lvgl_lock(500)) {
                if (view) view->list_id = 0, view->item_id = 0, view->selected = 0, view->revision = UINT32_MAX;
                bsp_lvgl_unlock();
            }
        }
        delete detail;
        if (bsp_lvgl_lock(500)) {
            if (error) message = error;
            refresh();
            bsp_lvgl_unlock();
        }
        return;
    }
    const bool changed = change && modify(id, version, action, item, nullptr, done, nullptr, 0, &error);
    if (bsp_lvgl_lock(500)) {
        if (changed && view) {
            view->item_id = 0;
            view->deleting = false;
            view->confirm_delete_item = 0;
            view->revision = UINT32_MAX;
        }
        if (error) message = error;
        refresh();
        bsp_lvgl_unlock();
    }
}

} // namespace
} // namespace lists

extern const passport_app_t g_lists_app;
const passport_app_t g_lists_app = {
    .id = APP_ID_LISTS, .name = PASSPORT_TR("文字清单", "文字清單"), .en_name = "LISTS",
    .desc = PASSPORT_TR("用小智整理事项\n随时查看完成", "用小智整理事項\n隨時查看完成"), .tag = PASSPORT_TR("本地文字", "本機文字"), .theme_color = 0x8CF5A6,
    .init = nullptr, .start = lists::start, .stop = lists::stop, .on_key = lists::key,
    .prepare_stop = nullptr, .on_back = lists::back,
    .key = "lists", .in_launcher = true, .openable = true, .toggleable = true, .allow_toast = true,
};
