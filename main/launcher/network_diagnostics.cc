#include "launcher/network_diagnostics.h"
#include "launcher/app_registry.h"
#include "apps/podcast/media_visuals.h"
#include "wifi_manager.h"
#include "passport_muse.h"
#include "apps/voice/time_sync.h"
#include "apps/home/home_weather.h"
#include "bsp_battery.h"
#include "bsp_display.h"
#include "app_fonts.h"
#include "ui_pixel.h"
#include "ui/pixel_scene.h"
#include "ui/ssid_text.h"
#include "ui/status_wifi.h"
#include "lvgl.h"
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include "app_locale.h"

namespace {

lv_obj_t *s_screen = nullptr, *s_ssid = nullptr, *s_net_state = nullptr;
lv_obj_t *s_net_card = nullptr;
lv_obj_t *s_ip = nullptr, *s_rssi = nullptr, *s_muse = nullptr;
lv_obj_t *s_synced = nullptr, *s_tz = nullptr, *s_weather = nullptr, *s_batt_val = nullptr;
lv_obj_t *s_wifi_bars[3]{};
ui_pixel_battery_t s_battery{};
lv_timer_t *s_timer = nullptr;
uint32_t s_dot_color = 0;

lv_obj_t *make_label(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                     uint32_t color, const lv_font_t *font = &buddy_font_16,
                     lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    auto *o = ui_pixel_label(parent, text, font, color);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(o, align, 0);
    return o;
}

lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h) {
    auto *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(UI_SURFACE), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(UI_BORDER), 0);
    if (ui_theme_is_studio()) lv_obj_set_style_radius(c, 8, 0);
    return c;
}

void draw_net_card_deco(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_status_dot(ink, 10, 12, s_dot_color ? s_dot_color : UI_TEXT_DIM);
    ink.box(10, 29, 196, 1, UI_BORDER);
}

void refresh() {
    if (!s_screen) return;
    auto &wifi = WifiManager::GetInstance();
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    ui_status_wifi_refresh(s_wifi_bars);

    const auto ssid = passport::ssid_display(wifi.GetSsid(), &buddy_font_16);
    ui_pixel_label_set_text(s_ssid, wifi.IsConnected() ? ssid.c_str() : PASSPORT_TR("未连接无线网络", "未連線無線網路"));

    const auto st = wifi.GetInternetStatus();
    static const char *const kNetNames[] = {PASSPORT_TR("未连接", "未連線"), PASSPORT_TR("检查中", "檢查中"), PASSPORT_TR("已联网", "已連網"), PASSPORT_TR("待认证", "待認證"), PASSPORT_TR("未确认", "未確認")};
    const int st_idx = static_cast<int>(st);
    const char *st_text = (st_idx >= 0 && st_idx < 5) ? kNetNames[st_idx] : "未知";
    uint32_t dot_col = UI_DANGER;
    if (st == InternetStatus::Online) dot_col = UI_SUCCESS;
    else if (st != InternetStatus::Offline) dot_col = UI_WARNING;
    ui_pixel_label_set_text(s_net_state, st_text);
    ui_pixel_text_color(s_net_state, dot_col);
    if (dot_col != s_dot_color) {
        s_dot_color = dot_col;
        if (s_net_card) lv_obj_invalidate(s_net_card);
    }

    char buf[48];
    ui_pixel_label_set_text(s_ip, wifi.IsConnected() ? wifi.GetIpAddress().c_str() : "--");

    if (wifi.IsConnected()) std::snprintf(buf, sizeof(buf), "%d dBm", wifi.GetRssi());
    else std::snprintf(buf, sizeof(buf), "--");
    ui_pixel_label_set_text(s_rssi, buf);

    char proxy[32]{};
    uint16_t port = 0;
    const int route = passport_muse_proxy_route_info(proxy, sizeof(proxy), &port);
    if (route == 1 && proxy[0]) std::snprintf(buf, sizeof(buf), "代理 %s:%u", proxy, port);
    else std::snprintf(buf, sizeof(buf), PASSPORT_TR("直连", "直連"));
    ui_pixel_label_set_text(s_muse, buf);

    char synced[24] = PASSPORT_TR("未校时", "未校時");
    const time_t last = time_sync_last_epoch() + time_sync_tz_offset_sec();
    if (time_sync_valid()) {
        struct tm tm{};
        gmtime_r(&last, &tm);
        std::strftime(synced, sizeof(synced), "%m-%d %H:%M:%S", &tm);
    }
    ui_pixel_label_set_text(s_synced, synced);

    const int tz = time_sync_tz_offset_sec() / 60;
    std::snprintf(buf, sizeof(buf), "UTC%c%02d:%02d", tz < 0 ? '-' : '+', std::abs(tz) / 60, std::abs(tz) % 60);
    ui_pixel_label_set_text(s_tz, buf);

    char age[32] = PASSPORT_TR("暂无天气", "暫無天氣");
    home_weather_t weather{};
    if (home_weather_get(&weather) && weather.valid) {
        home_weather_age_text(weather.updated_at, time_sync_valid() ? time(nullptr) : 0, age, sizeof(age));
    }
    ui_pixel_label_set_text(s_weather, age);

    const int soc = bsp_battery_soc();
    if (soc >= 0 && soc <= 100) std::snprintf(buf, sizeof(buf), "%d%%", soc);
    else std::snprintf(buf, sizeof(buf), "--");
    ui_pixel_label_set_text(s_batt_val, buf);
}

} // namespace

bool network_diagnostics_active() { return s_screen != nullptr; }

void network_diagnostics_open() {
    bsp_lvgl_lock(-1);
    s_dot_color = 0;
    s_screen = lv_obj_create(nullptr);
    ui_pixel_background(s_screen);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    auto *top = ui_pixel_top_bar(s_screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    auto *title = ui_pixel_label(top, PASSPORT_TR("网络与时间", "網路與時間"), &buddy_font_16, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
    s_battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);

    s_net_card = make_card(s_screen, 12, 34, 216, 104);
    lv_obj_add_event_cb(s_net_card, draw_net_card_deco, LV_EVENT_DRAW_MAIN, nullptr);
    s_ssid = make_label(s_net_card, "", 22, 5, 122, 20, UI_ACCENT);
    s_net_state = make_label(s_net_card, "", 146, 5, 60, 20, UI_TEXT_DIM, &buddy_font_16, LV_TEXT_ALIGN_RIGHT);
    make_label(s_net_card, PASSPORT_TR("IP 地址", "IP 位址"), 10, 36, 66, 20, UI_TEXT_DIM);
    s_ip = make_label(s_net_card, "", 78, 36, 128, 20, UI_TEXT, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    make_label(s_net_card, PASSPORT_TR("信号强度", "訊號強度"), 10, 58, 68, 20, UI_TEXT_DIM);
    s_rssi = make_label(s_net_card, "", 80, 58, 126, 20, UI_TEXT, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    make_label(s_net_card, "Muse", 10, 80, 54, 20, UI_TEXT_DIM);
    s_muse = make_label(s_net_card, "", 66, 80, 140, 20, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_RIGHT);

    auto *info_card = make_card(s_screen, 12, 146, 216, 116);
    make_label(info_card, PASSPORT_TR("校时时间", "校時時間"), 10, 10, 72, 20, UI_TEXT_DIM);
    s_synced = make_label(info_card, "", 84, 11, 122, 20, UI_TEXT, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    make_label(info_card, PASSPORT_TR("当前时区", "目前時區"), 10, 35, 72, 20, UI_TEXT_DIM);
    s_tz = make_label(info_card, "", 84, 36, 122, 20, UI_TEXT, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    make_label(info_card, PASSPORT_TR("天气缓存", "天氣快取"), 10, 60, 72, 20, UI_TEXT_DIM);
    s_weather = make_label(info_card, "", 84, 60, 122, 20, UI_TEXT, &buddy_font_16, LV_TEXT_ALIGN_RIGHT);
    make_label(info_card, PASSPORT_TR("电池电量", "電池電量"), 10, 85, 72, 20, UI_TEXT_DIM);
    s_batt_val = make_label(info_card, "", 84, 86, 122, 20, UI_TEXT, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);

    ui_pixel_footer(s_screen, PASSPORT_TR("确定返回设置", "確定返回設定"), PASSPORT_TR("长按确定退出", "長按確定離開"), &buddy_font_16);
    refresh();
    s_timer = lv_timer_create([](lv_timer_t *) {
        if (app_registry_screen_is_on()) refresh();
    }, 2000, nullptr);
    lv_screen_load(s_screen);
    bsp_lvgl_unlock();
}

void network_diagnostics_close() {
    bsp_lvgl_lock(-1);
    if (s_timer) { lv_timer_delete(s_timer); s_timer = nullptr; }
    if (s_screen) { lv_obj_delete(s_screen); s_screen = nullptr; }
    s_ssid = s_net_state = s_net_card = nullptr;
    s_ip = s_rssi = s_muse = s_synced = s_tz = s_weather = s_batt_val = nullptr;
    for (auto &bar : s_wifi_bars) bar = nullptr;
    s_battery = {};
    s_dot_color = 0;
    bsp_lvgl_unlock();
}
