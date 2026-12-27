"""Drive the production key handling, station page and directory workers with a scripted player and tasks."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
app = (ROOT / 'main/apps/radio/app_radio.cc').read_text(encoding='utf-8')
state = app[app.index('bool s_phone_page = false;'):app.index('// First station whose name contains')]
keys = app[app.index('void open_library() {'):app.index('void on_wifi_event(')]
handler = app[app.index('void handle_key('):app.index('}  // namespace\n\nvoid radio_app_on_key(')]

prelude = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#include "bsp_button.h"
#include "app_locale.h"
#include "apps/app_base.h"
#include "apps/radio/radio_player.h"
#include "apps/radio/radio_library.h"
#undef ESP_LOGI
#define ESP_LOGI(...) ((void)0)
#define portMAX_DELAY 0
#define pdPASS 1
bool locked = false;
void xSemaphoreTake(void *, int) { assert(!locked); locked = true; }
void xSemaphoreGive(void *) { assert(locked); locked = false; }
void vTaskDelete(void *) {}
// A created task runs when the test says so, like a slow network.
std::vector<void (*)(void *)> tasks;
int xTaskCreate(void (*task)(void *), const char *, unsigned, void *, unsigned, void *) { tasks.push_back(task); return pdPASS; }
#define WifiManager PageWifi
struct WifiManager {
    bool online = true;
    static WifiManager &GetInstance() { static WifiManager wifi; return wifi; }
    bool IsConnected() { return online; }
    std::string GetIpAddress() { return online ? "192.0.2.7" : ""; }
};
namespace phone_relay {
    bool on = false;
    bool active() { return on; }
    bool start() { return on = true; }
    void stop() { on = false; }
}
void *s_catalog_commit = &locked;
std::atomic<bool> s_radio_active{true}, s_ui_alive{true}, s_wifi_connected{true}, s_catalog_running{false},
    s_catalog_cancel{false}, s_catalog_installed{true}, s_page_cancel{false}, s_play_pending{false};
radio_library::Menu s_library;

// ---- scripted player ----
bool playing = false;
unsigned heard = 0;
int volume = 50;
std::size_t station = 0;
std::string current = "北京新闻广播";
bool radio_player_is_playing() { return playing; }
void radio_player_set_playing(bool on) { playing = on; }
void radio_player_remember_heard() { heard += playing; }
bool radio_player_wait_idle(uint32_t) { assert(!playing); return true; }
void radio_player_select_relative(int delta) { station += delta; }
bool radio_player_waiting_for_phone() { return false; }
void radio_player_set_volume(uint8_t value) { volume = value; }
uint8_t radio_player_volume() { return static_cast<uint8_t>(volume); }
std::size_t radio_player_local_count() { return 8; }
RadioStation radio_player_local_station(std::size_t) { return {"本地台", "", "http://local", 0}; }
std::size_t radio_player_station_index() { return 0; }
RadioStation radio_player_station(std::size_t) {
    RadioStation s{};
    std::snprintf(s.name, sizeof(s.name), "%s", current.c_str());
    return s;
}
std::unique_ptr<RadioDirectoryPage> radio_player_recent() {
    auto page = std::make_unique<RadioDirectoryPage>();
    page->count = 2;
    std::strcpy(page->rows[0].name, "北京新闻广播");
    std::strcpy(page->rows[1].name, "上一个台");
    return page;
}
bool radio_player_choose(RadioBank bank, std::size_t index, std::unique_ptr<RadioDirectoryPage> &page) {
    assert(!playing);
    if (bank == RadioBank::Online) { current = page->rows[index].name; page.reset(); }
    else current = bank == RadioBank::Local ? "本地台" : radio_national::kChannels[index].name;
    return true;
}

// ---- directory ----
std::vector<RadioQuery> asked;
bool fail_page = false;
std::size_t radio_filter_count(RadioFilter filter) { return filter == RadioFilter::Region ? 34 : radio_national::kCategoryCount; }
const char *radio_filter_name(RadioFilter, std::size_t) { return "类"; }
bool radio_catalog_page(const RadioQuery &query, RadioDirectoryPage &out, RadioCatalogCancelled) {
    assert(!playing && !locked);  // never beside the decoder, never under the lock
    asked.push_back(query);
    if (fail_page) return false;
    out.count = 1;
    std::snprintf(out.rows[0].name, sizeof(out.rows[0].name), "在线%u", unsigned(query.option));
    return true;
}

// ---- screen ----
enum class Page { Main, Library, Phone } page = Page::Main;
radio_library::View shown;
RadioPlaybackState status{};
void radio_ui_show_library(const radio_library::View &view) { page = Page::Library; shown = view; }
void radio_ui_show_main() { page = Page::Main; }
void radio_ui_show_phone(const char *) { page = Page::Phone; }
void radio_ui_set_playback(RadioPlaybackState state, const char *) { status = state; }
'''

checks = r'''
void key(uint8_t button, app_btn_event_t event = BTN_EVT_CLICK) {
    xSemaphoreTake(nullptr, 0);
    handle_key(button, event);
    xSemaphoreGive(nullptr);
}
void ok() { key(BSP_BTN_OK); }
void up() { key(BSP_BTN_UP); }
void down(int times = 1) { while (times--) key(BSP_BTN_DOWN); }
void back() { library_back(); }
void run_task() { assert(!tasks.empty()); auto task = tasks.front(); tasks.erase(tasks.begin()); task(nullptr); }
std::string row() { return shown.rows[shown.focus]; }

int main() {
    using namespace radio_library;
    // OK pauses onto the page; OK again carries on. The player keeps its keys.
    playing = true;
    up(); down(2);
    assert(station == std::size_t(-1) && page == Page::Main);
    key(BSP_BTN_UP, BTN_EVT_LONG);
    assert(volume == 60);
    ok();
    assert(!playing && heard == 1 && page == Page::Library && row() == "继续 · 北京新闻广播");
    ok();
    assert(playing && page == Page::Main && current == "北京新闻广播");

    // Four presses return to the previous station.
    ok(); down(); ok();
    assert(row() == "上一个台");
    ok();
    assert(playing && current == "上一个台" && page == Page::Main);

    // A built-in channel, then back out: paused on the player, either arrow reopens the page.
    ok(); down(2); ok(); down(2); ok();
    assert(row() == "苏州交通广播");
    ok();
    assert(playing && current == "苏州交通广播");
    ok(); back();
    assert(!playing && page == Page::Main);
    down();
    assert(page == Page::Library && !playing);
    back(); ok();
    assert(playing);

    // An online page loads while paused and plays.
    ok(); down(3); ok(); ok();
    assert(row() == "正在读取目录" && tasks.size() == 1 && s_catalog_running);
    ok(); down();                      // nothing to choose yet
    assert(tasks.size() == 1);
    run_task();
    assert(row() == "在线0" && !s_catalog_running);
    ok();
    assert(playing && current == "在线0" && tasks.empty());

    // Leaving a slow request: every key still works, and the next request
    // starts by itself once the abandoned one has ended.
    asked.clear();
    ok(); down(3); ok(); ok();         // region 0
    back();
    assert(shown.focus == 0 && s_catalog_running);
    down(); ok();                      // region 1
    assert(row() == "正在读取目录" && tasks.size() == 1);
    run_task();
    assert(asked.empty() && tasks.size() == 1 && s_catalog_running && row() == "正在读取目录");
    run_task();
    assert(asked.size() == 1 && asked[0].option == 1 && row() == "在线1" && !s_catalog_running);

    // Resuming meanwhile waits for the memory, then plays; pausing again cancels that.
    down(0); back(); ok();
    assert(s_catalog_running);
    back(); back(); back();
    assert(page == Page::Main && !playing);
    ok();
    assert(!playing && listening() && status == RadioPlaybackState::Connecting);
    up();
    assert(page == Page::Main);        // changing station already counts as listening
    run_task();
    assert(playing && !s_play_pending && !s_catalog_running);
    ok(); down(3); ok(); ok(); back(); back(); back(); ok(); ok();
    assert(!listening() && page == Page::Library);
    run_task();
    assert(!playing && !s_catalog_running);

    // A failed page offers a retry.
    fail_page = true;
    down(3); ok(); ok(); run_task();
    assert(row() == "加载失败 · 重试");
    fail_page = false;
    ok(); run_task();
    assert(row() == "在线0");
    back(); back();

    // Phone listening is on the page; without a network it says why it stays.
    down(2);
    assert(row() == "手机耳机播放");
    WifiManager::GetInstance().online = false;
    s_wifi_connected = false;
    ok();
    assert(page == Page::Library && !std::strcmp(shown.hint, "暂时无法开启，请检查网络"));
    down();
    assert(std::strcmp(shown.hint, "暂时无法开启，请检查网络"));
    WifiManager::GetInstance().online = true;
    up(); ok();
    assert(page == Page::Phone && playing && phone_relay::on);
    ok();
    assert(page == Page::Main && playing);
    ok();
    assert(row() == "继续 · 在线0" && !std::strcmp(shown.rows[5], "手机耳机 · 已开启"));

    // Closing the app drops a request without a late start.
    down(3); ok(); ok();
    s_radio_active = false;
    run_task();
    assert(!playing && !s_catalog_running && tasks.empty());
    puts("Radio station page: pause/resume, previous station, categories, regions, slow and abandoned requests, retry, phone, exit PASS");
}
'''

with tempfile.TemporaryDirectory(prefix='radio-page-') as tmp:
    src = Path(tmp) / 'page.cc'
    exe = Path(tmp) / 'page'
    src.write_text(prelude + state + keys + handler + checks, encoding='utf-8')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g',
                    '-I' + str(ROOT / 'tests/registry_mocks'), '-I' + str(ROOT / 'components/bsp/include'),
                    '-I' + str(ROOT / 'main'), str(src), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
