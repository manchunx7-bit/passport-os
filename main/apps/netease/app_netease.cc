// NetEase Cloud Music: QR login, playlists and sequential MP3 playback.
//
// One music task runs every network step in order, so the TLS session used
// for logged-in requests and the MP3 decoder never coexist. Its stack, the
// compressed FIFO and the model all live in the shared audio workspace.
#include "apps/app_base.h"
#include "launcher/app_registry.h"
#include "apps/netease/netease_api.h"
#include "apps/netease/netease_catalog.h"
#include "apps/netease/netease_lyrics.h"
#include "apps/netease/netease_model.h"
#include "apps/netease/netease_player.h"
#include "apps/netease/qq_music_session.h"
#include "apps/netease/qq_direct.h"
#include "apps/netease/qq_catalog_config.h"
#include "apps/netease/netease_ui.h"
#include "apps/netease/netease_url_cache.h"
#include "apps/netease/netease_voice_search.h"
#include "apps/xiaozhi/xiaozhi_store.h"
#include "audio_workspace.h"
#include "bsp_button.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "launcher/settings.h"
#include "bsp_audio.h"
#include "apps/reminders/reminder_service.h"
#include "wifi_manager.h"
#include "voice_intent.h"

#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>
#include "app_locale.h"

namespace netease {

namespace {

constexpr char kTag[] = "netease";
constexpr char kNs[] = "netease";
constexpr uint32_t kMusicStackBytes = 7168;  // matches netease_player.cc layout
constexpr uint32_t kMetaStackBytes = 6144;
constexpr unsigned kMaxConsecutiveFailures = 3;
constexpr int64_t kUrlLifetimeUs = 15LL * 60 * 1000 * 1000;
constexpr size_t kUrlBytes = 512;

static_assert(kMaxLists > kHomeEntries);

enum class Cmd : uint8_t { Boot, SkipLogin, Login, Logout, BackHome, OpenList, LoadPage, Play, Toggle, Next, Prev };
struct Command { Cmd cmd; uint16_t arg; };

std::atomic<bool> s_active{false};
std::atomic<bool> s_shutdown{false};
std::atomic<bool> s_interrupt{false};
std::atomic<bool> s_browse_cancel{false};
std::atomic<bool> s_task_running{false};
std::atomic<bool> s_meta_running{false};
std::atomic<uint16_t> s_meta_start{0};
QueueHandle_t s_queue = nullptr;
SemaphoreHandle_t s_lock = nullptr;
SemaphoreHandle_t s_stopped = nullptr;
TaskHandle_t s_task = nullptr;
UrlCache *s_urls = nullptr;
char *s_cookie = nullptr;  // "MUSIC_U=..." or empty
uint64_t s_uid = 0;
bool s_lists_pending = false; // voice startup defers personal lists until BackHome
Lyrics *s_lyrics = nullptr;
Cmd s_retry = Cmd::Boot;
char s_device_id[33] = "";
bool s_player_ready = false;
bool s_owner = false;  // this session acquired the workspace
voice_intent::Request *s_intent = nullptr;  // heap; taken at start, run once after boot
// Voice "stop after N minutes": the timer only raises flags; the music task
// pauses at its next check, exactly like a manual pause.
esp_timer_handle_t s_sleep_timer = nullptr;
std::atomic<bool> s_sleep_due{false};
int64_t s_started_us = 0;  // serial timing only

// RTC preserves the selected source across the launcher's clean software restart.
struct QqSelection {
    uint32_t checksum;
    Song song;
    char url[sizeof(Model::qq_url)];
};
RTC_NOINIT_ATTR QqSelection s_qq_saved;
portMUX_TYPE s_qq_lock = portMUX_INITIALIZER_UNLOCKED;
bool s_qq_checked = false;
constexpr uint64_t kPendingQqPlay = 0x5151504c;

// Continuous QQ playback: the list page a song was chosen from, shuffled without
// repeats, then the following pages (wrapping to page 1). Heap, QQ sessions only;
// only the music worker reads or writes it.
struct QqQueue {
    qq_catalog::Page rows;
    qq_catalog::Kind kind;
    char id[voice_intent::kNameBytes];  // playlist/region id, or a voice search query
    uint16_t page;    // 0 = no list (a single track from Studio repeats)
    uint16_t played;  // one bit per row
};
static_assert(qq_catalog::kPageSize <= 16);
QqQueue *s_qq_queue = nullptr;

uint32_t qq_checksum() {
    uint32_t hash = 2166136261u;
    auto add = [&](const void *data, size_t n) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        while (n--) hash = (hash ^ *bytes++) * 16777619u;
    };
    add(&s_qq_saved.song, sizeof(s_qq_saved.song));
    add(s_qq_saved.url, sizeof(s_qq_saved.url));
    return hash ? hash : 1;
}

void read_qq(Model &m) {
    init_qq_session();
    m.qq = true;
    portENTER_CRITICAL(&s_qq_lock);
    if (s_qq_saved.checksum && s_qq_saved.checksum == qq_checksum()) {
        if (s_qq_saved.song.id == kPendingQqPlay) {
            m.now = s_qq_saved.song;
            std::memcpy(m.qq_url, s_qq_saved.url, sizeof(m.qq_url));
            s_qq_saved.song.id = 0;
            s_qq_saved.checksum = qq_checksum();
        }
    }
    portEXIT_CRITICAL(&s_qq_lock);
}

int elapsed_ms() { return static_cast<int>((esp_timer_get_time() - s_started_us) / 1000); }

bool shutting_down() { return s_shutdown.load(std::memory_order_acquire); }
bool browse_cancelled() { return shutting_down() || s_browse_cancel.load(std::memory_order_acquire); }
// Any queued command ends the current step (playback, preparation) promptly.
bool interrupted() {
    return shutting_down() || reminders::sound_pending() || s_interrupt.load(std::memory_order_acquire) ||
           s_sleep_due.load(std::memory_order_acquire) ||
           (s_queue && uxQueueMessagesWaiting(s_queue) > 0);
}
bool login_cancelled() { return browse_cancelled() || (s_queue && uxQueueMessagesWaiting(s_queue) > 0); }

// Model writes from the music task. Keep these short; the UI timer reads them.
struct Guard {
    bool ok;
    Guard() : ok(model_lock()) {}
    ~Guard() { if (ok) { ++model().revision; model_unlock(); } }
};

void show_message(const char *text, bool retry, Cmd retry_cmd = Cmd::Boot) {
    Guard g;
    if (s_browse_cancel.load()) return;
    Model &m = model();
    std::snprintf(m.message, sizeof(m.message), "%s", text);
    m.can_retry = retry;
    m.page_id = Page::Message;
    s_retry = retry_cmd;
}

void set_note(const char *text) {
    Guard g;
    std::snprintf(model().player_note, sizeof(model().player_note), "%s", text ? text : "");
}

bool post(Cmd cmd, uint16_t arg = 0, bool interrupt = false) {
    if (!s_queue || shutting_down()) return false;
    if (interrupt) s_interrupt.store(true, std::memory_order_release);
    const Command c{cmd, arg};
    return xQueueSend(s_queue, &c, 0) == pdTRUE;
}

// Interruptible sleep for the music task.
bool nap(uint32_t ms, bool stop_on_command) {
    for (uint32_t waited = 0; waited < ms; waited += 100) {
        if (shutting_down() || (stop_on_command && uxQueueMessagesWaiting(s_queue))) return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return !shutting_down();
}

bool wait_wifi() {
    if (WifiManager::GetInstance().IsConnected()) return true;
    show_message(PASSPORT_TR("Wi-Fi 未连接，正在等待网络", "Wi-Fi 未連線，正在等待網路"), false);
    while (!WifiManager::GetInstance().IsConnected() && !browse_cancelled()) {
        if (!nap(500, false)) return false;
    }
    return !browse_cancelled();
}

// A router drop takes several seconds to reassociate. Wait for Wi-Fi (at most
// 60 s; any key ends the wait) before spending a playback retry, instead of
// pausing on "网络中断" while the link is still coming back.
bool wait_wifi_back() {
    for (uint32_t waited = 0; !WifiManager::GetInstance().IsConnected() && waited < 60000; waited += 500) {
        if (waited == 0) set_note(PASSPORT_TR("等待网络恢复", "等待網路恢復"));
        if (!nap(500, true)) break;
    }
    return WifiManager::GetInstance().IsConnected();
}

const char *network_text(Result r) {
    switch (r) {
    case Result::NoMemory: return PASSPORT_TR("内存暂时不足 · 确定重试", "記憶體暫時不足 · 確定重試");
    case Result::Api: return PASSPORT_TR("网易云返回错误 · 确定重试", "網易雲傳回錯誤 · 確定重試");
    default: return PASSPORT_TR("网络错误 · 确定重试", "網路錯誤 · 確定重試");
    }
}

// ---- lists ------------------------------------------------------------------

void load_lists(bool personal = true) {
    size_t n = 0;
    Playlist favorites{};
    {
        // The UI only reads lists[0, list_count); fill them while it is 0.
        Guard g;
        model().list_count = 0;
        model().open_list = -1;
    }
    if (personal && s_cookie[0] && s_uid) {
        show_message(PASSPORT_TR("正在加载歌单", "正在載入歌單"), false);
        const Result r = user_playlists(s_cookie, s_uid, model().lists + kHomeEntries,
                                       kMaxLists - kHomeEntries, &n, &favorites, browse_cancelled);
        if (r != Result::Ok) {
            if (r != Result::Cancelled) show_message(network_text(r), true, Cmd::Boot);
            return;
        }
    }
    Guard g;
    if (browse_cancelled()) return;
    Model &m = model();
    fill_home_entries(m.lists, favorites);
    m.list_count = static_cast<uint8_t>(n + kHomeEntries);
    m.list_selected = 0;
    m.page_id = Page::Lists;
    s_lists_pending = !personal && s_cookie[0] && s_uid;
    ESP_LOGI(kTag, "Home lists ready: +%d ms (%u lists)", elapsed_ms(), static_cast<unsigned>(m.list_count));
}

void forget_login() {
    s_lists_pending = false;
    if (s_urls) s_urls->clear();
    store_erase(kNs, "cookie");
    store_erase(kNs, "uid");
    s_cookie[0] = 0;
    s_uid = 0;
    Guard g;
    model().logged_in = false;
    model().nickname[0] = 0;
}

bool finish_login(bool personal_lists = true) {
    char nick[sizeof(Model::nickname)];
    uint64_t uid = 0;
    const Result r = account(s_cookie, &uid, nick, sizeof(nick), browse_cancelled);
    ESP_LOGI(kTag, "Account check done: +%d ms (%s)", elapsed_ms(), result_text(r));
    if (r == Result::Api) {
        forget_login();
        return false;
    }
    if (r != Result::Ok) {
        if (r != Result::Cancelled) show_message(network_text(r), true, Cmd::Boot);
        return true;  // keep the cookie; the network may come back
    }
    s_uid = uid;
    char text[24];
    std::snprintf(text, sizeof(text), "%" PRIu64, uid);
    store_set_string(kNs, "uid", text);
    {
        Guard g;
        model().logged_in = true;
        std::snprintf(model().nickname, sizeof(model().nickname), "%s", nick);
    }
    load_lists(personal_lists);
    return true;
}

void login_flow() {
    for (unsigned code_round = 0; code_round < 5 && !browse_cancelled(); ++code_round) {
        char key[64];
        const Result r = qr_key(key, sizeof(key), login_cancelled);
        if (r == Result::Cancelled) return;
        if (r != Result::Ok) { show_message(network_text(r), true, Cmd::Login); return; }
        {
            Guard g;
            if (browse_cancelled()) return;
            Model &m = model();
            // chainId ties the scan to this device's PC-client login.
            std::snprintf(m.qr_url, sizeof(m.qr_url), "https://music.163.com/login?codekey=%s&chainId=v1_%s_pc_login_%lld",
                          key, s_device_id, static_cast<long long>(esp_timer_get_time() / 1000 + 1700000000000LL));
            std::snprintf(m.login_status, sizeof(m.login_status), PASSPORT_TR("等待扫码", "等待掃碼"));
            m.page_id = Page::Login;
        }
        unsigned errors = 0;
        // A code lives about two minutes; 800 ends it earlier.
        for (unsigned poll = 0; poll < 60; ++poll) {
            if (!nap(3000, true)) return;
            int code = 0;
            const Result p = qr_poll(key, &code, s_cookie, kCookieBytes, login_cancelled);
            if (p == Result::Cancelled) return;
            if (p == Result::Api && code == 803) {
                // The code is spent once confirmed; polling it again looks abusive.
                show_message(PASSPORT_TR("已确认但未取到登录信息 · 确定重试", "已確認但未取得登入資訊 · 確定重試"), true, Cmd::Login);
                return;
            }
            if (p == Result::Api && code == 8821) {
                // Polling the same code again only repeats the refusal.
                show_message(PASSPORT_TR("扫码登录被网易云拦截 · 确定重试", "掃碼登入被網易雲攔截 · 確定重試"), true, Cmd::Login);
                return;
            }
            if (p != Result::Ok) {
                if (++errors > 5) { show_message(network_text(p), true, Cmd::Login); return; }
                continue;
            }
            errors = 0;
            if (code == 800) {
                Guard g;
                std::snprintf(model().login_status, sizeof(model().login_status), PASSPORT_TR("二维码已过期，正在刷新", "QR Code 已過期，正在更新"));
                break;
            }
            if (code == 802) {
                Guard g;
                std::snprintf(model().login_status, sizeof(model().login_status), PASSPORT_TR("已扫码，请在手机上确认", "已掃碼，請在手機上確認"));
            }
            if (code == 803) {
                store_set_string(kNs, "cookie", s_cookie);
                show_message(PASSPORT_TR("登录成功，正在加载", "登入成功，正在載入"), false);
                if (!finish_login()) show_message(PASSPORT_TR("登录失败 · 确定重试", "登入失敗 · 確定重試"), true, Cmd::Login);
                return;
            }
        }
    }
    show_message(PASSPORT_TR("二维码已过期 · 确定刷新", "QR Code 已過期 · 確定更新"), true, Cmd::Login);
}

// Stable random id for the PC-client login fields.
void load_device_id() {
    std::string id = store_get_string(kNs, "device", "");
    if (id.size() != 32) {
        char hex[33];
        for (int i = 0; i < 32; i += 8) std::snprintf(hex + i, 9, "%08lX", static_cast<unsigned long>(esp_random()));
        id = hex;
        store_set_string(kNs, "device", id);
    }
    std::snprintf(s_device_id, sizeof(s_device_id), "%s", id.c_str());
    set_device_id(s_device_id);
}

void boot() {
    load_device_id();
    if (!wait_wifi()) return;
    const std::string saved = store_get_string(kNs, "cookie", "");
    if (saved.size() >= kCookieBytes) store_erase(kNs, "cookie");
    std::snprintf(s_cookie, kCookieBytes, "%s", saved.size() < kCookieBytes ? saved.c_str() : "");
    // Search and daily recommendations don't use the user's playlist index.
    // Keep account validation, then go straight to the requested queue.
    const bool personal_lists = !s_intent ||
        (s_intent->source != voice_intent::Source::Search && s_intent->source != voice_intent::Source::Daily);
    if (s_cookie[0]) {
        show_message(PASSPORT_TR("正在登录网易云", "正在登入網易雲"), false);
        if (finish_login(personal_lists)) return;
    }
    load_lists(personal_lists);
}

// ---- tracks -----------------------------------------------------------------

// Writes model().page directly: the UI ignores it while page_count is 0, and
// only this task or the single page task (never both) fills it.
void fetch_page(uint16_t start) {
    uint64_t ids[kPageSize];
    size_t n = 0;
    {
        Guard g;
        Model &m = model();
        if (start >= m.track_count) return;
        n = m.track_count - start < kPageSize ? m.track_count - start : kPageSize;
        std::memcpy(ids, m.ids + start, n * sizeof(uint64_t));
        m.page_loading = true;
        m.page_count = 0;
    }
    const Result r = song_details(ids, n, model().page, browse_cancelled);
    Guard g;
    Model &m = model();
    m.page_loading = false;
    if (r != Result::Ok) return;
    m.page_start = start;
    m.page_count = static_cast<uint8_t>(n);
}

void meta_task(void *) {
    fetch_page(s_meta_start.load());
    s_meta_running.store(false, std::memory_order_release);
    vTaskDelete(nullptr);
}

// Fisher-Yates over ids[first, n) and, when given, the matching display rows.
void shuffle_tracks(uint64_t *ids, Song *rows, size_t first, size_t n) {
    for (size_t i = n; i > first + 1; --i) {
        const size_t j = first + esp_random() % (i - first);
        std::swap(ids[i - 1], ids[j]);
        if (rows) std::swap(rows[i - 1], rows[j]);
    }
}

void open_list(uint16_t index, bool shuffle = false) {
    uint64_t id = 0;
    PlaylistKind kind = PlaylistKind::Playlist;
    bool needs_login = false;
    {
        Guard g;
        Model &m = model();
        if (index >= m.list_count) return;
        kind = m.lists[index].kind;
        needs_login = kind != PlaylistKind::Playlist && !m.logged_in;
        if (m.open_list == static_cast<int8_t>(index) && m.track_count &&
            (kind != PlaylistKind::Daily || m.session || m.paused)) {
            m.page_id = Page::Tracks;
            return;
        }
        id = m.lists[index].id;
        m.now_index = -1;
        m.paused = false;
        m.player_note[0] = 0;
    }
    if (needs_login) { login_flow(); return; }
    if (kind == PlaylistKind::Favorites && !id) {
        show_message(PASSPORT_TR("未找到喜欢的歌单 · 确定重试", "找不到喜歡的歌單 · 確定重試"), true, Cmd::Boot);
        return;
    }
    show_message(PASSPORT_TR("正在加载歌曲", "正在載入歌曲"), false);
    size_t n = 0;
    const Result r = kind == PlaylistKind::Daily
        ? daily_songs(s_cookie, model().ids, kMaxTracks, &n, browse_cancelled)
        : playlist_tracks(s_cookie, id, model().ids, kMaxTracks, &n, browse_cancelled);
    if (browse_cancelled()) return;
    if (r != Result::Ok) {
        if (r != Result::Cancelled) show_message(network_text(r), true, Cmd::OpenList);
        Guard g;
        model().open_list = -1;
        model().track_count = 0;
        return;
    }
    // Before track_count is published: the UI does not read ids yet.
    if (shuffle) shuffle_tracks(model().ids, nullptr, 0, n);
    {
        Guard g;
        Model &m = model();
        m.open_list = static_cast<int8_t>(index);
        m.track_count = static_cast<uint16_t>(n);
        m.track_selected = n ? 1 : 0;
        m.page_count = 0;
        m.page_start = 0;
    }
    fetch_page(0);
    Guard g;
    if (browse_cancelled()) return;
    model().page_id = n ? Page::Tracks : Page::Message;
    if (!n) std::snprintf(model().message, sizeof(model().message), "%s",
                          kind == PlaylistKind::Daily ? PASSPORT_TR("暂时没有每日推荐", "暫時沒有每日推薦") : PASSPORT_TR("这个歌单是空的", "這個歌單是空的"));
    model().can_retry = false;
}

// ---- playback ---------------------------------------------------------------

struct Track {
    uint64_t id = 0;
    Song song{};
    char url[kUrlBytes]{};
    int64_t url_at = 0;
    bool downgraded = false;  // url was rewritten from https:// to http://
};

// The audio CDN normally serves plain HTTP too, which keeps TLS away from the
// decoder. Rewrites in place (no second 512 B buffer on the music stack).
void prefer_plain_http(Track &t) {
    t.downgraded = false;
    if (std::strncmp(t.url, "https://", 8) || !std::strstr(t.url, ".music.126.net/")) return;
    std::memmove(t.url + 4, t.url + 5, std::strlen(t.url + 5) + 1);
    t.downgraded = true;
}

void restore_https(Track &t) {
    const size_t n = std::strlen(t.url);
    if (!t.downgraded || n + 2 > sizeof(t.url)) return;
    std::memmove(t.url + 5, t.url + 4, n - 4 + 1);
    t.url[4] = 's';
    t.downgraded = false;
}

// Song detail, lyrics (both HTTP) then the play URL (HTTPS). Decoder is closed.
Result prepare(uint16_t index, Track &t) {
    player_reset_status();
    {
        Guard g;
        Model &m = model();
        if (index >= m.track_count) return Result::Api;
        t.id = m.ids[index];
        t.song = {};
        if (m.page_count && index >= m.page_start && index < m.page_start + m.page_count)
            t.song = m.page[index - m.page_start];
        m.now_index = static_cast<int16_t>(index);
        m.paused = false;
        m.now = t.song;
        m.now.id = t.id;
        m.lyrics_ready = false;
    }
    if (!t.song.name[0]) {
        const uint64_t id = t.id;
        if (song_details(&id, 1, &t.song, interrupted) == Result::Cancelled) return Result::Cancelled;
        Guard g;
        model().now = t.song;
        model().now.id = t.id;
    }
    // The UI does not read the lyric pool while lyrics_ready is false.
    lyric(t.id, *s_lyrics, interrupted);
    {
        Guard g;
        model().lyrics_ready = true;
    }
    bool trial = false;
    Result r = Result::Ok;
    const SongUrl *cached = s_urls ? s_urls->find(t.id, esp_timer_get_time()) : nullptr;
    if (!cached && s_urls) {
        uint64_t ids[UrlCache::kCount]{};
        size_t n = 0;
        {
            Guard g;
            const Model &m = model();
            for (int delta : {0, 1, -1}) {
                const auto id = m.ids[(index + m.track_count + delta) % m.track_count];
                bool duplicate = false;
                for (size_t i = 0; i < n; ++i) duplicate |= ids[i] == id;
                if (!duplicate) ids[n++] = id;
            }
        }
        s_urls->clear();
        r = song_urls(s_cookie, ids, n, s_urls->entries, interrupted);
        if (r == Result::Ok) s_urls->fetched_at = esp_timer_get_time();
        cached = s_urls->find(t.id, esp_timer_get_time());
    }
    if (cached) {
        std::snprintf(t.url, sizeof(t.url), "%s", cached->url);
        trial = cached->trial;
    } else if (!s_urls) r = song_url(s_cookie, t.id, t.url, sizeof(t.url), &trial, interrupted);
    else if (r == Result::Ok) r = Result::Api;
    t.url_at = esp_timer_get_time();
    if (r == Result::Ok) prefer_plain_http(t);
    if (r == Result::Ok && trial) set_note(PASSPORT_TR("非会员仅可试听片段", "非會員僅可試聽片段"));
    return r;
}

uint16_t step_index(uint16_t index, int delta) {
    uint16_t count;
    {
        Guard g;
        count = model().track_count;
    }
    if (!count) return 0;
    return static_cast<uint16_t>((index + count + delta) % count);
}

// Only called outside a playback session, after its HTTP worker/decoder join.
bool service_reminder_audio() {
    if (!reminders::sound_pending() || shutting_down()) return !shutting_down();
    player_deinit(); s_player_ready = false;
    reminders::play_music_notice(shutting_down);
    if (shutting_down()) return false;
    s_player_ready = player_init();
    if (!s_player_ready) {
        show_message(PASSPORT_TR("音频恢复失败，请退出后重新打开", "音訊恢復失敗，請離開後重新開啟"), false);
        s_shutdown = true; s_active = false;
        ESP_LOGE(kTag, "Audio could not resume after reminder; exit and reopen music");
    }
    return s_player_ready;
}

// Waits while paused. Returns the command that ends the pause.
bool wait_paused(Command &c) {
    {
        Guard g;
        model().paused = true;
    }
    for (;;) {
        if (shutting_down()) return false;
        if (!service_reminder_audio()) return false;
        if (xQueueReceive(s_queue, &c, pdMS_TO_TICKS(200)) != pdTRUE) continue;
        if (c.cmd == Cmd::LoadPage) { fetch_page(c.arg); continue; }
        s_interrupt.store(false, std::memory_order_release);
        s_sleep_due.store(false, std::memory_order_release);  // a timer that fired while paused is moot
        Guard g;
        model().paused = false;
        return true;
    }
}

void dispatch(const Command &c);

void play_from(uint16_t index) {
    Track t;
    unsigned failures = 0, prepare_retries = 0;
    set_note(nullptr);
    {
        Guard g;
        model().page_id = Page::Player;
    }
    // A track command retargets this loop; anything else leaves playback.
    // Never call play_from() recursively from here.
    const auto retarget = [&](const Command &c) {
        if (c.cmd == Cmd::Play) { index = c.arg; failures = 0; return true; }
        if (c.cmd == Cmd::Next || c.cmd == Cmd::Prev) {
            index = step_index(index, c.cmd == Cmd::Next ? 1 : -1);
            failures = 0;
            return true;
        }
        if (c.cmd == Cmd::Toggle) { failures = 0; return true; }
        {
            Guard g;
            model().now_index = -1;
            model().paused = false;
        }
        dispatch(c);
        return false;
    };
    while (!shutting_down()) {
        if (!service_reminder_audio()) return;
        s_interrupt.store(false, std::memory_order_release);
        {
            Guard g;
            Model &m = model();
            m.session = false;
        }
        const Result prepared = prepare(index, t);
        if (prepared == Result::Cancelled) {
            if (shutting_down()) return;
            Command c;
            if (s_sleep_due.load(std::memory_order_acquire)) {
                // Stop timer between tracks: pause; OK replays this track.
                set_note(PASSPORT_TR("定时已到，已暂停", "定時已到，已暫停"));
                if (!wait_paused(c)) return;
                set_note(nullptr);
                if (retarget(c)) continue;
                return;
            }
            if (xQueueReceive(s_queue, &c, pdMS_TO_TICKS(500)) != pdTRUE) continue;
            s_interrupt.store(false);
            if (c.cmd == Cmd::LoadPage) { fetch_page(c.arg); continue; }
            if (retarget(c)) continue;
            return;
        }
        if (prepared != Result::Ok) {
            ESP_LOGW(kTag, "Track %u unavailable (%s)", index, result_text(prepared));
            if (prepared == Result::Api && ++failures < kMaxConsecutiveFailures) {
                set_note(PASSPORT_TR("已跳过无法播放的歌曲", "已略過無法播放的歌曲"));
                index = step_index(index, 1);
                continue;
            }
            // One failed song-URL call (signal blip, momentary heap pressure) must not
            // stop a playlist: retry twice, after Wi-Fi is back, before pausing.
            if ((prepared == Result::Network || prepared == Result::NoMemory) && prepare_retries < 2) {
                ++prepare_retries;
                set_note(PASSPORT_TR("网络波动，正在重连", "網路不穩，正在重連"));
                if (nap(1500 * prepare_retries, true) && wait_wifi_back()) continue;
                if (shutting_down()) return;
            }
            set_note(prepared == Result::Api ? PASSPORT_TR("连续几首都无法播放", "連續幾首都無法播放") : network_text(prepared));
            Command c;
            if (!wait_paused(c)) return;
            if (retarget(c)) continue;
            return;
        }

        prepare_retries = 0;
        uint32_t offset = 0, total = 0;
        unsigned network_retries = 0;
        bool refreshed = false;
        for (;;) {
            PlayOutcome o{PlayEnd::Expired, offset, total, false};
            if (!t.url[0]) {
                if (s_urls) s_urls->clear();
                bool trial = false;
                refreshed = true;
                const Result r = song_url(s_cookie, t.id, t.url, sizeof(t.url), &trial, interrupted);
                if (r == Result::Ok) {
                    t.url_at = esp_timer_get_time();
                    prefer_plain_http(t);
                } else if (r == Result::Cancelled) {
                    o.end = PlayEnd::Interrupted;
                } else if (r == Result::Network || r == Result::NoMemory) {
                    o.end = PlayEnd::NetworkLost;  // transient: use the bounded network retries
                }
            }
            if (t.url[0]) {
                {
                    Guard g;
                    model().session = true;
                }
                o = play({t.url, offset, total, t.song.duration_ms, interrupted, "https://music.163.com/",
                          t.song.name, t.song.artist}, model().tasks);
                Guard g;
                model().session = false;
            }
            total = o.total_bytes;
            if (o.played) failures = 0;
            if (o.played && o.position > offset) {
                network_retries = 0;
                refreshed = false;
            }
            if (o.end == PlayEnd::Finished) {
                index = step_index(index, 1);
                break;
            }
            if (o.end == PlayEnd::Interrupted) {
                if (shutting_down()) return;
                if (reminders::sound_pending()) {
                    if (!service_reminder_audio()) return;
                    offset = o.position;
                    continue;
                }
                Command c;
                if (s_sleep_due.load(std::memory_order_acquire)) {
                    // The stop timer pauses exactly like the OK key, so OK resumes
                    // in place (refreshing an expired URL) after any delay.
                    set_note(PASSPORT_TR("定时已到，已暂停", "定時已到，已暫停"));
                    c = {Cmd::Toggle, 0};
                } else if (xQueueReceive(s_queue, &c, pdMS_TO_TICKS(500)) != pdTRUE) {
                    s_interrupt.store(false);
                    offset = o.position;
                    continue;
                }
                s_interrupt.store(false, std::memory_order_release);
                if (c.cmd == Cmd::Toggle) {
                    if (!wait_paused(c)) return;
                    set_note(nullptr);  // e.g. the stop timer's notice
                    if (c.cmd == Cmd::Toggle) {
                        offset = o.position;
                        // Old CDN URLs expire: refresh before resuming with Range.
                        if (esp_timer_get_time() - t.url_at > kUrlLifetimeUs) t.url[0] = 0;
                        continue;
                    }
                }
                if (c.cmd == Cmd::LoadPage) { fetch_page(c.arg); offset = o.position; continue; }
                if (retarget(c)) break;
                return;
            }
            if (o.end == PlayEnd::Expired && t.url[0] && t.downgraded) {
                // Some signed URLs are only valid over HTTPS.
                ESP_LOGW(kTag, "CDN refused plain HTTP; retrying over HTTPS");
                restore_https(t);
                offset = o.position;
                continue;
            }
            if (o.end == PlayEnd::Expired && !refreshed) {
                t.url[0] = 0;
                offset = o.position;
                continue;
            }
            if (o.end == PlayEnd::NetworkLost && network_retries < 3) {
                ++network_retries;
                set_note(PASSPORT_TR("网络波动，正在重连", "網路不穩，正在重連"));
                if (!nap(1500 * network_retries, true) && shutting_down()) return;
                offset = o.position;
                if (wait_wifi_back()) continue;
                if (shutting_down()) return;
            }
            if (o.end == PlayEnd::Failed && ++failures < kMaxConsecutiveFailures) {
                set_note(PASSPORT_TR("已跳过无法播放的歌曲", "已略過無法播放的歌曲"));
                index = step_index(index, 1);
                break;
            }
            // Out of retries, memory or connectivity: hold here until the user acts.
            set_note(!t.url[0] ? PASSPORT_TR("播放地址获取失败 · 确定重试", "播放位址取得失敗 · 確定重試") :
                     o.end == PlayEnd::PlaybackError ? PASSPORT_TR("音频播放中断 · 确定重试", "音訊播放中斷 · 確定重試") :
                     o.end == PlayEnd::NoMemory ? PASSPORT_TR("内存暂时不足 · 确定重试", "記憶體暫時不足 · 確定重試") : PASSPORT_TR("网络中断 · 确定继续", "網路中斷 · 確定繼續"));
            Command c;
            if (!wait_paused(c)) return;
            set_note(nullptr);
            if (c.cmd == Cmd::Toggle) {
                if (o.end == PlayEnd::Expired) t.url[0] = 0;
                offset = o.position;
                network_retries = 0;
                continue;
            }
            if (retarget(c)) break;
            return;
        }
        set_note(nullptr);
    }
}

void dispatch(const Command &c) {
    switch (c.cmd) {
    case Cmd::Boot: boot(); break;
    case Cmd::Login: forget_login(); login_flow(); break;
    case Cmd::SkipLogin: load_lists(); break;
    case Cmd::Logout: forget_login(); login_flow(); break;
    case Cmd::BackHome: {
        s_browse_cancel.store(false, std::memory_order_release);
        if (s_lists_pending) { load_lists(); break; }
        Guard g;
        Model &m = model();
        if (!m.list_count) {
            fill_home_entries(m.lists, {});
            m.list_count = kHomeEntries;
            m.list_selected = 0;
        }
        m.can_retry = false;
        m.page_id = Page::Lists;
        break;
    }
    case Cmd::OpenList: open_list(c.arg); break;
    case Cmd::LoadPage: fetch_page(c.arg); break;
    case Cmd::Play: play_from(c.arg); break;
    case Cmd::Toggle: {
        // Paused with no session (e.g. after leaving a failed track): resume it.
        int16_t now;
        {
            Guard g;
            now = model().now_index;
        }
        if (now >= 0) play_from(static_cast<uint16_t>(now));
        break;
    }
    case Cmd::Next:
    case Cmd::Prev: {
        int16_t now;
        {
            Guard g;
            now = model().now_index;
        }
        if (now >= 0) play_from(step_index(static_cast<uint16_t>(now), c.cmd == Cmd::Next ? 1 : -1));
        break;
    }
    }
}

// Search results become a temporary queue with no home entry: ids and the
// display page are filled together, so preparing a track needs no detail call.
// song_id (the result Xiaozhi named) starts the queue; a shuffled queue keeps
// it first and mixes the rest.
void play_search(const char *query, uint64_t song_id, bool shuffle) {
    show_message(PASSPORT_TR("正在搜索", "正在搜尋"), false);
    {
        Guard g;
        Model &m = model();
        m.open_list = -1;
        m.track_count = 0;
        m.page_count = 0;
        m.now_index = -1;
        m.paused = false;
        m.player_note[0] = 0;
    }
    // The UI ignores ids and page while track_count and page_count are 0.
    size_t n = 0;
    const bool reused = take_voice_search(query, model().page, model().ids, kPageSize, &n);
    const Result r = reused ? Result::Ok :
        search_songs(query, model().page, model().ids, kPageSize, &n, browse_cancelled);
    if (reused) ESP_LOGI(kTag, "Reused %u voice search results; skipped duplicate HTTP", static_cast<unsigned>(n));
    if (browse_cancelled()) return;
    if (r != Result::Ok) {
        // No retry: the spoken query is gone, so OK returns to the home page.
        show_message(r == Result::Api ? PASSPORT_TR("没有搜到这首歌 · 确定返回", "沒有搜到這首歌 · 確定返回") : PASSPORT_TR("搜索失败 · 确定返回", "搜尋失敗 · 確定返回"), false);
        return;
    }
    Model &m = model();
    if (song_id) {
        size_t at = 0;
        while (at < n && m.ids[at] != song_id) ++at;
        if (at == n) {
            // Results can shift between searches: keep the named song anyway.
            // Its empty row makes prepare() fetch the details.
            at = n < kPageSize ? n++ : n - 1;
            m.ids[at] = song_id;
            m.page[at] = {};
            m.page[at].id = song_id;
        }
        // Rotate it to the front; the rest keep their relevance order.
        for (; at > 0; --at) {
            std::swap(m.ids[at], m.ids[at - 1]);
            std::swap(m.page[at], m.page[at - 1]);
        }
    }
    if (shuffle) shuffle_tracks(m.ids, m.page, song_id ? 1 : 0, n);
    {
        Guard g;
        m.track_count = static_cast<uint16_t>(n);
        m.track_selected = 1;
        m.page_start = 0;
        m.page_count = static_cast<uint8_t>(n);
    }
    if (!uxQueueMessagesWaiting(s_queue)) play_from(0);
}

void sleep_timer_fired(void *) {
    s_sleep_due.store(true, std::memory_order_release);
}

// Armed when the voice request runs, so the minutes count from playback start.
void arm_stop_timer(uint16_t minutes) {
    if (!minutes) return;
    if (!s_sleep_timer) {
        esp_timer_create_args_t args{};
        args.callback = sleep_timer_fired;
        args.name = "music_stop";
        if (esp_timer_create(&args, &s_sleep_timer) != ESP_OK) { s_sleep_timer = nullptr; return; }
    }
    esp_timer_stop(s_sleep_timer);
    s_sleep_due.store(false);
    if (esp_timer_start_once(s_sleep_timer, static_cast<uint64_t>(minutes) * 60 * 1000 * 1000) == ESP_OK)
        ESP_LOGI(kTag, "Voice stop timer: %u min", static_cast<unsigned>(minutes));
}

// A Xiaozhi voice request. A key press or Back during boot means the user took
// over, and an error or login page from boot keeps priority over it.
void play_requested() {
    if (!s_intent) return;
    const voice_intent::Request request = *s_intent;
    delete s_intent;
    s_intent = nullptr;
    using voice_intent::Source;
    if (browse_cancelled() || uxQueueMessagesWaiting(s_queue)) return;
    if (request.source == Source::Search) {
        bool home = false;
        {
            Guard g;
            home = g.ok && model().page_id == Page::Lists;
        }
        if (!home) return;
        arm_stop_timer(request.stop_minutes);
        play_search(request.name, request.song_id, request.shuffle);
        return;
    }
    int index = -1;
    bool needs_login = false;
    {
        Guard g;
        Model &m = model();
        if (!g.ok || m.page_id != Page::Lists) return;
        index = request.source == Source::Favorites ? 0
              : request.source == Source::Daily     ? 1
              : find_playlist(m.lists, m.list_count, request.name);
        needs_login = index >= 0 && m.lists[index].kind != PlaylistKind::Playlist && !m.logged_in;
        if (index >= 0) m.list_selected = static_cast<uint8_t>(index);
    }
    if (index < 0) {
        show_message(PASSPORT_TR("没找到这个歌单 · 确定返回", "找不到這個歌單 · 確定返回"), false);
        return;
    }
    if (needs_login) {
        show_message(PASSPORT_TR("需要先登录网易云 · 确定扫码", "需要先登入網易雲 · 確定掃碼"), true, Cmd::Login);
        return;
    }
    open_list(static_cast<uint16_t>(index), request.shuffle);
    bool ready = false;
    {
        Guard g;
        const Model &m = model();
        ready = g.ok && m.open_list == index && m.track_count && m.page_id == Page::Tracks;
    }
    if (!ready || browse_cancelled() || uxQueueMessagesWaiting(s_queue)) return;
    arm_stop_timer(request.stop_minutes);
    play_from(0);
}

// Any key command (pause, back to a new list, exit) cancels preparing the next song.
bool qq_cancelled() { return shutting_down() || (s_queue && uxQueueMessagesWaiting(s_queue) > 0); }

bool qq_refill(QqQueue &q) {
    if (q.kind == qq_catalog::Kind::Search) {  // after the few best matches, keep going with 热歌榜
        q.kind = qq_catalog::Kind::Hot;
        q.id[0] = 0;
        q.rows.more = false;
    }
    const unsigned next = q.rows.more ? q.page + 1u : 1u;
    if (qq_direct::fetch(q.kind, q.id, next, q.rows, qq_cancelled) || !q.rows.count) {
        q.rows.count = 0;
        return false;
    }
    q.page = static_cast<uint16_t>(next);
    q.played = 0;
    return true;
}

// Resolves a random unplayed song of the queue into the player (first, when a
// valid unplayed row, goes first). False when nothing playable could be prepared.
bool qq_advance(int first = -1) {
    QqQueue *q = s_qq_queue;
    if (!q || !q->page) return false;
    set_note(PASSPORT_TR("正在准备下一首", "正在準備下一首"));
    for (unsigned attempt = 0; attempt < 12 && !qq_cancelled(); ++attempt) {
        // Offline, every resolve fails at once and would mark the whole page played.
        if (!wait_wifi_back()) {
            if (!qq_cancelled()) set_note(PASSPORT_TR("网络中断 · 确定重试", "網路中斷 · 確定重試"));
            return false;
        }
        int i = qq_pick_unplayed(q->played, q->rows.count, esp_random());
        if (attempt == 0 && first >= 0 && unsigned(first) < q->rows.count && !(q->played >> first & 1u)) i = first;
        if (i < 0) {
            if (!qq_refill(*q)) break;
            continue;
        }
        q->played = static_cast<uint16_t>(q->played | 1u << i);
        const qq_catalog::Item &item = q->rows.items[i];
        {
            Guard g;
            model().lyrics_ready = false;  // the pool is rewritten below
        }
        unsigned seconds = 0;
        if (const char *error = qq_direct::resolve(item.id, model().qq_url, sizeof(model().qq_url), s_lyrics,
                                                   qq_cancelled, &seconds)) {
            ESP_LOGW(kTag, "QQ next skipped: %s", error);
            if (!std::strcmp(error, qq_catalog::kConnectFailed)) {
                // Wi-Fi without internet: the song is fine, so keep it and wait
                // instead of marking the whole page played within a second.
                q->played = static_cast<uint16_t>(q->played & ~(1u << i));
                nap(2000, true);
            }
            continue;
        }
        Guard g;
        Model &m = model();
        std::memcpy(m.qq_menu.current_track_id, item.id, sizeof(m.qq_menu.current_track_id));
        std::memcpy(m.now.name, item.title, sizeof(m.now.name));
        std::memcpy(m.now.artist, item.artist, sizeof(m.now.artist));
        m.now.duration_ms = (item.duration ? item.duration : seconds) * 1000u;
        m.lyrics_ready = true;
        m.ended = m.paused = false;
        m.player_note[0] = 0;
        player_reset_status();
        return true;
    }
    if (!qq_cancelled()) set_note(PASSPORT_TR("无法播放下一首 · 确定重试", "無法播放下一首 · 確定重試"));
    return false;
}

// QQ CDN links are signed and expire (e.g. after a long pause). Fetch a fresh one
// for the current catalog song; a Studio track has no song id and cannot refresh.
bool qq_refresh_url() {
    char id[sizeof(QqMenu::current_track_id)];
    {
        Guard g;
        if (!g.ok) return false;
        std::memcpy(id, model().qq_menu.current_track_id, sizeof(id));
    }
    if (!id[0]) return false;
    const char *error = qq_direct::resolve(id, model().qq_url, sizeof(model().qq_url), nullptr, qq_cancelled);
    ESP_LOGI(kTag, "QQ URL refresh %s", error ? error : "ok");
    return !error;
}

void play_qq_session() {
    uint32_t offset = 0, total = 0;
    unsigned retries = 0;
    const Song &song = model().now;
    while (!shutting_down()) {
        if (!service_reminder_audio()) return;
        {
            Guard g;
            model().session = true;
            model().ended = false;
            model().player_note[0] = 0;
        }
        const PlayOutcome outcome = play({model().qq_url, offset, total, song.duration_ms,
                                          interrupted, nullptr, song.name, song.artist}, model().tasks);
        {
            Guard g;
            model().session = false;
            model().ended = outcome.end == PlayEnd::Finished;
        }
        ESP_LOGI(kTag, "QQ session end=%d pcm=%d elapsed_ms=%lu bytes=%lu/%lu free=%u largest=%u",
                 int(outcome.end), int(outcome.played), (unsigned long)player_elapsed_ms(),
                 (unsigned long)outcome.position, (unsigned long)outcome.total_bytes,
                 (unsigned)esp_get_free_heap_size(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        if (shutting_down()) return;
        if (outcome.played && outcome.position > offset) retries = 0;
        offset = outcome.position;
        total = outcome.total_bytes;
        if (outcome.end == PlayEnd::Interrupted && s_sleep_due.load(std::memory_order_acquire)) {
            set_note(PASSPORT_TR("定时已到，已暂停", "定時已到，已暫停"));  // voice stop timer: pause like the OK key
        } else if (outcome.end == PlayEnd::Interrupted) {
            if (reminders::sound_pending()) continue;
            Command c;
            if (xQueuePeek(s_queue, &c, 0) != pdTRUE) {
                s_interrupt.store(false);
                continue;
            }
            if (c.cmd != Cmd::Toggle) return;  // let the catalog worker handle it
            xQueueReceive(s_queue, &c, 0);
        } else if (outcome.end == PlayEnd::Finished) {
            offset = total = 0;
            // Keep playing: the next song of the list, or the single Studio track again.
            if (!s_qq_queue || !s_qq_queue->page || qq_advance()) {
                retries = 0;
                continue;
            }
        } else if (outcome.end == PlayEnd::Expired && model().qq_menu.current_track_id[0]) {
            // Same position, fresh signed link; if that fails, OK retries.
            if (retries < kMaxConsecutiveFailures && (++retries, qq_refresh_url())) continue;
            set_note(PASSPORT_TR("地址失效 · 确定重试", "位址失效 · 確定重試"));
        } else if ((outcome.end == PlayEnd::Expired || outcome.end == PlayEnd::NetworkLost) &&
                   retries < kMaxConsecutiveFailures) {
            // Reopen the original Studio URL so a redirect can supply a fresh CDN link.
            set_note(PASSPORT_TR("网络波动，正在重连", "網路不穩，正在重連"));
            if (nap(1000 * ++retries, true) && wait_wifi_back()) continue;
            if (shutting_down()) return;
            set_note(PASSPORT_TR("网络中断 · 确定重试", "網路中斷 · 確定重試"));
        } else {
            set_note(outcome.end == PlayEnd::NoMemory ? PASSPORT_TR("内存暂时不足", "記憶體暫時不足") :
                     outcome.end == PlayEnd::Expired ? PASSPORT_TR("地址失效 · 可在桌面重选", "位址失效 · 可在桌面重選") :
                     outcome.end == PlayEnd::NetworkLost ? PASSPORT_TR("网络中断 · 确定重试", "網路中斷 · 確定重試") : PASSPORT_TR("音频播放失败 · 确定重试", "音訊播放失敗 · 確定重試"));
        }
        {
            Guard g;
            model().paused = !model().ended;
        }
        for (;;) {
            Command c;
            while (xQueuePeek(s_queue, &c, pdMS_TO_TICKS(100)) != pdTRUE) {
                if (shutting_down() || !service_reminder_audio()) return;
            }
            if (c.cmd != Cmd::Toggle) return;
            xQueueReceive(s_queue, &c, 0);
            s_interrupt.store(false);
            s_sleep_due.store(false, std::memory_order_release);  // a timer that fired while paused is moot
            // The song finished but the next one could not be prepared: OK retries
            // that, it does not replay the finished song.
            if (model().ended && s_qq_queue && s_qq_queue->page) {
                if (!qq_advance()) continue;
                offset = total = 0;
                break;
            }
            // A failed refresh or advance leaves no link: get one before playing, else keep waiting.
            if (model().qq_url[0] || qq_refresh_url()) break;
            if (qq_advance()) {
                offset = total = 0;  // a different song: never resume at the old song's byte offset
                break;
            }
        }
        retries = 0;
        {
            Guard g;
            model().paused = false;
        }
        retries = 0;
    }
}

// A page and its successor occupy the unused NetEase ID and playlist buffers.
// The only writer of the incoming page and media URL is this music worker.
void qq_catalog_command(uint16_t generation) {
    Model &m = model();
    QqMenu &menu = m.qq_menu;
    qq_catalog::Kind kind;
    unsigned page;
    bool resolve;
    char id[sizeof(qq_catalog::Item::id)]{};
    {
        Guard g;
        if (!g.ok || menu.generation != generation || m.page_id != Page::Message) return;
        s_browse_cancel.store(false);
        kind = menu.kind();
        page = menu.page;
        resolve = menu.resolving;
        if (resolve) {
            if (menu.selected >= menu.rows.count) return;
            std::memcpy(id, menu.rows.items[menu.selected].id, sizeof(id));
            m.lyrics_ready = false;  // the UI stops reading the pool before it is rewritten
        } else {
            std::snprintf(id, sizeof(id), "%s", menu.request_id());
        }
    }
    const char *error = resolve
        // Lyrics ride on the song detail request; a failure only shows the "no lyrics" line.
        ? qq_direct::resolve(id, m.qq_url, sizeof(m.qq_url), s_lyrics, browse_cancelled)
        : qq_direct::fetch(kind, id, page, m.qq_incoming, browse_cancelled);
    {
        Guard g;
        if (!g.ok || browse_cancelled() || menu.generation != generation) return;
        if (error) {
            std::snprintf(m.message, sizeof(m.message), "%s", error);
            m.can_retry = true;
            if (qq_catalog::needs_login(error)) m.logged_in = false;
            return;
        }
        if (!resolve) {
            menu.commit_fetch();
            menu.rows = m.qq_incoming;
            if (menu.selected >= menu.row_count()) menu.selected = 0;
            m.page_id = Page::QqMenu;
            return;
        }
        const auto &item = menu.rows.items[menu.selected];
        if (s_qq_queue) {
            s_qq_queue->rows = menu.rows;
            s_qq_queue->kind = kind;
            std::snprintf(s_qq_queue->id, sizeof(s_qq_queue->id), "%s", menu.request_id());
            s_qq_queue->page = static_cast<uint16_t>(page);
            s_qq_queue->played = static_cast<uint16_t>(1u << menu.selected);
        }
        std::memcpy(menu.current_track_id, item.id, sizeof(menu.current_track_id));
        std::memcpy(m.now.name, item.title, sizeof(m.now.name));
        std::memcpy(m.now.artist, item.artist, sizeof(m.now.artist));
        m.now.duration_ms = item.duration * 1000u;
        m.lyrics_ready = true;
        m.ended = m.paused = false;
        m.volume_notice = false;
        m.page_id = Page::Player;
        player_reset_status();
    }
    play_qq_session();
}

// A Xiaozhi QQ Music request: fill the continuous-play queue from the named list
// and start it. Back during preparation returns to the QQ menu.
void qq_play_requested() {
    const voice_intent::Request request = *s_intent;
    delete s_intent;
    s_intent = nullptr;
    using voice_intent::Source;
    using qq_catalog::Kind;
    QqQueue *q = s_qq_queue;
    if (!q || browse_cancelled() || uxQueueMessagesWaiting(s_queue)) return;
    if (!wait_wifi()) return;
    Kind kind = Kind::Hot;
    const char *id = "";
    switch (request.source) {
    case Source::QqHot: kind = Kind::Hot; break;
    case Source::QqPop: kind = Kind::Pop; break;
    case Source::QqNewSongs: kind = Kind::NewSongs; id = "5"; break;  // 最新
    case Source::QqGuess: kind = Kind::Guess; break;
    case Source::Favorites: kind = Kind::Favorites; break;
    case Source::Search: kind = Kind::Search; id = request.name; break;
    case Source::Playlist: kind = Kind::Playlist; break;
    default: return;
    }
    {
        Guard g;
        if (!g.ok) return;
        Model &m = model();
        m.qq_menu.resolving = true;  // Back returns to the menu instead of leaving the app
        m.can_retry = false;
        m.page_id = Page::Message;
        std::snprintf(m.message, sizeof(m.message), "%s", PASSPORT_TR("正在获取歌曲", "正在取得歌曲"));
    }
    const char *error = nullptr;
    if (kind == Kind::Playlist) {
        // The user's own playlist: exact title, else a title containing the spoken
        // name, else (titles of 2+ characters) one contained in it.
        char best[sizeof(qq_catalog::Item::id)] = "";
        int best_score = 0;
        for (unsigned page = 1; page <= 3 && best_score < 3 && !error; ++page) {
            error = qq_direct::fetch(Kind::Playlists, "", page, model().qq_incoming, browse_cancelled);
            const qq_catalog::Page &lists = model().qq_incoming;
            for (unsigned i = 0; !error && i < lists.count; ++i) {
                const char *title = lists.items[i].title;
                const int score = !std::strcmp(title, request.name) ? 3
                                : std::strstr(title, request.name) ? 2
                                : std::strlen(title) >= 6 && std::strstr(request.name, title) ? 1 : 0;
                if (score > best_score) {
                    best_score = score;
                    std::memcpy(best, lists.items[i].id, sizeof(best));
                }
            }
            if (!lists.more) break;
        }
        if (!error && !best_score) error = PASSPORT_TR("没找到这个歌单", "沒找到這個歌單");
        if (best_score) qq_direct::text(q->id, sizeof(q->id), best);
    } else {
        qq_direct::text(q->id, sizeof(q->id), id);
    }
    if (!error) error = qq_direct::fetch(kind, q->id, 1, q->rows, browse_cancelled);
    if (!error && !q->rows.count) error = kind == Kind::Search ? PASSPORT_TR("没找到相关歌曲", "沒找到相關歌曲") : PASSPORT_TR("列表暂无歌曲", "清單暫無歌曲");
    if (browse_cancelled()) return;
    if (error) {
        q->page = 0;
        show_message(error, false);
        return;
    }
    q->kind = kind;
    q->page = 1;
    q->played = 0;
    arm_stop_timer(request.stop_minutes);
    // A search plays its best match first; lists start at the top unless shuffled.
    if (!qq_advance(request.shuffle && kind != Kind::Search ? -1 : 0)) {
        if (!browse_cancelled() && !qq_cancelled()) show_message(PASSPORT_TR("暂时无法播放这些歌曲", "暫時無法播放這些歌曲"), false);
        return;
    }
    {
        Guard g;
        if (!g.ok || browse_cancelled()) return;
        model().qq_menu.resolving = false;
        model().page_id = Page::Player;
        model().volume_notice = false;
    }
    play_qq_session();
}

// Reuse the music worker and the existing QR view. Back invalidates late replies.
void qq_login(uint16_t generation) {
    bool mobile_qq;
    {
        Guard g;
        if (!g.ok || model().qq_menu.generation != generation || model().page_id != Page::Login) return;
        mobile_qq = model().mobile_qq;
        s_browse_cancel.store(false);
    }
    const char *error = qq_direct::login(mobile_qq, browse_cancelled, [](const char *link, const qq_scan::Image *image, bool scanned) {
        Guard g;
        if (!g.ok || browse_cancelled() || model().page_id != Page::Login) return;
        Model &m = model();
        if (image) m.qq_qr = *image;
        else std::snprintf(m.qr_url, sizeof(m.qr_url), "%s", link);
        std::snprintf(m.login_status, sizeof(m.login_status), "%s", scanned ? PASSPORT_TR("已扫码，请在手机上确认", "已掃碼，請在手機上確認") : PASSPORT_TR("等待扫码", "等待掃碼"));
        app_registry_keep_awake();
    });
    Guard g;
    Model &m = model();
    if (!g.ok || browse_cancelled() || m.qq_menu.generation != generation || m.page_id != Page::Login) return;
    m.qr_url[0] = 0;
    if (!error) {
        m.logged_in = true;
        m.qq_menu.selected = 0;
        m.page_id = Page::QqMenu;
    } else {
        m.page_id = Page::Message;
        m.can_retry = true;
        s_retry = Cmd::Login;
        std::snprintf(m.message, sizeof(m.message), "%s", error);
    }
}

void music_task(void *) {
    // Boot's TLS handshake is CPU-bound; above the LVGL task it froze the
    // half-drawn first page for ~0.9 s. Let the page paint first.
    if (model().qq) {
        if (s_intent && model().logged_in) qq_play_requested();  // voice wins over a staged Studio track
        else if (model().qq_url[0]) play_qq_session();
        else if (!model().logged_in) qq_login(0);
        // A voice request made while logged out runs once either login succeeds.
        if (s_intent && model().logged_in) qq_play_requested();
    } else {
        const UBaseType_t priority = uxTaskPriorityGet(nullptr);
        vTaskPrioritySet(nullptr, 3);
        dispatch({Cmd::Boot, 0});
        vTaskPrioritySet(nullptr, priority);
        play_requested();
    }
    while (!shutting_down()) {
        // Here nothing is playing: a stop timer firing now has nothing to stop.
        s_sleep_due.store(false, std::memory_order_release);
        if (!service_reminder_audio()) break;
        Command c;
        if (xQueueReceive(s_queue, &c, pdMS_TO_TICKS(200)) != pdTRUE) continue;
        s_interrupt.store(false, std::memory_order_release);
        if (!model().qq) dispatch(c);
        else if (c.cmd == Cmd::OpenList) qq_catalog_command(c.arg);
        else if (c.cmd == Cmd::Login) {
            qq_login(c.arg);
            if (s_intent && model().logged_in) qq_play_requested();
        }
    }
    s_task_running.store(false, std::memory_order_release);
    xSemaphoreGive(s_stopped);
    vTaskSuspend(nullptr);
}

// ---- lifecycle ----------------------------------------------------------------

void release_all() {
    s_lists_pending = false;
    if (s_task) { vTaskDelete(s_task); s_task = nullptr; }
    if (s_sleep_timer) {
        esp_timer_stop(s_sleep_timer);
        esp_timer_delete(s_sleep_timer);
        s_sleep_timer = nullptr;
    }
    s_sleep_due.store(false);
    delete s_intent;
    s_intent = nullptr;
    if (s_player_ready) { player_deinit(); s_player_ready = false; }
    if (s_lyrics) { s_lyrics->~Lyrics(); s_lyrics = nullptr; }
    delete s_qq_queue;
    s_qq_queue = nullptr;
    delete s_urls;
    s_urls = nullptr;
    std::free(s_cookie);
    s_cookie = nullptr;
    if (s_queue) { vQueueDelete(s_queue); s_queue = nullptr; }
    if (s_stopped) { vSemaphoreDelete(s_stopped); s_stopped = nullptr; }
    if (s_lock) { vSemaphoreDelete(s_lock); s_lock = nullptr; }
    if (s_owner) audio_workspace::release(audio_workspace::Owner::Music);
    s_owner = false;
}

void app_init() {}

void app_start(bool qq) {
    s_started_us = esp_timer_get_time();
    // Taken even if this start fails, so the request cannot fire on a later visit.
    delete s_intent;
    s_intent = nullptr;
    const voice_intent::Request request = voice_intent::take(qq ? APP_ID_QQ_MUSIC : APP_ID_NETEASE);
    if (request.source != voice_intent::Source::None) s_intent = new (std::nothrow) voice_intent::Request(request);
    if (s_task_running.load() || s_meta_running.load()) {
        // A previous session never finished stopping: leave its resources alone.
        ui_show_unavailable(PASSPORT_TR("上次播放仍在退出，请稍后再试", "上次播放仍在結束，請稍後再試"));
        return;
    }
    s_shutdown.store(false);
    s_interrupt.store(false);
    s_browse_cancel.store(false);
    s_owner = audio_workspace::acquire(audio_workspace::Owner::Music);
    if (!s_owner) {
        ESP_LOGE(kTag, "Audio workspace busy");
        ui_show_unavailable(PASSPORT_TR("音频资源被占用，请稍后再试", "音訊資源被佔用，請稍後再試"));
        return;
    }
    static_assert(sizeof(Model) <= audio_workspace::music::kModelBytes);
    static_assert(alignof(Model) <= 16);
    std::memset(audio_workspace::music::model(), 0, audio_workspace::music::kModelBytes);
    Model &m = model();
    if (qq) read_qq(m);
    remember_music_app(qq);
    m.open_list = -1;
    m.now_index = -1;
    m.page_id = Page::Message;
    std::snprintf(m.message, sizeof(m.message), PASSPORT_TR("正在启动", "正在啟動"));
    if (m.qq) {
        new (&m.qq_menu) QqMenu{};
        new (&m.qq_incoming) qq_catalog::Page{};
        m.logged_in = qq_direct::signed_in();
        m.page_id = m.qq_url[0] ? Page::Player : m.logged_in ? Page::QqMenu : Page::Login;
        std::snprintf(m.login_status, sizeof(m.login_status), PASSPORT_TR("正在获取登录码", "正在取得登入碼"));
        s_retry = Cmd::Boot;
        player_reset_status();
    }
    s_lock = xSemaphoreCreateMutex();
    s_stopped = xSemaphoreCreateBinary();
    s_queue = xQueueCreate(8, sizeof(Command));
    if (!m.qq) {
        s_cookie = static_cast<char *>(std::calloc(1, kCookieBytes));
        s_urls = new (std::nothrow) UrlCache;  // optional; single-song fallback on OOM
    }
    s_lyrics = new (m.lyrics_object) Lyrics(m.lyrics, lyrics_bytes());
    if (m.qq) s_qq_queue = new (std::nothrow) QqQueue{};  // optional; without it a song repeats
    s_player_ready = s_lock && s_stopped && s_queue && (m.qq || s_cookie) && player_init();
    if (!s_player_ready) {
        ESP_LOGE(kTag, "Start failed. free=%u largest=%u", (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        release_all();
        ui_show_unavailable(PASSPORT_TR("内存不足，请稍后再试", "記憶體不足，請稍後再試"));
        return;
    }
    ui_create(s_lyrics, m.qq);
    s_active.store(true);
    s_task_running.store(true);
    s_task = xTaskCreateStatic(music_task, "netease", kMusicStackBytes,
                               nullptr, 6, reinterpret_cast<StackType_t *>(audio_workspace::storage),
                               reinterpret_cast<StaticTask_t *>(m.tasks.music_tcb));
    if (!s_task) {
        s_task_running.store(false);
        s_active.store(false);
        ui_destroy();
        release_all();
        ui_show_unavailable(PASSPORT_TR("启动失败，请稍后再试", "啟動失敗，請稍後再試"));
        return;
    }
}

bool app_prepare_stop() {
    s_active.store(false);
    s_shutdown.store(true, std::memory_order_release);
    s_interrupt.store(true, std::memory_order_release);
    return !s_task_running.load(std::memory_order_acquire) && !s_meta_running.load(std::memory_order_acquire);
}

void app_stop() {
    app_prepare_stop();
    for (int waited = 0; (s_task_running.load() || s_meta_running.load()) && waited < 8000; waited += 50)
        vTaskDelay(pdMS_TO_TICKS(50));
    ui_destroy();
    if (s_task_running.load() || s_meta_running.load()) {
        // Never free a stack or buffer a running task still uses. The next
        // start refuses to run until this session has really ended.
        ESP_LOGE(kTag, "Music task did not stop; keeping its resources");
        return;
    }
    if (s_stopped) xSemaphoreTake(s_stopped, 0);
    release_all();
}

// ---- keys -------------------------------------------------------------------

void request_page(Model &m) {
    if (!m.track_selected || m.page_loading) return;
    const uint16_t index = m.track_selected - 1;
    const uint16_t start = static_cast<uint16_t>(index / kPageSize * kPageSize);
    if (m.page_count && start == m.page_start) return;
    if (!m.session) {
        m.page_loading = true;
        post(Cmd::LoadPage, start);
        return;
    }
    // The decoder is busy: fetch over plain HTTP beside it, only with headroom.
    bool idle = false;
    if (esp_get_free_heap_size() < 24 * 1024 || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < 8 * 1024 ||
        !s_meta_running.compare_exchange_strong(idle, true)) {
        std::snprintf(m.player_note, sizeof(m.player_note), PASSPORT_TR("播放中暂不能翻页", "播放中暫不能翻頁"));
        return;
    }
    s_meta_start.store(start);
    m.page_loading = true;
    if (xTaskCreate(meta_task, "netease_page", kMetaStackBytes, nullptr, 4, nullptr) != pdPASS) {
        m.page_loading = false;
        s_meta_running.store(false);
    }
}

void move(uint16_t &value, uint16_t count, int delta) {
    if (!count) return;
    value = static_cast<uint16_t>((value + count + delta) % count);
}

// Called with the model mutex. Back and Retry invalidate older HTTP results.
void qq_request_login(Model &m) {
    s_browse_cancel.store(true);
    xQueueReset(s_queue);
    m.page_id = Page::Login;
    if (m.mobile_qq) m.qq_qr = {};
    else m.qr_url[0] = 0;
    m.can_retry = false;
    std::snprintf(m.login_status, sizeof(m.login_status), PASSPORT_TR("正在获取登录码", "正在取得登入碼"));
    post(Cmd::Login, ++m.qq_menu.generation, true);
}

void qq_request(Model &m, bool resolve) {
    s_retry = Cmd::OpenList;
    auto &menu = m.qq_menu;
    menu.resolving = resolve;
    s_browse_cancel.store(true);
    xQueueReset(s_queue);
    m.page_id = Page::Message;
    m.can_retry = false;
    std::snprintf(m.message, sizeof(m.message), "%s", resolve ? PASSPORT_TR("正在获取歌曲", "正在取得歌曲") : PASSPORT_TR("正在加载列表", "正在載入清單"));
    if (!post(Cmd::OpenList, ++menu.generation, true)) {
        m.can_retry = true;
        std::snprintf(m.message, sizeof(m.message), PASSPORT_TR("设备正忙", "裝置忙碌中"));
    }
}

bool qq_back(Model &m) {
    auto &menu = m.qq_menu;
    if (menu.confirm_logout) {
        menu.confirm_logout = false;
        m.page_id = Page::QqMenu;
        return true;
    }
    if (m.page_id == Page::Login || (m.page_id == Page::Message && s_retry == Cmd::Login)) {
        ++menu.generation;
        s_browse_cancel.store(true);
        m.qr_url[0] = 0;
        m.page_id = Page::QqMenu;
        menu.selected = 0;
        s_retry = Cmd::Boot;
        return true;
    }
    if (m.page_id == Page::Player) {
        m.page_id = Page::QqMenu;
        m.volume_notice = false;
        return true;
    }
    if (m.page_id == Page::Message) {
        ++menu.generation;
        s_browse_cancel.store(true);
        m.page_id = Page::QqMenu;
        if (menu.resolving) return true;
        return menu.cancel_fetch();
    }
    m.page_id = Page::QqMenu;
    return menu.back();
}

void qq_choose(Model &m) {
    // Choosing the song that is already playing opens it instead of restarting it.
    const QqMenu &menu = m.qq_menu;
    if (menu.page && !menu.choosing_filter && menu.selected < menu.rows.count &&
        !qq_catalog::lists_playlists(menu.kind()) && (m.session || m.paused) && menu.current_track_id[0] &&
        !std::strcmp(menu.rows.items[menu.selected].id, menu.current_track_id)) {
        m.page_id = Page::Player;
        m.volume_notice = false;
        return;
    }
    const QqAction action = m.qq_menu.choose();
    if (action == QqAction::Login && m.logged_in) {
        m.qq_menu.confirm_logout = true;
        m.can_retry = false;
        m.page_id = Page::Message;
        std::snprintf(m.message, sizeof(m.message), PASSPORT_TR("退出本机 QQ 音乐登录？", "登出本機 QQ 音樂？"));
    } else if (action == QqAction::Login) qq_request_login(m);
    else if (action != QqAction::Stay) qq_request(m, action == QqAction::Play);
}

bool app_on_back() {
    if (!s_active.load()) return false;  // failed startup must remain escapable
    if (!model_lock(200)) return true;  // busy model must never cause an accidental exit
    Model &m = model();
    if (m.qq) {
        const bool handled = qq_back(m);
        ++m.revision;
        model_unlock();
        if (handled) ui_request_refresh();
        return handled;
    }
    if (m.page_id == Page::Lists) { model_unlock(); return false; }
    if (m.page_id == Page::Login || m.page_id == Page::Message) {
        // Cancel the in-flight login/list request before rebuilding the home
        // view. Its late response must not reopen the page after Back.
        s_browse_cancel.store(true, std::memory_order_release);
        xQueueReset(s_queue);
        post(Cmd::BackHome);
        m.page_id = Page::Message;
        m.can_retry = false;
        std::snprintf(m.message, sizeof(m.message), "正在返回");
    } else {
        m.page_id = back_page(m.page_id, m.open_list >= 0 && m.track_count);
        m.volume_notice = false;
        if (m.page_id == Page::Tracks && m.now_index >= 0) {
            m.track_selected = static_cast<uint16_t>(m.now_index + 1);
            request_page(m);
        }
    }
    ++m.revision;
    model_unlock();
    ui_request_refresh();
    return true;
}

void app_on_key(uint8_t btn, app_btn_event_t event, uint16_t) {
    if (!s_active.load()) return;
    if (event == BTN_EVT_PRESS && btn == BSP_BTN_OK) {
        ui_confirm_press();
        return;
    }
    if (event != BTN_EVT_CLICK && event != BTN_EVT_LONG) return;
    if (!model_lock(200)) return;
    Model &m = model();
    const bool click = event == BTN_EVT_CLICK;
    const int delta = btn == BSP_BTN_UP ? -1 : 1;
    switch (m.page_id) {
    case Page::Message:
        if (m.qq) {
            if (click && (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN) && m.can_retry && s_retry == Cmd::Login) {
                m.mobile_qq = !m.mobile_qq;
                qq_request_login(m);
            } else if (click && btn == BSP_BTN_OK && m.qq_menu.confirm_logout) {
                if (qq_direct::logout()) {
                    m.logged_in = false;
                    m.qq_menu = QqMenu{};
                    m.page_id = Page::QqMenu;
                } else {
                    std::snprintf(m.message, sizeof(m.message), PASSPORT_TR("退出失败，确定重试", "登出失敗，確定重試"));
                }
            } else if (click && btn == BSP_BTN_OK && m.can_retry) {
                if (s_retry == Cmd::Login || qq_catalog::needs_login(m.message)) qq_request_login(m);
                else qq_request(m, m.qq_menu.resolving);
            }
            break;
        }
        if (click && btn == BSP_BTN_OK && m.can_retry) {
            m.can_retry = false;
            std::snprintf(m.message, sizeof(m.message), PASSPORT_TR("正在重试", "正在重試"));
            post(s_retry == Cmd::OpenList ? Cmd::OpenList : s_retry, m.list_selected);
        } else if (click && btn == BSP_BTN_OK && m.list_count && !m.can_retry) {
            m.page_id = Page::Lists;
        }
        break;
    case Page::Login:
        if (m.qq && click && (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN)) {
            m.mobile_qq = !m.mobile_qq;
            qq_request_login(m);
        } else if (click && btn == BSP_BTN_OK) {
            if (m.qq) qq_back(m);
            else post(Cmd::SkipLogin);
        }
        break;
    case Page::QqMenu:
        // Same shortcut as NetEase: long UP returns to the song still playing.
        if (!click && btn == BSP_BTN_UP && (m.session || m.paused) && m.qq_menu.current_track_id[0]) {
            m.page_id = Page::Player;
            m.volume_notice = false;
        } else if (click && btn == BSP_BTN_OK) qq_choose(m);
        else if (click) {
            uint16_t selected = m.qq_menu.selected;
            move(selected, m.qq_menu.row_count(), delta);
            m.qq_menu.selected = static_cast<uint8_t>(selected);
        }
        break;
    case Page::Lists: {
        const uint16_t rows = m.list_count + 1u;  // + login/logout
        if (click && btn != BSP_BTN_OK) {
            uint16_t sel = m.list_selected;
            move(sel, rows, delta);
            m.list_selected = static_cast<uint8_t>(sel);
        } else if (click) {
            if (m.list_selected < m.list_count) {
                const bool other = m.open_list != static_cast<int8_t>(m.list_selected);
                // Browsing the active queue must not enqueue a command: even a
                // non-interrupting command makes the audio reader yield. In
                // particular, keep today's recommendation IDs while playing.
                if (!other && m.track_count && m.now_index >= 0) m.page_id = Page::Tracks;
                else post(Cmd::OpenList, m.list_selected, other && (m.session || m.paused));
            } else {
                post(m.logged_in ? Cmd::Logout : Cmd::Login, 0, true);
            }
        } else if (btn == BSP_BTN_UP && m.now_index >= 0) {
            m.page_id = Page::Player;
        }
        break;
    }
    case Page::Tracks:
        if (click && btn != BSP_BTN_OK) {
            move(m.track_selected, m.track_count + 1u, delta);
            request_page(m);
        } else if (click) {
            if (!m.track_selected) m.page_id = Page::Lists;
            else if (m.now_index == static_cast<int>(m.track_selected - 1) && (m.session || m.paused))
                m.page_id = Page::Player;
            else {
                m.page_id = Page::Player;
                post(Cmd::Play, m.track_selected - 1u, true);
            }
        } else if (btn == BSP_BTN_UP && m.now_index >= 0) {
            m.page_id = Page::Player;
        } else if (btn == BSP_BTN_DOWN) {
            move(m.track_selected, m.track_count + 1u, 10);
            request_page(m);
        }
        break;
    case Page::Player:
        switch (player_action(btn, event)) {
        case PlayerAction::Previous: if (!m.qq) post(Cmd::Prev, 0, m.session); break;
        case PlayerAction::Next: if (!m.qq) post(Cmd::Next, 0, m.session); break;
        case PlayerAction::Toggle: post(Cmd::Toggle, 0, m.session); break;
        case PlayerAction::VolumeUp:
        case PlayerAction::VolumeDown:
            settings_set_volume(stepped_volume(bsp_audio_get_master_volume(), btn == BSP_BTN_UP ? 10 : -10));
            m.volume_notice = true;
            m.volume_until_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000) + 3000;
            break;
        case PlayerAction::None: break;
        }
        break;
    }
    ++m.revision;
    model_unlock();
    ui_request_refresh();
}

}  // namespace

void init_qq_session() {
    const bool warm = esp_reset_reason() == ESP_RST_SW;
    portENTER_CRITICAL(&s_qq_lock);
    if (!s_qq_checked && !warm) s_qq_saved = {};
    s_qq_checked = true;
    portEXIT_CRITICAL(&s_qq_lock);
}

bool request_qq_track(const char *media_url, const char *title, const char *artist, int duration_sec) {
    if (!media_url || !title || !*title || duration_sec < 0 || duration_sec > 86400) return false;
    if (std::strncmp(media_url, "https://", 8) && std::strncmp(media_url, "http://", 7)) return false;
    const size_t url_len = strnlen(media_url, sizeof(s_qq_saved.url));
    if (url_len >= sizeof(s_qq_saved.url) || std::strpbrk(media_url, " \r\n\t")) return false;
    // Cut a long CJK artist/title only at a UTF-8 code point boundary.
    auto copy = [](char *dest, size_t cap, const char *src) {
        size_t n = strnlen(src, cap - 1);
        while (n && (static_cast<uint8_t>(src[n]) & 0xc0) == 0x80) --n;
        std::memcpy(dest, src, n);
        dest[n] = 0;
    };
    Song song{};
    song.duration_ms = uint32_t(duration_sec) * 1000;
    song.id = kPendingQqPlay;
    copy(song.name, sizeof(song.name), title);
    copy(song.artist, sizeof(song.artist), artist ? artist : "");
    portENTER_CRITICAL(&s_qq_lock);
    s_qq_checked = true;
    s_qq_saved = {};
    s_qq_saved.song = song;
    std::memcpy(s_qq_saved.url, media_url, url_len + 1);
    s_qq_saved.checksum = qq_checksum();
    portEXIT_CRITICAL(&s_qq_lock);
    return true;
}

void clear_qq_track() {
    portENTER_CRITICAL(&s_qq_lock);
    s_qq_checked = true;
    s_qq_saved = {};
    portEXIT_CRITICAL(&s_qq_lock);
}

Model &model() { return *reinterpret_cast<Model *>(audio_workspace::music::model()); }

bool model_lock(uint32_t timeout_ms) {
    return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void model_unlock() { xSemaphoreGive(s_lock); }

}  // namespace netease

extern const passport_app_t g_netease_app;
const passport_app_t g_netease_app = {
    .id = APP_ID_NETEASE,
    .name = PASSPORT_TR("网易云音乐", "網易雲音樂"),
    .en_name = "MUSIC",
    .desc = PASSPORT_TR("扫码登录，收听我的歌单", "掃碼登入，收聽我的歌單"),
    .tag = "Wi-Fi",
    .theme_color = 0xE60026,
    .init = netease::app_init,
    .start = [] { netease::app_start(false); },
    .stop = netease::app_stop,
    .on_key = netease::app_on_key,
    .prepare_stop = netease::app_prepare_stop,
    .on_back = netease::app_on_back,
    .key = "netease", .in_launcher = true, .openable = true, .toggleable = true,
    .streaming = true, .heap_largest_kb = 24, .heap_free_kb = 48,
};

// Both cards use one task, decoder and audio workspace, with serialized teardown.
extern const passport_app_t g_qq_music_app;
const passport_app_t g_qq_music_app = {
    .id = APP_ID_QQ_MUSIC,
    .name = PASSPORT_TR("QQ音乐", "QQ音樂"),
    .en_name = "QQ MUSIC",
    .desc = PASSPORT_TR("通过电脑 Studio 收听 QQ 音乐", "透過電腦 Studio 收聽 QQ 音樂"),
    .tag = "Wi-Fi",
    .theme_color = 0x16B777,
    .init = netease::app_init,
    .start = [] { netease::app_start(true); },
    .stop = netease::app_stop,
    .on_key = netease::app_on_key,
    .prepare_stop = netease::app_prepare_stop,
    .on_back = netease::app_on_back,
    .key = "qq_music", .in_launcher = true, .openable = true, .toggleable = true,
    .streaming = true, .heap_largest_kb = 24, .heap_free_kb = 48,
};
