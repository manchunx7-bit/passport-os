#include "reminder_service.h"
#include "apps/app_base.h"
#include "apps/podcast/media_visuals.h"
#include "apps/voice/time_sync.h"
#include "launcher/app_registry.h"
#include "bsp_display.h"
#include "bsp_battery.h"
#include "bsp_audio.h"
#include "app_fonts.h"
#include "ui_pixel.h"
#include "ui/pixel_scene.h"
#include "ui/status_wifi.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <ctime>
#include "app_locale.h"

namespace reminders {
namespace {

constexpr size_t kCardSlots = 3;

lv_obj_t *screen = nullptr;
lv_obj_t *heading = nullptr, *counter = nullptr;
lv_obj_t *cards[kCardSlots]{}, *card_times[kCardSlots]{}, *card_tags[kCardSlots]{}, *card_titles[kCardSlots]{};
lv_obj_t *list_scroll = nullptr;
lv_obj_t *detail_card = nullptr, *detail_time = nullptr, *detail_repeat = nullptr, *detail_body = nullptr;
lv_obj_t *empty_card = nullptr, *empty_title = nullptr, *empty_prompt = nullptr, *empty_example = nullptr, *empty_note = nullptr;
lv_obj_t *footer_primary = nullptr, *footer_secondary = nullptr;
lv_obj_t *alert = nullptr, *alert_title = nullptr, *alert_time = nullptr, *alert_hint = nullptr;
lv_timer_t *timer = nullptr;
ui_pixel_battery_t battery{};
lv_obj_t *wifi_bars[3]{};

Record *rows = nullptr;
size_t count = 0, selected = 0;
uint32_t detail_id = 0;
int64_t detail_due = 0;
bool detail_done = false;
bool deleting = false;
const char *error_text = nullptr;

bool card_active[kCardSlots]{};
unsigned scroll_first = 0, scroll_visible = 0, scroll_total = 0;
// What the last refresh() showed besides battery and Wi-Fi.
uint32_t shown_revision = 0;
int shown_tz = 0;
bool shown_clock = false;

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

void draw_bell(pixel_scene::Ink &ink, int x, int y, uint32_t color) {
    // 14x14 crisp pixel alarm bell
    ink.box(x + 6, y + 0, 2, 2, color);
    ink.box(x + 4, y + 2, 6, 2, color);
    ink.box(x + 3, y + 4, 8, 5, color);
    ink.box(x + 1, y + 9, 12, 2, color);
    ink.box(x + 5, y + 12, 4, 2, color);
}

void draw_card_accent(lv_event_t *event) {
    const auto idx = static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (idx >= kCardSlots || !card_active[idx]) return;
    pixel_scene::Ink ink(event);
    media_visuals::draw_active_bar(ink, 60, ui_theme_is_studio() ? UI_SUCCESS : UI_ACCENT);
}

void draw_list_scroll(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_scrollbar(ink, 192, scroll_first, scroll_visible, scroll_total, UI_ACCENT);
}

void draw_detail_divider(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    ink.box(12, 33, 192, 1, UI_BORDER);
}

void draw_empty_bell(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    draw_bell(ink, 101, 20, UI_ACCENT);
}

void draw_alert_deco(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    draw_bell(ink, 12, 14, UI_ACCENT);
    ink.box(12, 64, 200, 1, UI_BORDER);
}

void set_footer(const char *first, const char *second) {
    if (footer_primary) ui_pixel_label_set_text(footer_primary, first);
    if (footer_secondary) ui_pixel_label_set_text(footer_secondary, second);
}

void refresh() {
    if (!screen) return;
    // Read before list(): a change in between is then picked up next second.
    shown_revision = revision();
    shown_tz = time_sync_tz_offset_sec();
    shown_clock = clock_ready();
    if (rows) count = list(rows, kCapacity);
    else count = 0;
    if (selected >= count) selected = count ? count - 1 : 0;
    ui_pixel_battery_set(&battery, bsp_battery_soc());
    ui_status_wifi_refresh(wifi_bars);

    for (auto *c : cards) set_visible(c, false);
    set_visible(list_scroll, false);
    set_visible(detail_card, false);
    set_visible(empty_card, false);

    if (detail_id) {
        Record r{};
        if (!get(detail_id, &r)) {
            detail_id = 0;
            deleting = false;
        } else {
            if (detail_due != r.due) deleting = false;
            detail_due = r.due;
            detail_done = r.status == Status::Done;
            char when[32];
            format_local(r.due, r.repeat.days ? r.repeat.utc_offset_minutes * 60 : time_sync_tz_offset_sec(), when, sizeof(when));
            ui_pixel_label_set_text(heading, deleting ? (r.repeat.days ? PASSPORT_TR("删除整个重复提醒？", "刪除整個重複提醒？") : PASSPORT_TR("删除这条提醒？", "刪除這條提醒？")) : status_text(r.status));
            ui_pixel_text_color(heading, deleting ? UI_DANGER : UI_ACCENT);
            ui_pixel_label_set_text(counter, "");
            set_border_color(detail_card, deleting ? UI_DANGER : UI_BORDER);
            ui_pixel_label_set_text(detail_time, when + 5);
            ui_pixel_label_set_text(detail_repeat, repeat_name(r.repeat.days));
            ui_pixel_label_set_text(detail_body, r.title);
            set_visible(detail_card, true);
            const char *action = deleting ? PASSPORT_TR("确定删除 · 上键取消", "確定刪除 · 上鍵取消") : detail_done ? PASSPORT_TR("确定返回列表 · 下键删除", "確定返回列表 · 下鍵刪除") :
                                 r.repeat.days ? PASSPORT_TR("确定完成本次 · 下键删除", "確定完成本次 · 下鍵刪除") : PASSPORT_TR("确定标记完成 · 下键删除", "確定標記完成 · 下鍵刪除");
            set_footer(error_text ? error_text : action, error_text ? action : PASSPORT_TR("长按确定返回列表", "長按確定返回列表"));
            return;
        }
    }

    if (!rows) {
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

    if (!count) {
        ui_pixel_label_set_text(heading, PASSPORT_TR("备忘提醒", "備忘提醒"));
        ui_pixel_text_color(heading, UI_ACCENT);
        ui_pixel_label_set_text(counter, "0 / 0");
        set_visible(empty_card, true);
        ui_pixel_label_set_text(empty_title, PASSPORT_TR("还没有提醒", "還沒有提醒"));
        ui_pixel_label_set_text(empty_prompt, PASSPORT_TR("对小智说：", "對小智說："));
        ui_pixel_label_set_text(empty_example, PASSPORT_TR("十分钟后提醒我喝水", "十分鐘後提醒我喝水"));
        ui_pixel_label_set_text(empty_note, PASSPORT_TR("只保存文字和时间", "只儲存文字與時間"));
        set_footer(PASSPORT_TR("确定打开小智", "確定開啟小智"), PASSPORT_TR("长按确定返回", "長按確定返回"));
        return;
    }

    ui_pixel_label_set_text(heading, "全部提醒");
    ui_pixel_text_color(heading, UI_ACCENT);
    char cnt_buf[24];
    std::snprintf(cnt_buf, sizeof(cnt_buf), "%u / %u", unsigned(selected + 1), unsigned(count));
    ui_pixel_label_set_text(counter, cnt_buf);

    const unsigned first = count <= kCardSlots ? 0u
        : std::min(selected > 1 ? static_cast<unsigned>(selected) - 1 : 0u,
                   static_cast<unsigned>(count) - static_cast<unsigned>(kCardSlots));
    const unsigned visible = count > first ? std::min<unsigned>(static_cast<unsigned>(count) - first, kCardSlots) : 0u;
    const bool studio = ui_theme_is_studio();

    for (unsigned i = 0; i < visible; ++i) {
        const size_t idx = first + i;
        const auto &r = rows[idx];
        const bool active = idx == selected;
        set_visible(cards[i], true);
        ui_pixel_bg_color(cards[i], active ? UI_SURFACE_ALT : UI_SURFACE);
        set_border_color(cards[i], active ? (studio ? UI_ACCENT : UI_AMBER) : UI_BORDER);
        if (active != card_active[i]) {
            card_active[i] = active;
            lv_obj_invalidate(cards[i]);
        }
        char when[32];
        format_local(r.due, r.repeat.days ? r.repeat.utc_offset_minutes * 60 : time_sync_tz_offset_sec(), when, sizeof(when));
        char short_time[16];
        std::snprintf(short_time, sizeof(short_time), "%.11s", when + 5);
        ui_pixel_label_set_text(card_times[i], short_time);
        ui_pixel_text_color(card_times[i], active ? UI_ACCENT : UI_TEXT_DIM);

        const char *tag = r.repeat.days ? repeat_name(r.repeat.days) : status_text(r.status);
        ui_pixel_label_set_text(card_tags[i], tag);
        ui_pixel_text_color(card_tags[i], r.repeat.days ? (studio ? UI_SECONDARY : UI_ACCENT)
                                                        : (active ? UI_TEXT : UI_TEXT_DIM));

        ui_pixel_label_set_text(card_titles[i], r.title);
        ui_pixel_text_color(card_titles[i], active ? UI_TEXT : UI_TEXT_DIM);
    }

    set_visible(list_scroll, count > kCardSlots);
    if (first != scroll_first || visible != scroll_visible || count != scroll_total) {
        scroll_first = first;
        scroll_visible = visible;
        scroll_total = static_cast<unsigned>(count);
        if (list_scroll) lv_obj_invalidate(list_scroll);
    }

    set_footer(clock_ready() ? PASSPORT_TR("上下选择 · 确定查看", "上下選擇 · 確定查看") : PASSPORT_TR("尚未校时，请联网", "尚未校時，請連網"),
               clock_ready() ? PASSPORT_TR("长按确定返回", "長按確定返回") : PASSPORT_TR("上下选择 · 确定查看", "上下選擇 · 確定查看"));
}

void start() {
    if (!bsp_lvgl_lock(1000)) return;
    selected = 0;
    detail_id = 0;
    deleting = false;
    error_text = nullptr;
    for (bool &a : card_active) a = false;
    scroll_first = scroll_visible = scroll_total = 0;
    rows = new (std::nothrow) Record[kCapacity];

    screen = lv_obj_create(nullptr);
    ui_pixel_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    auto *top = ui_pixel_top_bar(screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, wifi_bars);
    auto *name = ui_pixel_label(top, PASSPORT_TR("备忘提醒", "備忘提醒"), &buddy_font_16, UI_TEXT);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 42, 0);
    battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);

    const bool studio = ui_theme_is_studio();
    const int rad = studio ? 8 : 0;

    heading = make_label(screen, "", 12, 34, 144, 20, UI_ACCENT);
    counter = make_label(screen, "", 158, 36, 70, 18, UI_TEXT_DIM, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);

    for (unsigned i = 0; i < kCardSlots; ++i) {
        cards[i] = make_card(screen, 12, 60 + static_cast<int>(i) * 66, 212, 60, rad);
        lv_obj_add_event_cb(cards[i], draw_card_accent, LV_EVENT_DRAW_MAIN_END,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        card_times[i] = make_label(cards[i], "", 12, 7, 114, 18, UI_TEXT_DIM, &lv_font_montserrat_14);
        card_tags[i] = make_label(cards[i], "", 128, 5, 74, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_RIGHT);
        card_titles[i] = make_label(cards[i], "", 12, 30, 190, 22, UI_TEXT_DIM);
    }

    list_scroll = lv_obj_create(screen);
    lv_obj_remove_style_all(list_scroll);
    lv_obj_remove_flag(list_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(list_scroll, 230, 60);
    lv_obj_set_size(list_scroll, 3, 192);
    lv_obj_add_event_cb(list_scroll, draw_list_scroll, LV_EVENT_DRAW_MAIN, nullptr);

    detail_card = make_card(screen, 12, 60, 216, 194, rad);
    lv_obj_add_event_cb(detail_card, draw_detail_divider, LV_EVENT_DRAW_MAIN_END, nullptr);
    detail_time = make_label(detail_card, "", 12, 8, 122, 18, UI_ACCENT, &lv_font_montserrat_14);
    detail_repeat = make_label(detail_card, "", 136, 6, 68, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_RIGHT);
    detail_body = make_label(detail_card, "", 12, 42, 192, 140, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(detail_body, 4, 0);

    empty_card = make_card(screen, 12, 64, 216, 168, rad);
    lv_obj_add_event_cb(empty_card, draw_empty_bell, LV_EVENT_DRAW_MAIN_END, nullptr);
    empty_title = make_label(empty_card, "", 12, 48, 192, 22, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_prompt = make_label(empty_card, "", 12, 78, 192, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_example = make_label(empty_card, "", 12, 102, 192, 22, UI_ACCENT, &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    empty_note = make_label(empty_card, "", 12, 134, 192, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_CENTER);

    footer_primary = ui_pixel_footer(screen, "", "", &buddy_font_16);
    footer_secondary = lv_obj_get_child(screen, lv_obj_get_index(footer_primary) + 1);
    lv_screen_load(screen);
    refresh();
    timer = lv_timer_create([](lv_timer_t *) {
        if (!app_registry_screen_is_on()) return;
        // refresh() hides and shows every card, which repaints half the screen.
        if (shown_revision != revision() || shown_tz != time_sync_tz_offset_sec() ||
            shown_clock != clock_ready()) {
            refresh();
            return;
        }
        ui_pixel_battery_set(&battery, bsp_battery_soc());
        ui_status_wifi_refresh(wifi_bars);
    }, 1000, nullptr);
    bsp_lvgl_unlock();
}

void stop() {
    if (!bsp_lvgl_lock(1000)) return;
    if (timer) { lv_timer_delete(timer); timer = nullptr; }
    if (screen) { lv_obj_delete(screen); screen = nullptr; }
    heading = counter = list_scroll = nullptr;
    detail_card = detail_time = detail_repeat = detail_body = nullptr;
    empty_card = empty_title = empty_prompt = empty_example = empty_note = nullptr;
    footer_primary = footer_secondary = nullptr;
    for (size_t i = 0; i < kCardSlots; ++i) {
        cards[i] = card_times[i] = card_tags[i] = card_titles[i] = nullptr;
        card_active[i] = false;
    }
    scroll_first = scroll_visible = scroll_total = 0;
    for (auto *&bar : wifi_bars) bar = nullptr;
    battery = {};
    delete[] rows;
    rows = nullptr;
    bsp_lvgl_unlock();
}

bool back() {
    if (!bsp_lvgl_lock(500)) return true;
    const bool handled = detail_id != 0;
    if (handled) {
        detail_id = 0;
        deleting = false;
        error_text = nullptr;
        refresh();
    }
    bsp_lvgl_unlock();
    return handled;
}

void key(uint8_t btn, app_btn_event_t event, uint16_t) {
    if (event != BTN_EVT_CLICK || !bsp_lvgl_lock(500)) return;
    const bool open_voice = rows && !count && !detail_id && btn == BSP_BTN_OK;
    const bool erase = deleting;
    const int64_t expected_due = detail_due;
    uint32_t update_id = 0;
    error_text = nullptr;
    if (detail_id) {
        if (btn == BSP_BTN_OK) {
            if (erase || !detail_done) update_id = detail_id;
            else detail_id = 0;
        } else if (btn == BSP_BTN_DOWN) deleting = true;
        else if (btn == BSP_BTN_UP) deleting = false;
    } else if (count) {
        if (btn == BSP_BTN_OK) detail_id = rows[selected].id;
        else if (btn == BSP_BTN_DOWN) selected = (selected + 1) % count;
        else if (btn == BSP_BTN_UP) selected = (selected + count - 1) % count;
    }
    bsp_lvgl_unlock();
    if (open_voice) { app_registry_switch_to(APP_ID_XIAOZHI); return; }
    // Flash work stays on the input task, outside the LVGL lock.
    const char *err = nullptr;
    const bool changed = update_id && change(update_id, erase, 0, &err, expected_due);
    if (bsp_lvgl_lock(500)) {
        if (changed) { detail_id = 0; deleting = false; error_text = nullptr; }
        else if (update_id) error_text = err;
        refresh();
        bsp_lvgl_unlock();
    }
}

} // namespace

void show_alert(const Record *r, const char *error) {
    if (!bsp_lvgl_lock(100)) return;
    if (!r) {
        if (alert) lv_obj_delete(alert);
        alert = alert_title = alert_time = alert_hint = nullptr;
        bsp_lvgl_unlock();
        return;
    }
    if (!app_registry_wake_for_notice()) { bsp_lvgl_unlock(); return; }
    if (!alert) {
        const bool studio = ui_theme_is_studio();
        alert = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(alert, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(alert, 8, 42);
        lv_obj_set_size(alert, 224, 276);  // down to y=318: hides the page footer
        lv_obj_set_style_radius(alert, studio ? 10 : 0, 0);
        lv_obj_set_style_pad_all(alert, 0, 0);
        lv_obj_set_style_border_width(alert, 2, 0);
        lv_obj_set_style_border_color(alert, lv_color_hex(UI_ACCENT), 0);
        lv_obj_set_style_bg_color(alert, lv_color_hex(UI_SURFACE), 0);
        lv_obj_set_style_bg_opa(alert, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(alert, draw_alert_deco, LV_EVENT_DRAW_MAIN, nullptr);
        make_label(alert, PASSPORT_TR("提醒时间到了", "提醒時間到了"), 32, 11, 180, 22, UI_ACCENT);
        alert_time = make_label(alert, "", 12, 40, 200, 18, UI_TEXT_DIM, &lv_font_montserrat_14);
        alert_title = make_label(alert, "", 12, 74, 200, 86, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(alert_title, 4, 0);
        alert_hint = make_label(alert, "", 12, 170, 200, 48, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_LEFT, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(alert_hint, 2, 0);
    }
    char when[32];
    format_local(r->due, r->repeat.days ? r->repeat.utc_offset_minutes * 60 : time_sync_tz_offset_sec(), when, sizeof(when));
    ui_pixel_label_set_text(alert_time, when + 5);
    ui_pixel_label_set_text(alert_title, r->title);
    ui_pixel_label_set_text(alert_hint, error ? error : PASSPORT_TR("确定完成 · 下键延后5分\n上键静音", "確定完成 · 下鍵延後5分\n上鍵靜音"));
    bsp_lvgl_unlock();
}

} // namespace reminders

extern const passport_app_t g_reminders_app;
const passport_app_t g_reminders_app = {
    .id = APP_ID_REMINDERS, .name = PASSPORT_TR("备忘提醒", "備忘提醒"), .en_name = "REMINDERS",
    .desc = PASSPORT_TR("用小智记下事项\n到点响铃提醒", "用小智記下事項\n到點響鈴提醒"), .tag = PASSPORT_TR("本地提醒", "本機提醒"), .theme_color = 0x8CF5A6,
    .init = nullptr, .start = reminders::start, .stop = reminders::stop, .on_key = reminders::key,
    .prepare_stop = nullptr, .on_back = reminders::back,
    .key = "reminders", .in_launcher = true, .openable = true, .toggleable = true, .allow_toast = true,
};
