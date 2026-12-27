// Plays the device's sound on a phone, and so on its Bluetooth headphones.
// Opening the app switches it on; it stays on in every other app until switched off here.
#include "apps/app_base.h"
#include "launcher/app_registry.h"
#include "phone_relay/phone_relay.h"
#include "wifi_manager.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "app_fonts.h"
#include "ui_pixel.h"
#include "ui/status_wifi.h"
#include "lvgl.h"
#include <string>
#include "app_locale.h"

namespace {
enum class View : uint8_t { None, Offline, Failed, Off, On };

// All of this belongs to the LVGL lock.
lv_obj_t *s_screen = nullptr, *s_body = nullptr, *s_status = nullptr, *s_action = nullptr;
lv_obj_t *s_wifi_bars[3]{};
ui_pixel_battery_t s_battery{};
lv_timer_t *s_timer = nullptr;
View s_view = View::None;
std::string s_ip;
bool s_wanted = false, s_failed = false;

lv_obj_t *centered(const char *text, int y, uint32_t color, const lv_font_t *font = &buddy_font_16) {
    auto *label = ui_pixel_label(s_body, text, font, color);
    lv_obj_set_pos(label, 12, y);
    lv_obj_set_width(label, 216);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

void show_qr() {
    const std::string url = "http://" + s_ip + ":8080/";
    auto *qr = lv_qrcode_create(s_body);
    lv_qrcode_set_size(qr, 136);
    // Black on white for any theme: scanners need the contrast.
    lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
    lv_qrcode_set_quiet_zone(qr, true);
    lv_obj_set_pos(qr, (240 - 136) / 2, 48);
    lv_qrcode_update(qr, url.c_str(), url.size());
    centered(url.c_str(), 192, UI_TEXT, &lv_font_montserrat_14);
    centered(PASSPORT_TR("手机连同一网络后扫码", "手機連同一網路後掃碼"), 214, UI_TEXT_DIM);
    s_status = centered("", 240, UI_TEXT_DIM);
}

// Follows Wi-Fi and the service; rebuilds the body only when the view changes.
void refresh() {
    ui_status_wifi_refresh(s_wifi_bars);
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    auto &wifi = WifiManager::GetInstance();
    const std::string ip = wifi.IsConnected() ? wifi.GetIpAddress() : "";
    if (s_wanted && !s_failed && !ip.empty() && !phone_relay::active()) s_failed = !phone_relay::start();
    const View view = ip.empty() ? View::Offline : s_failed ? View::Failed : phone_relay::active() ? View::On : View::Off;
    if (view != s_view || ip != s_ip) {
        // Low power delays every request by a second, and some then time out.
        wifi.SetPowerSaveLevel(view == View::On ? WifiPowerSaveLevel::BALANCED : WifiPowerSaveLevel::LOW_POWER);
        s_view = view;
        s_ip = ip;
        s_status = nullptr;
        lv_obj_clean(s_body);
        const char *action = PASSPORT_TR("确定开启", "確定開啟");
        switch (view) {
            case View::On:
                show_qr();
                action = PASSPORT_TR("确定关闭 · 返回后保持开启", "確定關閉 · 返回後保持開啟");
                break;
            case View::Offline:
                centered(PASSPORT_TR("请先连接无线网络", "請先連線無線網路"), 130, UI_WARNING);
                action = PASSPORT_TR("连上后自动开启", "連上後自動開啟");
                break;
            case View::Failed:
                centered(PASSPORT_TR("启动失败，请重试", "啟動失敗，請重試"), 130, UI_WARNING);
                action = PASSPORT_TR("确定重试", "確定重試");
                break;
            default:
                centered(PASSPORT_TR("耳机播放已关闭", "耳機播放已關閉"), 118, UI_TEXT);
                centered(PASSPORT_TR("声音从设备喇叭播放", "聲音從裝置喇叭播放"), 146, UI_TEXT_DIM);
                break;
        }
        ui_pixel_label_set_text(s_action, action);
    }
    if (s_status) {
        const bool on = phone_relay::connected();
        ui_pixel_label_set_text(s_status, on ? PASSPORT_TR("手机已连接", "手機已連線") : PASSPORT_TR("等待手机连接", "等待手機連線"));
        ui_pixel_text_color(s_status, on ? UI_SUCCESS : UI_TEXT_DIM);
    }
}

void app_start() {
    bsp_lvgl_lock(-1);
    s_wanted = true;
    s_failed = false;
    s_view = View::None;
    s_screen = lv_obj_create(nullptr);
    ui_pixel_background(s_screen);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    auto *top = ui_pixel_top_bar(s_screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    auto *title = ui_pixel_label(top, PASSPORT_TR("手机耳机播放", "手機耳機播放"), &buddy_font_16, UI_TEXT);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 42, 0);
    s_battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);
    s_body = lv_obj_create(s_screen);
    lv_obj_remove_style_all(s_body);
    lv_obj_remove_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_body, 240, 270);
    s_action = ui_pixel_footer(s_screen, "", PASSPORT_TR("长按确定返回", "長按確定返回"), &buddy_font_16);
    refresh();
    s_timer = lv_timer_create([](lv_timer_t *) { if (app_registry_screen_is_on()) refresh(); }, 500, nullptr);
    lv_screen_load(s_screen);
    bsp_lvgl_unlock();
}

void app_stop() {
    bsp_lvgl_lock(-1);
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = nullptr;
    if (s_screen) lv_obj_delete(s_screen);
    s_screen = s_body = s_status = s_action = nullptr;
    s_wifi_bars[0] = s_wifi_bars[1] = s_wifi_bars[2] = nullptr;
    s_battery = {};
    bsp_lvgl_unlock();
}

void app_on_key(uint8_t button, app_btn_event_t event, uint16_t) {
    if (button != BSP_BTN_OK || event != BTN_EVT_CLICK) return;
    bsp_lvgl_lock(-1);
    const bool stop = s_view == View::On;
    s_wanted = !stop;
    s_failed = false;
    bsp_lvgl_unlock();
    if (stop) phone_relay::stop();  // waits for the server task, so not under the lock
    bsp_lvgl_lock(-1);
    if (s_screen) refresh();
    bsp_lvgl_unlock();
}
}  // namespace

extern const passport_app_t g_phone_listen_app = {
    .id = APP_ID_PHONE_LISTEN,
    .name = PASSPORT_TR("手机耳机播放", "手機耳機播放"),
    .en_name = "PHONE AUDIO",
    .desc = PASSPORT_TR("声音送到手机\n用蓝牙耳机听", "聲音送到手機\n用藍牙耳機聽"),
    .tag = "Wi-Fi",
    .theme_color = 0x38BDF8,
    .start = app_start,
    .stop = app_stop,
    .on_key = app_on_key,
    .key = "phone_listen", .in_launcher = true, .openable = true, .toggleable = true,
    .allow_toast = true,
};
