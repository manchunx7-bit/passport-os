#include "apps/radio/app_radio.h"
#include "apps/radio/radio_ui.h"
#include "apps/radio/radio_player.h"
#include "apps/radio/radio_catalog.h"
#include "apps/radio/radio_library.h"
#include "phone_relay/phone_relay.h"
#include "apps/home/home_profile.h"
#include "voice_intent.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wifi_manager.h"
#include "ssid_manager.h"
#include "bsp_display.h"
#include "bsp_button.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include <atomic>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <new>
#include "app_locale.h"

static const char *TAG = "app_radio";

namespace {

std::atomic<bool> s_radio_active{false};
std::atomic<bool> s_wifi_connected{false};
std::atomic<bool> s_ui_alive{false};
std::atomic<bool> s_player_ready{false};
// Reserve before task creation so concurrent Wi-Fi/start paths own one worker.
std::atomic<bool> s_catalog_running{false};
std::atomic<bool> s_catalog_cancel{false};
// One successful city search per Radio session. Outdoor Wi-Fi drops and
// returns often; re-running the search on every reconnect stopped playback
// for several seconds each time.
std::atomic<bool> s_catalog_installed{false};
SemaphoreHandle_t s_catalog_commit = nullptr;
// The input task, the directory workers and app stop share the menu and the
// pending start under s_catalog_commit. No HTTP request or decoder wait runs
// under that mutex.
radio_library::Menu s_library;
std::atomic<bool> s_page_cancel{false};
// Playback the listener asked for while a directory request still holds the
// network and memory; it starts as soon as that worker ends.
std::atomic<bool> s_play_pending{false};
// Xiaozhi voice request for this session (heap; the catalog worker takes it).
std::atomic<voice_intent::Request *> s_voice{nullptr};
// Voice "stop after N minutes": pauses (never powers off, unlike the settings
// sleep timer). The task waits for app stop after firing, so its handle stays
// valid for the notification that ends it.
TaskHandle_t s_stop_task = nullptr;
std::atomic<bool> s_stop_running{false};

void stop_worker(void *arg) {
    const uint32_t minutes = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(minutes * 60000u)) && s_radio_active.load()) {
        ESP_LOGI(TAG, "Voice stop timer: pausing after %u min", (unsigned)minutes);
        radio_player_set_playing(false);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    s_stop_running.store(false);
    vTaskDelete(nullptr);
}

void end_stop_timer() {
    if (!s_stop_running.load()) return;
    xTaskNotifyGive(s_stop_task);
    for (int waited = 0; s_stop_running.load() && waited < 500; waited += 10) vTaskDelay(pdMS_TO_TICKS(10));
}

// Input task only: the QR page is on screen.
bool s_phone_page = false;

// Playing, or about to be once the directory worker ends.
bool listening() { return radio_player_is_playing() || s_play_pending.load(); }

void play_now() {
    if (s_catalog_running.load()) {
        s_play_pending.store(true);
        radio_ui_set_playback(RadioPlaybackState::Connecting, PASSPORT_TR("正在准备播放", "正在準備播放"));
    } else {
        radio_player_set_playing(true);
    }
}

void pause_now() {
    radio_player_remember_heard();
    s_play_pending.store(false);
    radio_player_set_playing(false);
}

bool open_phone_page() {
    const std::string ip = WifiManager::GetInstance().GetIpAddress();
    if (!s_wifi_connected.load() && !WifiManager::GetInstance().IsConnected()) return false;
    if (ip.empty() || !phone_relay::start()) return false;  // stays on in every app until switched off
    s_phone_page = true;
    radio_ui_show_phone(("http://" + ip + ":8080/").c_str());
    play_now();
    return true;
}

void close_phone_page(bool stop_relay) {
    s_phone_page = false;
    if (stop_relay) phone_relay::stop();
    radio_ui_show_main();
}

bool catalog_cancelled() { return s_catalog_cancel.load() || !s_radio_active.load(); }
bool page_cancelled() { return catalog_cancelled() || s_page_cancel.load(); }

void show_library() {
    radio_library::View view{};
    s_library.phone_on = phone_relay::active();
    s_library.render(view);
    radio_ui_show_library(view);
}

void page_worker(void *);
void start_page() {
    s_page_cancel.store(false);
    s_catalog_running.store(true);
    if (xTaskCreate(page_worker, "radio_page", 6144, nullptr, 5, nullptr) == pdPASS) return;
    s_catalog_running.store(false);
    s_library.finish(nullptr);
    show_library();
}

// Ends a directory worker, with s_catalog_commit held: what the listener asked
// for meanwhile runs now. The city search and page requests never overlap.
void directory_idle() {
    s_catalog_running.store(false);
    if (catalog_cancelled()) return;
    if (s_library.loading) start_page();
    else if (s_play_pending.exchange(false)) radio_player_set_playing(true);
}

void page_worker(void *) {
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    const auto query = s_library.query;
    xSemaphoreGive(s_catalog_commit);
    std::unique_ptr<RadioDirectoryPage> page;
    if (!page_cancelled() && radio_player_wait_idle(2000) && !page_cancelled()) {
        page.reset(new (std::nothrow) RadioDirectoryPage{});
        if (page && !radio_catalog_page(query, *page, page_cancelled)) page.reset();
    }
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    if (!page_cancelled() && s_ui_alive.load() && s_library.loading) {
        s_library.finish(std::move(page));
        show_library();
    }
    page.reset();  // FreeRTOS task deletion does not unwind local objects.
    directory_idle();
    xSemaphoreGive(s_catalog_commit);
    vTaskDelete(nullptr);
}

// First station whose name contains the spoken keywords, else the top one.
std::size_t voice_station(const RadioStation *stations, std::size_t count, const char *keywords) {
    if (keywords && keywords[0])
        for (std::size_t i = 0; i < count; ++i)
            if (radio_catalog_station_matches(stations[i].name, keywords)) return i;
    return 0;
}

void catalog_worker(void *arg) {
    (void)arg;
    ESP_LOGI(TAG, "Starting shared city station catalog search...");
    constexpr std::size_t kDiscoveryCapacity = 8;
    // Release the live decoder/TLS working set before directory HTTP/cJSON.
    radio_player_set_playing(false);
    // Not "paused": playback resumes by itself once the catalog is installed.
    if (s_play_pending.load())
        radio_ui_set_playback(RadioPlaybackState::Connecting, PASSPORT_TR("正在查找本地电台", "正在搜尋本地電台"));
    if (!radio_player_wait_idle(2000) || catalog_cancelled()) {
        // A timed-out decoder/TLS worker still owns its memory. Do not overlap
        // it with another HTTP connection, and leave normal playback retryable.
        xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
        directory_idle();
        xSemaphoreGive(s_catalog_commit);
        ESP_LOGW(TAG, "Catalog deferred: player has not released stream resources");
        vTaskDelete(nullptr);
        return;
    }
    auto *stations = static_cast<RadioStation *>(
        std::calloc(kDiscoveryCapacity, sizeof(RadioStation)));
    if (!stations) {
        xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
        directory_idle();
        xSemaphoreGive(s_catalog_commit);
        ESP_LOGE(TAG, "Unable to allocate station catalog");
        vTaskDelete(nullptr);
        return;
    }
    voice_intent::Request *voice = s_voice.exchange(nullptr);
    const bool station_search = voice && voice->radio_station_only;
    RadioLocation preferred = {}, loc = {};
    std::size_t found = 0;
    if (station_search) {
        found = radio_catalog_search_station(voice->detail, stations, kDiscoveryCapacity,
                                             &loc, catalog_cancelled);
    } else {
        if (voice) {
            // A spoken city replaces the profile city for this session only.
            // The tool limits the name to this field; preferred is zero-filled.
            std::memcpy(preferred.city, voice->name,
                        std::min(std::strlen(voice->name), sizeof(preferred.city) - 1));
            std::snprintf(preferred.country_code, sizeof(preferred.country_code), "CN");
        } else {
            home_profile_t profile;
            home_profile_get(&profile);
            std::snprintf(preferred.city, sizeof(preferred.city), "%s", profile.city);
            std::snprintf(preferred.region, sizeof(preferred.region), "%s", profile.region);
            std::snprintf(preferred.search_city, sizeof(preferred.search_city), "%s", profile.radio_city);
            std::snprintf(preferred.country_code, sizeof(preferred.country_code), "%s", profile.country_code);
        }
        found = radio_catalog_discover_location(preferred, stations, kDiscoveryCapacity,
                                                &loc, catalog_cancelled, voice ? voice->detail : nullptr);
    }
    // Serialize installation/start with stop; no late playback in the next app.
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    const bool alive = !catalog_cancelled() && s_ui_alive.load();
    if (alive && found > 0) {
        ESP_LOGI(TAG, "Location detected: %s (%s), found %u stations", loc.city, loc.region, (unsigned)found);
        radio_ui_set_location(loc.city);
        // A station picked on the page meanwhile beats the voice request.
        if (voice && !s_catalog_installed.load() && !s_library.visible()) {
            radio_player_replace_stations(stations, found);
            radio_player_set_station(voice_station(stations, found, voice->detail));
        } else {
            radio_player_replace_stations_resuming(stations, found);
        }
        s_catalog_installed.store(true);
        s_library.local_count = radio_player_local_count();
    }
    if (alive && !voice) s_library.home_region = radio_region_index(loc.region, loc.city);
    const bool not_found = alive && !found && station_search;
    if (not_found) s_play_pending.store(false);
    delete voice;
    std::free(stations);
    if (not_found) radio_ui_set_playback(RadioPlaybackState::Error, PASSPORT_TR("没有找到匹配的电台", "沒有找到符合的電台"));
    if (alive && s_library.visible()) {
        s_library.cursor = std::min(s_library.cursor, std::max<std::size_t>(s_library.count(), 1) - 1);
        show_library();
    }
    // Start the decoder only after directory HTTP/cJSON is released.
    directory_idle();
    xSemaphoreGive(s_catalog_commit);
    vTaskDelete(nullptr);
}

void start_catalog() {
#ifdef PASSPORT_RADIO_HLS_TEST
    // Keep the known test matrix visible; city discovery would replace it.
    radio_ui_set_location(PASSPORT_TR("全球电台测试", "全球電台測試"));
    radio_player_set_playing(true);
    return;
#endif
    if (!s_catalog_commit) return;
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    bool idle = false;
    // Reserve before task creation; a fast worker cannot leave a stale handle.
    if (!s_radio_active.load() || !s_player_ready.load() || s_catalog_installed.load() ||
        !s_catalog_running.compare_exchange_strong(idle, true)) {
        xSemaphoreGive(s_catalog_commit);
        return;
    }
    s_catalog_cancel.store(false);
    // Wi-Fi may come up while the station page is open: search, but stay paused.
    s_play_pending.store(!s_library.visible());
    if (xTaskCreate(catalog_worker, "radio_cat", 6144, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create catalog task");
        directory_idle();
    }
    xSemaphoreGive(s_catalog_commit);
}

void open_library() {
    s_library.open(radio_player_local_count());
    show_library();
}

void library_key(uint8_t btn, app_btn_event_t event) {
    using namespace radio_library;
    if (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN) {
        const int step = event == BTN_EVT_LONG ? static_cast<int>(View::kRows) : 1;
        s_library.move(btn == BSP_BTN_UP ? -step : step);
    } else if (btn == BSP_BTN_OK && event == BTN_EVT_CLICK) {
        switch (s_library.select()) {
            case Action::Load:
                // An abandoned request still winding down starts this one when it ends.
                if (s_catalog_running.load()) s_page_cancel.store(true);
                else start_page();
                break;
            case Action::Play: {
                const auto screen = s_library.screen;
                const auto bank = screen == Screen::Local ? RadioBank::Local :
                                  screen == Screen::Featured ? RadioBank::Featured : RadioBank::Online;
                const auto index = bank == RadioBank::Featured ?
                                   s_library.featured(s_library.cursor) : s_library.cursor;
                if (!radio_player_choose(bank, index, s_library.result)) break;
                s_catalog_installed.store(true);
                [[fallthrough]];
            }
            case Action::Resume:
                s_library.screen = Screen::Player;
                s_library.result.reset();
                radio_ui_show_main();
                play_now();
                return;
            case Action::Phone:
                if (open_phone_page()) {
                    s_library.screen = Screen::Player;
                    return;
                }
                s_library.notice = PASSPORT_TR("暂时无法开启，请检查网络", "暫時無法開啟，請檢查網路");
                break;
            default: break;
        }
    }
    show_library();
}

bool library_back() {
    if (!s_catalog_commit || !s_radio_active.load()) return false;
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    const bool consumed = s_library.visible();
    if (consumed) {
        if (s_library.loading) s_page_cancel.store(true);
        s_library.back();
        if (s_library.visible()) show_library();
        else radio_ui_show_main();
    }
    xSemaphoreGive(s_catalog_commit);
    return consumed;
}

void on_wifi_event(WifiEvent event, const std::string &data) {
    if (!s_radio_active.load()) return;

    if (event == WifiEvent::Connected) {
        ESP_LOGI(TAG, "Wi-Fi connected: %s", data.c_str());
        s_wifi_connected.store(true);
        radio_ui_set_network(true, (PASSPORT_TR("已连接: ", "已連線: ") + data).c_str());
        if (!s_player_ready.load()) return;
        radio_player_set_network(true);

        start_catalog();
    } else if (event == WifiEvent::Disconnected) {
        ESP_LOGI(TAG, "Wi-Fi disconnected: %s", data.c_str());
        s_wifi_connected.store(false);
        radio_ui_set_network(false, PASSPORT_TR("Wi-Fi已断开", "Wi-Fi 已斷線"));
        if (s_player_ready.load()) radio_player_set_network(false);
    }
}

} // namespace

void radio_app_init(void) {
    ESP_LOGI(TAG, "Initializing Radio App subsystems...");
    radio_ui_init();
    static StaticSemaphore_t catalog_commit_storage;
    s_catalog_commit = xSemaphoreCreateMutexStatic(&catalog_commit_storage);
}

void radio_app_start(void) {
    ESP_LOGI(TAG, "Starting Radio App...");
    if (s_radio_active.load()) {
        ESP_LOGW(TAG, "Radio App is already active");
        return;
    }
    const voice_intent::Request request = voice_intent::take(APP_ID_RADIO);
    if (request.source == voice_intent::Source::Radio) {
        delete s_voice.exchange(new (std::nothrow) voice_intent::Request(request));
        if (request.stop_minutes) {
            end_stop_timer();
            s_stop_running.store(true);
            if (xTaskCreate(stop_worker, "radio_stop", 2048,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(request.stop_minutes)), 4,
                            &s_stop_task) != pdPASS) s_stop_running.store(false);
        }
    }
    // 1. 显示 Radio UI 界面
    // The Settings Wi-Fi picker borrows this screen and deletes it on close,
    // while init runs only once per boot: recreate it, or show_main() would
    // return early and leave the panel on the previous app's image.
    radio_ui_init();
    radio_ui_show_main();
    radio_ui_set_volume(radio_player_volume());
    if (!s_catalog_commit || s_catalog_running.load()) {
        s_ui_alive.store(true);
        radio_ui_set_playback(RadioPlaybackState::Error, PASSPORT_TR("目录仍在退出，请稍后重试", "目錄仍在結束，請稍後重試"));
        return;
    }

    // A previous bounded stop may have retained a slow stream worker to avoid
    // freeing decoder/I2S resources underneath it.  Finish that cleanup before
    // creating the next session; never allow two player owners to coexist.
    if (s_player_ready.load()) {
        if (!radio_player_deinit(2000)) {
            s_radio_active.store(false);
            s_ui_alive.store(true);
            radio_ui_set_playback(RadioPlaybackState::Error,
                                  PASSPORT_TR("上次音频仍在退出，请稍后重试", "上次音訊仍在結束，請稍後重試"));
            ESP_LOGE(TAG, "Previous player worker is still alive; refusing a second owner");
            return;
        }
        s_player_ready.store(false);
    }

    if (!radio_player_init()) {
        s_player_ready.store(false);
        s_radio_active.store(false);
        s_ui_alive.store(true);
        radio_ui_set_playback(RadioPlaybackState::Error, PASSPORT_TR("内存不足，音频启动失败", "記憶體不足，音訊啟動失敗"));
        return;
    }
    s_player_ready.store(true);
    s_play_pending.store(false);
    s_library = {};
    s_catalog_cancel.store(false);
    s_catalog_installed.store(false); // stations were reset to presets above
    s_radio_active.store(true);
    s_ui_alive.store(true);
    radio_player_set_playing(false);

    // 2. 挂接全局 Wi-Fi 事件回调
    WifiManager::GetInstance().SetEventCallback(on_wifi_event);
    if (!WifiManager::GetInstance().IsConnected()) {
        ESP_LOGI(TAG, "Wi-Fi not connected yet, checking station...");
        if (!SsidManager::GetInstance().GetSsidList().empty()) {
            radio_ui_set_network(false, PASSPORT_TR("正在连接网络...", "正在連線網路..."));
            WifiManager::GetInstance().StartStation();
        } else {
            radio_ui_set_playback(RadioPlaybackState::Error, PASSPORT_TR("请在手机设置中配网", "請在手機設定中配網"));
        }
    } else {
        radio_ui_set_network(true, PASSPORT_TR("Wi-Fi已连接", "Wi-Fi 已連線"));
        radio_player_set_network(true);
        start_catalog();
    }

    // 3. 目录查询释放 HTTP/cJSON 内存后再启动播放。
}

bool radio_app_prepare_stop(void) {
    // Match catalog installation's lock: it must not resume playback after
    // this cancellation has stopped the player.
    if (s_catalog_commit) xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    s_catalog_cancel.store(true);
    if (s_radio_active.exchange(false) && s_player_ready.load()) pause_now();
    s_phone_page = false;
    if (s_catalog_commit) xSemaphoreGive(s_catalog_commit);
    if (s_catalog_running.load()) return false;
    if (s_player_ready.load()) {
        if (!radio_player_deinit(0)) return false;
        s_player_ready.store(false);
    }
    return true;
}

void radio_app_stop(void) {
    ESP_LOGI(TAG, "Stopping Radio App (keeping global Wi-Fi active)...");
    if (s_catalog_commit) xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    s_catalog_cancel.store(true);
    s_radio_active.store(false);
    if (s_catalog_commit) xSemaphoreGive(s_catalog_commit);
    s_phone_page = false;

    // 1. 停止播放并等待拉流线程退出
    if (s_player_ready.load()) {
        pause_now();
        radio_player_wait_idle(3500);
    }

    // 2. 2026-09-13 修复(C2):目录任务**必须 join**。原来只置标志就返回,
    //    任务还占着 6144B 栈 + 24KB 响应缓冲(单次 HTTP 最长 5s),紧接着进
    //    小智/语音时极易分配失败。这里等 5s 上界,超时也不 vTaskDelete
    //    (它可能正持堆锁),只记日志由它自行退出。
    s_ui_alive.store(false);
    end_stop_timer();
    int waited_ms = 0;
    while (s_catalog_running.load() && waited_ms < 5000) {
        vTaskDelay(pdMS_TO_TICKS(50));
        waited_ms += 50;
    }
    if (s_catalog_running.load()) {
        ESP_LOGW(TAG, "catalog task still running after 5s; left to exit by itself");
    }

    // An unused voice request (no catalog ran) must not apply to a later visit.
    if (!s_catalog_running.load()) delete s_voice.exchange(nullptr);

    // No late page completion may publish results after cancellation.
    if (s_catalog_commit) {
        xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
        s_library = {};
        xSemaphoreGive(s_catalog_commit);
    }

    // 3. 移除事件回调，保留全局 Wi-Fi 连接
    WifiManager::GetInstance().SetEventCallback(nullptr);

    // 4. Radio is a session, not a boot-lifetime service. Release the 7KB
    // stream task, decoder registry, codec objects and I2S DMA before the next
    // app (especially Xiaozhi) tries to allocate a large contiguous block.
    if (s_player_ready.load()) {
        if (radio_player_deinit(5000)) s_player_ready.store(false);
    }

    // 5. Restore the app-wide balanced setting after the stream owner exits.
    WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::BALANCED);

    // 6. 隐藏 Radio UI 并暂停高频定时器
    radio_ui_hide();

    ESP_LOGI(TAG, "Radio App stopped. free=%u largest=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

namespace {

void handle_key(uint8_t btn, app_btn_event_t event) {
    if (s_phone_page) {
        if (event == BTN_EVT_LONG && btn == BSP_BTN_UP) close_phone_page(true);
        else if (event == BTN_EVT_CLICK && btn == BSP_BTN_OK) close_phone_page(false);
        else if (event == BTN_EVT_CLICK) radio_player_select_relative(btn == BSP_BTN_UP ? 1 : -1);
        return;
    }
    if (s_library.visible()) {
        library_key(btn, event);
        return;
    }
    if (event == BTN_EVT_CLICK) {
        if (btn == BSP_BTN_OK) {
            // Pausing shows the station page with "resume" selected, so
            // pressing OK twice still pauses and plays.
            if (listening()) {
                pause_now();
                open_library();
            } else play_now();
        } else if (listening()) {
            // "+" 下一电台，"-" 上一电台
            radio_player_select_relative(btn == BSP_BTN_UP ? 1 : -1);
        } else {
            open_library();
        }
        return;
    }
    if (btn == BSP_BTN_OK) return;
    if (btn == BSP_BTN_UP) {
        // Keep a lost headphone connection private until the listener explicitly
        // switches back. Stopping the relay releases wait_phone on the same station.
        if (radio_player_waiting_for_phone()) {
            phone_relay::stop();
            return;
        }
        // Volume has no use while paused, so the same gesture opens phone listening.
        if (!listening()) {
            open_phone_page();
            return;
        }
    }
    const int cur = radio_player_volume();
    const int next = std::clamp(cur + (btn == BSP_BTN_UP ? 10 : -10), 0, 100);
    radio_player_set_volume(static_cast<uint8_t>(next));
    ESP_LOGI(TAG, "Radio volume: %d -> %d", cur, next);
}

}  // namespace

void radio_app_on_key(uint8_t btn, app_btn_event_t event, uint16_t mv) {
    (void)mv;
    if (!s_radio_active.load() || !s_player_ready.load() || !s_catalog_commit ||
        (event != BTN_EVT_CLICK && event != BTN_EVT_LONG)) return;
    xSemaphoreTake(s_catalog_commit, portMAX_DELAY);
    handle_key(btn, event);
    xSemaphoreGive(s_catalog_commit);
}

const passport_app_t g_radio_app = {
    .id = APP_ID_RADIO,
    .name = PASSPORT_TR("城市收音机", "城市收音機"),
    .en_name = "RADIO",
    .desc = PASSPORT_TR("收听城市网络电台\n上下换台，确定选台", "收聽城市網路電台\n上下換台，確定選台"),
    .tag = PASSPORT_TR("直连", "直連"),
    .theme_color = 0xFFB74D,
    .init = radio_app_init,
    .start = radio_app_start,
    .stop = radio_app_stop,
    .on_key = radio_app_on_key,
    .prepare_stop = radio_app_prepare_stop,
    .on_back = library_back,
    .key = "radio", .in_launcher = true, .openable = true, .toggleable = true,
    .streaming = true, .heap_largest_kb = 24, .heap_free_kb = 48,
};
