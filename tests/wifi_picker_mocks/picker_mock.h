#pragma once
// Just enough platform for wifi_picker.cc: a recording UI, timers fired by
// hand, and a connection task that runs when the test says so.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

enum { BSP_BTN_UP, BSP_BTN_DOWN, BSP_BTN_OK };
inline bool bsp_lvgl_lock(int) { return true; }
inline void bsp_lvgl_unlock() {}

struct lv_timer_t { void (*callback)(lv_timer_t *); bool paused; };
inline int mock_timers = 0;
inline lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), uint32_t, void *) { ++mock_timers; return new lv_timer_t{cb, false}; }
inline void lv_timer_delete(lv_timer_t *t) { --mock_timers; delete t; }
inline void lv_timer_pause(lv_timer_t *t) { t->paused = true; }
inline void lv_timer_resume(lv_timer_t *t) { t->paused = false; }
inline void lv_timer_reset(lv_timer_t *) {}

enum { pdPASS = 1 };
inline void (*mock_task)(void *);
inline void *mock_task_arg;
inline int xTaskCreate(void (*fn)(void *), const char *, int, void *arg, int, void *) { mock_task = fn; mock_task_arg = arg; return pdPASS; }
inline void vTaskDelete(void *) {}
inline void mock_run_task() { assert(mock_task); auto fn = mock_task; mock_task = nullptr; fn(mock_task_arg); }

enum { WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK };
enum { WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15, WIFI_REASON_NO_AP_FOUND = 201, WIFI_REASON_AUTH_FAIL = 202, WIFI_REASON_HANDSHAKE_TIMEOUT = 204 };
struct wifi_ap_record_t { uint8_t ssid[33]; int8_t rssi; int authmode; };

inline struct { bool ok; int reason; std::string ssid, password; } wifi;
struct WifiManager {
    static WifiManager &GetInstance() { static WifiManager m; return m; }
    std::vector<wifi_ap_record_t> GetConfigAccessPoints() {
        wifi_ap_record_t ap{{}, -40, WIFI_AUTH_WPA2_PSK};
        std::memcpy(ap.ssid, "Fixture", 8);
        return {ap};
    }
    bool ConfigureNetwork(const std::string &s, const std::string &p, bool) { wifi.ssid = s; wifi.password = p; return wifi.ok; }
    int LastConfigDisconnectReason() { return wifi.reason; }
    void StartConfigAp(bool, bool) {}
    void StopConfigAp() {}
    void StartStation() {}
};
struct SsidItem { std::string ssid, password; };
struct SsidManager {
    static SsidManager &GetInstance() { static SsidManager m; return m; }
    std::vector<SsidItem> list;
    const std::vector<SsidItem> &GetSsidList() const { return list; }
    void RemoveSsid(int index) { list.erase(list.begin() + index); }
};
