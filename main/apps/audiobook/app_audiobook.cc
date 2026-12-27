// 听书: long-form Ximalaya audiobooks with a five-book shelf, chapter-accurate
// resume, continuous playback across pages and a bedtime timer. Shares the
// podcast catalog parser and the finite-stream mode of the radio player.
#include "apps/podcast/podcast_catalog.h"
#include "apps/podcast/episode_bookmark.h"
#include "apps/podcast/media_visuals.h"
#include "apps/audiobook/audiobook_shelf.h"
#include "apps/app_base.h"
#include "apps/radio/radio_player.h"
#include "launcher/app_registry.h"
#include "launcher/power.h"
#include "app_fonts.h"
#include "bsp_battery.h"
#include "bsp_display.h"
#include "display_text.h"
#include "esp_timer.h"
#include "nvs.h"
#include "ssid_text.h"
#include "ui/pixel_scene.h"
#include "ui_pixel.h"
#include "voice_intent.h"
#include "wifi_manager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <strings.h>
#include "app_locale.h"
#include "phone_relay/phone_relay.h"

namespace audiobook {
namespace {

using podcast::Discovery;
using podcast::Listing;
using podcast::Page;
using podcast::ProgramList;
using podcast::WifiAction;
using podcast::kBackupBookmark;
using podcast::kPageSize;

enum class View { Menu, Shelf, Books, Chapters, Player };
enum class Feed : uint8_t { Hot, Mystery, History, Classics, Search };
enum class Entry : uint8_t { Resume, Shelf, Hot, Mystery, History, Classics };

constexpr std::size_t kMenuSlots = 6;
constexpr std::size_t kListSlots = 3;
constexpr unsigned kShelfBooks = 5;
constexpr unsigned kMaxPage = 100000;
constexpr unsigned kMaxSkippedPages = 3;
// Bookmark offsets: the top bit marks the 32 kbps stream; kFinished marks a
// chapter heard to the end, so resuming starts with the next chapter.
constexpr uint32_t kFinished = kBackupBookmark - 1;
constexpr uint32_t kShelfVersion = 1;
constexpr uint16_t kSleepChoices[] = {15, 30, 45};
constexpr char kNamespace[] = "audiobook";

struct Book {
    uint32_t album;
    uint32_t episode;  // 0 until a chapter starts
    uint32_t page;
    uint32_t offset;
    uint32_t tracks;
    uint32_t chapter;  // 1-based position in the ascending album
    char title[96];
};

struct Shelf {
    uint32_t version;
    uint32_t count;
    Book books[kShelfBooks];  // most recent first
};

struct Request {
    uint32_t album = 0;  // non-zero: chapter page, otherwise book discovery
    uint32_t retry_episode = 0;
    unsigned page = 1;
    Discovery discovery = Discovery::BookHot;
    char query[voice_intent::kNameBytes]{};
    Page result{};
    ProgramList books{};
    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};
    bool ok = false;
};

struct Session {
    Shelf shelf{};
    Page page_data{};
    ProgramList books{};
    Book book{};
    View view = View::Menu;
    View origin = View::Menu;  // where the chapter list returns
    Feed feed = Feed::Hot;
    unsigned menu = 0;
    unsigned shelf_index = 0;
    unsigned book_index = 0;
    unsigned page = 1;
    unsigned selected = 0;
    bool select_last = false;  // UP from a page's first chapter lands on the previous page's last
    unsigned skipped_pages = 0;
    char query[voice_intent::kNameBytes]{};
    bool autoplay = false;   // start the first playable chapter after the fetch
    bool advancing = false;  // the fetch continues playback on the next page
    bool advance_failed = false;
    bool pending_next = false;
    bool player_ready = false;
    bool returning = false;
    bool online = false;
    bool started = false;
    bool urls_refreshed = false;
    podcast::WaitingForWifi waiting{};
    podcast::EpisodeResume resume{};
    bool volume_notice = false;
    bool sleep_chapter = false;
    bool shutting_down = false;
    uint16_t sleep_minutes = 0;
    int64_t sleep_deadline = 0;
    uint32_t volume_until_ms = 0;
    int64_t save_at = 0;
    const char *message = nullptr;
    // Removing a book also drops its progress: the first long UP only asks;
    // the next key decides (another long UP removes, anything else cancels).
    bool remove_armed = false;
};

Session *session;
Request *request;
std::atomic<bool> exiting{false};

lv_obj_t *screen = nullptr;
lv_timer_t *timer = nullptr;
lv_obj_t *wifi_bars[3]{};
ui_pixel_battery_t battery{};
uint32_t status_at = 0;
uint32_t last_refresh_ms = 0;
lv_obj_t *footer_primary = nullptr;
lv_obj_t *footer_secondary = nullptr;

lv_obj_t *menu_group = nullptr;
lv_obj_t *list_group = nullptr;
lv_obj_t *player_group = nullptr;

lv_obj_t *menu_count_label = nullptr;
lv_obj_t *menu_hero = nullptr;
lv_obj_t *menu_hero_tag = nullptr;
lv_obj_t *menu_hero_meta = nullptr;
lv_obj_t *menu_hero_title = nullptr;
lv_obj_t *menu_tiles[4]{};
lv_obj_t *menu_tile_labels[4]{};
lv_obj_t *menu_tile_subs[4]{};
lv_obj_t *menu_shelf_row = nullptr;
lv_obj_t *menu_shelf_label = nullptr;
lv_obj_t *menu_shelf_arrow = nullptr;
bool menu_hero_active = false;
bool menu_hero_has_book = false;
uint8_t menu_hero_progress = 0;
bool menu_tile_active[4]{};
bool menu_shelf_active = false;

lv_obj_t *list_heading = nullptr;
lv_obj_t *list_counter = nullptr;
lv_obj_t *list_cards[kListSlots]{};
lv_obj_t *list_bars[kListSlots]{};
lv_obj_t *list_titles[kListSlots]{};
lv_obj_t *list_metas[kListSlots]{};
lv_obj_t *list_scroll = nullptr;
lv_obj_t *list_empty = nullptr;
unsigned scroll_first = 0;
unsigned scroll_visible = 0;
unsigned scroll_total = 0;

lv_obj_t *player_art = nullptr;
lv_obj_t *player_book = nullptr;
lv_obj_t *player_status_box = nullptr;
lv_obj_t *player_status = nullptr;
lv_obj_t *player_sleep_pill = nullptr;
lv_obj_t *player_sleep_label = nullptr;
lv_obj_t *player_chapter_num = nullptr;
lv_obj_t *player_title = nullptr;
lv_obj_t *player_note = nullptr;
lv_obj_t *player_meter = nullptr;
lv_obj_t *player_progress = nullptr;
lv_obj_t *player_time = nullptr;
lv_obj_t *player_quality = nullptr;
uint8_t meter_value[kEpisodeMeterBars]{};
uint32_t status_dot_color = 0;
int progress_px = 1;

std::string shown(const char *raw) {
    return passport::ssid_display(passport::fold_display_text(raw ? raw : ""), &buddy_font_16);
}

void set_border_color(lv_obj_t *obj, uint32_t hex) {
    const lv_color_t next = lv_color_hex(hex);
    if (!lv_color_eq(lv_obj_get_style_border_color(obj, LV_PART_MAIN), next)) {
        lv_obj_set_style_border_color(obj, next, 0);
    }
}

void set_visible(lv_obj_t *obj, bool visible) {
    if (!obj) return;
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *make_group(lv_obj_t *parent) {
    lv_obj_t *g = lv_obj_create(parent);
    lv_obj_remove_style_all(g);
    lv_obj_set_pos(g, 0, 27);
    lv_obj_set_size(g, 240, 244);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g, LV_OBJ_FLAG_HIDDEN);
    return g;
}

lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color) {
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y - 27);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}

lv_obj_t *make_label(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                     uint32_t color, const lv_font_t *font = &buddy_font_16,
                     lv_text_align_t align = LV_TEXT_ALIGN_LEFT,
                     lv_label_long_mode_t mode = LV_LABEL_LONG_DOT) {
    lv_obj_t *l = ui_pixel_label(parent, text, font, color);
    lv_obj_set_pos(l, x, y - 27);
    lv_obj_set_size(l, w, h);
    lv_label_set_long_mode(l, mode);
    lv_obj_set_style_text_align(l, align, 0);
    return l;
}

lv_obj_t *make_accent_bar(lv_obj_t *parent, int h) {
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    const bool studio = ui_theme_is_studio();
    const int bar_y = studio ? (h >= 60 ? 8 : h >= 28 ? 6 : 10) : 0;
    const int bar_h = studio ? (h >= 28 ? h - bar_y * 2 : 20) : h;
    lv_obj_set_pos(bar, 0, bar_y);
    lv_obj_set_size(bar, 3, bar_h);
    if (studio) lv_obj_set_style_radius(bar, 2, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(studio ? UI_TERTIARY : UI_ACCENT), 0);
    return bar;
}

// ---- Shelf persistence -------------------------------------------------

Shelf load_shelf() {
    Shelf value{};
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) return value;
    std::size_t size = sizeof(value);
    const bool ok = nvs_get_blob(handle, "shelf", &value, &size) == ESP_OK && size == sizeof(value) &&
                    value.version == kShelfVersion && value.count <= kShelfBooks;
    nvs_close(handle);
    if (!ok) return {};
    unsigned kept = 0;
    for (unsigned i = 0; i < value.count; ++i) {
        Book book = value.books[i];
        book.title[sizeof(book.title) - 1] = '\0';
        if (!book.album || !book.title[0] || book.page > kMaxPage) continue;
        if (!book.page) book.page = 1;
        value.books[kept++] = book;
    }
    value.count = kept;
    return value;
}

void write_shelf(Session &v, const Shelf &next) {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_blob(handle, "shelf", &next, sizeof(next)) == ESP_OK && nvs_commit(handle) == ESP_OK) {
        v.shelf = next;
    }
    nvs_close(handle);
}

unsigned shelf_find(const Shelf &shelf, uint32_t album) {
    for (unsigned i = 0; i < shelf.count; ++i) if (shelf.books[i].album == album) return i;
    return shelf.count;
}

// Moves the book to the front, dropping the least recent beyond five.
void shelf_put(Session &v, const Book &book) {
    if (!book.album || !book.title[0]) return;
    if (v.shelf.count && !std::memcmp(&v.shelf.books[0], &book, sizeof(book))) return;
    Shelf next{};
    next.version = kShelfVersion;
    next.books[next.count++] = book;
    for (unsigned i = 0; i < v.shelf.count && next.count < kShelfBooks; ++i) {
        if (v.shelf.books[i].album != book.album) next.books[next.count++] = v.shelf.books[i];
    }
    write_shelf(v, next);
}

void shelf_remove(Session &v, unsigned index) {
    if (index >= v.shelf.count) return;
    Shelf next = v.shelf;
    next.version = kShelfVersion;
    std::memmove(&next.books[index], &next.books[index + 1], (next.count - index - 1) * sizeof(Book));
    --next.count;
    next.books[next.count] = {};
    write_shelf(v, next);
}

uint32_t chapter_number(const Session &v, unsigned index) {
    return static_cast<uint32_t>((v.page - 1) * kPageSize + index + 1);
}

void save_progress(Session &v, EpisodePlayback playback) {
    v.save_at = esp_timer_get_time();
    if (!v.started || !v.page_data.count || v.selected >= v.page_data.count) return;
    if (playback.offset >= kBackupBookmark) return;
    const auto &ep = v.page_data.episodes[v.selected];
    if (ep.id == v.book.episode && !v.resume.advances_bookmark(playback)) return;
    v.book.episode = ep.id;
    v.book.page = v.page;
    v.book.chapter = chapter_number(v, v.selected);
    v.book.offset = playback.state == RadioPlaybackState::Finished
        ? kFinished : playback.offset | (v.resume.backup ? kBackupBookmark : 0);
    shelf_put(v, v.book);
}

// ---- Fetching ----------------------------------------------------------

void fetch_task(void *arg) {
    auto &job = *static_cast<Request *>(arg);
    job.ok = job.album ? podcast::fetch_page(job.album, job.page, job.cancel, job.result)
                       : podcast::discover(job.discovery, job.query, job.cancel, job.books);
    job.done.store(true, std::memory_order_release);
    vTaskDelete(nullptr);
}

Discovery feed_discovery(Feed feed) {
    switch (feed) {
        case Feed::Hot: return Discovery::BookHot;
        case Feed::Mystery: return Discovery::BookMystery;
        case Feed::History: return Discovery::BookHistory;
        case Feed::Classics: return Discovery::BookClassics;
        default: return Discovery::Search;
    }
}

bool fetch(Session &v, bool chapters, unsigned page = 1, uint32_t retry_episode = 0) {
    if (request) return false;
    v.waiting = {};
    if (!WifiManager::GetInstance().IsConnected()) {
        v.waiting = {chapters ? WifiAction::Episodes : WifiAction::Catalog, page, retry_episode};
        v.message = PASSPORT_TR("等待 Wi-Fi 连接", "等待 Wi-Fi 連線");
        return true;
    }
    request = new (std::nothrow) Request;
    if (request) {
        if (chapters) {
            request->album = v.book.album;
            request->page = page;
            request->retry_episode = retry_episode;
        } else {
            request->discovery = feed_discovery(v.feed);
            std::memcpy(request->query, v.query, sizeof(request->query));
        }
    }
    if (!request || xTaskCreate(fetch_task, "book_list", 6144, request, 4, nullptr) != pdPASS) {
        delete request;
        request = nullptr;
        v.message = PASSPORT_TR("内存不足，请重试", "記憶體不足，請重試");
        return false;
    }
    v.message = chapters ? PASSPORT_TR("正在获取章节", "正在取得章節") : PASSPORT_TR("正在获取书目", "正在取得書目");
    return true;
}

bool has_more_pages(const Session &v) {
    if (v.page >= kMaxPage) return false;
    return v.page_data.total ? v.page * kPageSize < v.page_data.total : v.page_data.count == kPageSize;
}

void open_book(Session &v, const Book &book, View origin) {
    v.book = book;
    v.origin = origin;
    v.view = View::Chapters;
    v.page_data = {};
    v.selected = 0;
    v.skipped_pages = 0;
    v.advancing = false;
    v.page = book.page ? book.page : 1;
    if (!fetch(v, true, v.page)) v.autoplay = false;
}

Book book_from_listing(const Session &v, const Listing &item) {
    const unsigned found = shelf_find(v.shelf, item.id);
    Book book = found < v.shelf.count ? v.shelf.books[found] : Book{item.id, 0, 1, 0, 0, 0, {}};
    if (item.tracks) book.tracks = item.tracks;
    std::snprintf(book.title, sizeof(book.title), "%s", item.title);
    return book;
}

void open_feed(Session &v, Feed feed) {
    v.view = View::Books;
    v.feed = feed;
    v.book_index = 0;
    v.books = {};
    v.message = nullptr;
    if (!fetch(v, false)) v.autoplay = false;
}

void resume_book(Session &v, unsigned index, View origin) {
    if (index >= v.shelf.count) return;
    v.autoplay = true;
    open_book(v, v.shelf.books[index], origin);
}

void play(Session &v);

void enter_player(Session &v) {
    v.view = View::Player;
    v.started = false;
    v.volume_notice = false;
    std::memset(meter_value, 0, sizeof(meter_value));
}

// Plays the first free chapter from index on, fetching later pages if needed.
bool start_from(Session &v, unsigned index) {
    bool paid = false;
    for (unsigned i = index; i < v.page_data.count; ++i) {
        const auto &ep = v.page_data.episodes[i];
        paid |= ep.paid;
        if (!ep.playable()) continue;
        v.selected = i;
        v.skipped_pages = 0;
        if (v.view != View::Player) enter_player(v);
        play(v);
        return v.started || v.waiting.action == WifiAction::Play;
    }
    if (has_more_pages(v) && v.skipped_pages < kMaxSkippedPages) {
        ++v.skipped_pages;
        v.advancing = true;
        if (fetch(v, true, v.page + 1)) {
            if (v.waiting.action == WifiAction::None) v.message = PASSPORT_TR("正在获取下一章", "正在取得下一章");
            return true;
        }
        v.advancing = false;
    }
    v.skipped_pages = 0;
    v.message = has_more_pages(v) && paid ? PASSPORT_TR("后续章节需付费", "後續章節需付費")
        : !has_more_pages(v) && index >= v.page_data.count ? PASSPORT_TR("全书已听完", "全書已聽完") : PASSPORT_TR("暂无可播放章节", "暫無可播放章節");
    return false;
}

bool advance(Session &v) {
    v.advance_failed = !start_from(v, v.selected + 1);
    return !v.advance_failed;
}

bool finish_fetch(Session &v) {
    if (!request || !request->done.load(std::memory_order_acquire)) return false;
    auto *done = request;
    request = nullptr;
    if (done->cancel.load()) { delete done; return false; }
    if (done->retry_episode) {
        const bool current = v.view == View::Player && !v.returning && !v.shutting_down &&
                             v.page == done->page && v.book.album == done->album;
        const bool found = current && done->ok &&
            podcast::select_refreshed_episode(v.page_data, v.selected, done->result, done->retry_episode);
        delete done;
        if (found) {
            v.started = false;
            play(v);
            v.urls_refreshed = true;
        }
        else if (current) v.message = PASSPORT_TR("章节获取失败，按确定重试", "章節取得失敗，按確定重試");
        return current;
    }
    if (!done->album) {
        if (v.view != View::Books) { delete done; return true; }
        if (!done->ok || (!done->books.count && v.books.count)) v.message = v.books.count ? PASSPORT_TR("刷新失败 · 长按上键重试", "更新失敗 · 長按上鍵重試") : PASSPORT_TR("书目获取失败，按确定重试", "書目取得失敗，按確定重試");
        else {
            v.books = done->books;
            v.book_index = 0;
            v.message = v.books.count ? nullptr : PASSPORT_TR("没有找到有声书", "沒有找到有聲書");
        }
        delete done;
        if (!v.autoplay || !v.books.count) { v.autoplay = false; return true; }
        if (v.feed == Feed::Search) {
            const auto found = podcast::match_book(v.books, v.query);
            if (found == v.books.count) {
                v.autoplay = false;
                v.message = PASSPORT_TR("未找到同名书，请选择", "找不到同名書，請選擇");
                return true;
            }
            v.book_index = found;
        }
        open_book(v, book_from_listing(v, v.books.items[v.book_index]), View::Books);
        return true;
    }
    if (v.view != View::Chapters && v.view != View::Player) { delete done; return true; }
    const auto page = done->page;
    const bool fetched = done->ok;
    const bool has_chapters = fetched && done->result.count != 0;
    if (has_chapters) {
        v.page = page;
        v.page_data = std::move(done->result);
        v.selected = v.select_last ? v.page_data.count - 1 : 0;
        v.message = nullptr;
    } else if (fetched) v.message = PASSPORT_TR("此页没有章节", "此頁沒有章節");
    else if (v.view == View::Chapters && v.page_data.count && page != v.page) {
        v.message = page > v.page ? PASSPORT_TR("翻页失败 · 长按下键重试", "翻頁失敗 · 長按下鍵重試") : PASSPORT_TR("翻页失败 · 长按上键重试", "翻頁失敗 · 長按上鍵重試");
    } else v.message = PASSPORT_TR("章节获取失败，按确定重试", "章節取得失敗，按確定重試");
    delete done;
    v.select_last = false;

    if (v.advancing) {
        v.advancing = false;
        if (has_chapters) v.advance_failed = !start_from(v, 0);
        else { v.advance_failed = true; v.skipped_pages = 0; }
        return true;
    }
    unsigned marked = v.page_data.count;
    if (has_chapters) {
        for (unsigned i = 0; i < v.page_data.count; ++i) {
            if (v.page_data.episodes[i].id == v.book.episode) marked = v.selected = i;
        }
    }
    if (!v.autoplay) return true;
    v.autoplay = false;
    if (!has_chapters) return true;
    if (marked == v.page_data.count && page > 1) {
        // The album changed order since the bookmark: start over from page 1.
        v.autoplay = true;
        if (fetch(v, true, 1)) return true;
        v.autoplay = false;
    }
    const unsigned from = marked == v.page_data.count ? 0
        : marked + (v.book.offset == kFinished ? 1 : 0);
    if (start_from(v, from) || v.advancing) return true;
    // A hot pick without a free chapter: try the next few books.
    if (v.origin == View::Books && v.feed != Feed::Search &&
        v.book_index + 1 < std::min(v.books.count, 3u)) {
        ++v.book_index;
        v.autoplay = true;
        open_book(v, book_from_listing(v, v.books.items[v.book_index]), View::Books);
    } else if (v.view == View::Player) {
        v.view = View::Chapters;
    }
    return true;
}

// ---- Bedtime timer -----------------------------------------------------

void shutdown_task(void *) {
    vTaskDelay(pdMS_TO_TICKS(300));
    power_off(nullptr);
}

void set_sleep(Session &v, uint16_t minutes, bool chapter_end) {
    v.sleep_minutes = minutes;
    v.sleep_chapter = chapter_end;
    v.sleep_deadline = minutes ? esp_timer_get_time() + int64_t(minutes) * 60000000LL : 0;
}

// Off -> 15 -> 30 -> 45 minutes -> end of chapter -> off.
void cycle_sleep(Session &v) {
    if (v.sleep_chapter) { set_sleep(v, 0, false); return; }
    for (const auto minutes : kSleepChoices) {
        if (minutes > v.sleep_minutes) { set_sleep(v, minutes, false); return; }
    }
    set_sleep(v, 0, true);
}

// Same as the radio sleep timer: stop the stream, keep the bookmark, power off.
void bedtime(Session &v) {
    if (v.shutting_down) return;
    v.shutting_down = true;
    if (v.player_ready) {
        radio_player_set_playing(false);
        if (v.started) save_progress(v, radio_player_episode());
        radio_player_set_network(false);
    }
    set_sleep(v, 0, false);
    v.message = PASSPORT_TR("定时结束，正在关机", "定時結束，正在關機");
    if (xTaskCreate(shutdown_task, "book_sleep", 2048, nullptr, 7, nullptr) != pdPASS) power_off(nullptr);
}

// ---- Rendering ---------------------------------------------------------

const char *status_text(RadioPlaybackState state) {
    switch (state) {
        case RadioPlaybackState::Stopped: return PASSPORT_TR("已暂停", "已暫停");
        case RadioPlaybackState::Connecting:
            return phone_relay::active() && !phone_relay::connected() ? PASSPORT_TR("等待手机", "等待手機") : PASSPORT_TR("连接中", "連線中");
        case RadioPlaybackState::Buffering: return PASSPORT_TR("缓冲中", "緩衝中");
        case RadioPlaybackState::Playing: return "播放中";
        case RadioPlaybackState::Reconnecting: return PASSPORT_TR("重连中", "重連中");
        case RadioPlaybackState::Error: return PASSPORT_TR("播放失败", "播放失敗");
        case RadioPlaybackState::Finished: return "本章播完";
    }
    return "";
}

uint32_t status_color(RadioPlaybackState state) {
    switch (state) {
        case RadioPlaybackState::Playing: return ui_theme_is_studio() ? UI_SUCCESS : UI_ACCENT;
        case RadioPlaybackState::Connecting:
        case RadioPlaybackState::Buffering:
        case RadioPlaybackState::Reconnecting: return UI_WARNING;
        case RadioPlaybackState::Error: return UI_DANGER;
        default: return UI_TEXT_DIM;
    }
}

void format_book_meta(const Listing &item, char *out, std::size_t capacity) {
    char plays[32];
    if (item.plays >= 100000000u) {
        std::snprintf(plays, sizeof(plays), PASSPORT_TR("%lu.%lu亿播放", "%lu.%lu億播放"), static_cast<unsigned long>(item.plays / 100000000u),
                      static_cast<unsigned long>((item.plays / 10000000u) % 10u));
    } else if (item.plays >= 10000u) {
        std::snprintf(plays, sizeof(plays), PASSPORT_TR("%lu万播放", "%lu萬播放"), static_cast<unsigned long>(item.plays / 10000u));
    } else {
        std::snprintf(plays, sizeof(plays), PASSPORT_TR("免费收听", "免費收聽"));
    }
    if (item.tracks) std::snprintf(out, capacity, "共%lu集 · %s", static_cast<unsigned long>(item.tracks), plays);
    else std::snprintf(out, capacity, "%s", plays);
}

void format_shelf_meta(const Book &book, char *out, std::size_t capacity) {
    char total[28] = "";
    if (book.tracks) std::snprintf(total, sizeof(total), " · 共%lu集", static_cast<unsigned long>(book.tracks));
    if (!book.chapter) std::snprintf(out, capacity, PASSPORT_TR("尚未开始%s", "尚未開始%s"), total);
    else std::snprintf(out, capacity, "%s第%lu集%s", book.offset == kFinished ? PASSPORT_TR("听完", "聽完") : PASSPORT_TR("听到", "聽到"),
                       static_cast<unsigned long>(book.chapter), total);
}

void format_chapter_meta(const Session &v, unsigned index, char *out, std::size_t capacity) {
    const auto &ep = v.page_data.episodes[index];
    char duration[24] = "";
    if (ep.duration) std::snprintf(duration, sizeof(duration), " · %02u:%02u",
                                   unsigned(ep.duration / 60), unsigned(ep.duration % 60));
    const bool marked = ep.id == v.book.episode;
    const char *badge = ep.paid ? PASSPORT_TR(" · 需付费", " · 需付費")
        : !ep.playable() ? PASSPORT_TR(" · 暂无音频", " · 暫無音訊")
        : marked && v.book.offset == kFinished ? PASSPORT_TR(" · 已听完", " · 已聽完")
        : marked && (v.book.offset & ~kBackupBookmark) ? PASSPORT_TR(" · 继续收听", " · 繼續收聽") : "";
    std::snprintf(out, capacity, "第%lu集%s%s", static_cast<unsigned long>(chapter_number(v, index)),
                  duration, badge);
}

unsigned menu_entries(const Session &v, Entry *out) {
    unsigned count = 0;
    if (v.shelf.count) out[count++] = Entry::Resume;
    for (Entry e : {Entry::Hot, Entry::Mystery, Entry::History, Entry::Classics}) out[count++] = e;
    if (v.shelf.count) out[count++] = Entry::Shelf;
    return count;
}

const char *feed_name(Feed feed) {
    switch (feed) {
        case Feed::Hot: return PASSPORT_TR("热播有声书", "熱播有聲書");
        case Feed::Mystery: return PASSPORT_TR("悬疑推理", "懸疑推理");
        case Feed::History: return PASSPORT_TR("历史评书", "歷史評書");
        case Feed::Classics: return "名著科幻";
        default: return PASSPORT_TR("搜索结果", "搜尋結果");
    }
}

void update_status_bar(bool force) {
    if (!screen) return;
    const uint32_t now = lv_tick_get();
    if (!force && status_at && now - status_at < 5000) return;
    status_at = now ? now : 1;
    ui_pixel_battery_set(&battery, bsp_battery_soc());
    auto &wifi = WifiManager::GetInstance();
    const bool ok = wifi.IsConnected();
    const int rssi = ok ? wifi.GetRssi() : -127;
    ui_pixel_wifi_bars_set(wifi_bars, !ok ? 0 : rssi >= -60 ? 3 : rssi >= -75 ? 2 : 1,
                           ok ? UI_TEXT : UI_TEXT_DIM);
}

void draw_menu_hero(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    const uint32_t spine = studio ? UI_TERTIARY : UI_ACCENT;
    const uint32_t ribbon = studio ? UI_WARNING : UI_ACCENT;
    if (menu_hero_active) media_visuals::draw_active_bar(ink, 66, spine);
    media_visuals::draw_mini_book(ink, 12, 18, spine, ribbon);
    if (menu_hero_has_book) {
        ink.rbox(46, 54, 156, 4, UI_BORDER, studio ? 2 : 0);
        if (menu_hero_progress > 0) {
            const int fill_w = std::max(4, 156 * int(menu_hero_progress) / 100);
            ink.rbox(46, 54, fill_w, 4, spine, studio ? 2 : 0);
        }
    }
}

void draw_menu_tile(lv_event_t *event) {
    const auto idx = static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (idx >= 4) return;
    if (!menu_tile_active[idx]) return;
    pixel_scene::Ink ink(event);
    media_visuals::draw_active_bar(ink, 48, ui_theme_is_studio() ? UI_TERTIARY : UI_ACCENT);
}

void draw_menu_shelf(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    if (menu_shelf_active) {
        media_visuals::draw_active_bar(ink, 30, studio ? UI_TERTIARY : UI_ACCENT);
    }
    media_visuals::draw_bitmap(ink, 11, 9, media_visuals::kIconShelf,
                               studio ? UI_TERTIARY : UI_ACCENT, 1);
}

void draw_list_scroll(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_scrollbar(ink, 198, scroll_first, scroll_visible, scroll_total, UI_ACCENT);
}

void draw_player_art(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    media_visuals::draw_hero_book(ink, 0, 0, studio ? UI_TERTIARY : UI_ACCENT,
                                  studio ? UI_WARNING : UI_ACCENT);
}

void draw_status_badge(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    media_visuals::draw_status_dot(ink, 6, 8, status_dot_color ? status_dot_color : UI_TEXT_DIM);
}

void draw_player_progress(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    media_visuals::draw_progress_bar(ink, 216, 10, progress_px, studio ? UI_TERTIARY : UI_ACCENT);
}

void draw_meter(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(player_meter, &area);
    lv_draw_rect_dsc_t ink;
    lv_draw_rect_dsc_init(&ink);
    ink.bg_opa = LV_OPA_COVER;
    const bool studio = ui_theme_is_studio();
    if (studio) ink.radius = 2;
    for (std::size_t i = 0; i < kEpisodeMeterBars; ++i) {
        const uint8_t value = meter_value[i];
        const int height = 2 + value * 28 / 100;
        ink.bg_color = lv_color_hex(studio
            ? ui_studio_meter_color(static_cast<unsigned>(i), static_cast<unsigned>(kEpisodeMeterBars), value)
            : (value > 85 ? UI_RED : value > 62 ? UI_AMBER : value ? UI_GRASS : UI_BORDER));
        const int x = area.x1 + 2 + static_cast<int>(i) * 12;
        const lv_area_t bar = {x, area.y2 - height + 1, x + 7, area.y2};
        lv_draw_rect(lv_event_get_layer(event), &ink, &bar);
    }
}

void render_meter(const Session &v) {
    if (v.view != View::Player || !player_meter) return;
    uint8_t levels[kEpisodeMeterBars]{};
    if (v.player_ready) radio_player_episode_levels(levels);
    bool changed = false;
    for (std::size_t i = 0; i < kEpisodeMeterBars; ++i) {
        const auto value = static_cast<uint8_t>(std::max(int(levels[i]), int(meter_value[i]) - 8));
        changed |= value != meter_value[i];
        meter_value[i] = value;
    }
    if (changed) lv_obj_invalidate(player_meter);
}

void set_footer(const char *first, const char *second) {
    if (footer_primary) ui_pixel_label_set_text(footer_primary, first);
    if (footer_secondary) ui_pixel_label_set_text(footer_secondary, second);
}

void show_group(lv_obj_t *active) {
    for (lv_obj_t *g : {menu_group, list_group, player_group}) set_visible(g, g == active);
}

void style_card_box(lv_obj_t *box, bool active) {
    ui_pixel_bg_color(box, active ? UI_SURFACE_ALT : UI_SURFACE);
    set_border_color(box, active ? (ui_theme_is_studio() ? UI_ACCENT : UI_AMBER) : UI_BORDER);
}

void style_row(lv_obj_t *row, lv_obj_t *bar, bool active) {
    style_card_box(row, active);
    set_visible(bar, active);
}

void refresh_menu(Session &v) {
    show_group(menu_group);
    Entry entries[kMenuSlots];
    const unsigned count = menu_entries(v, entries);
    if (v.menu >= count) v.menu = count - 1;
    char counter[16];
    std::snprintf(counter, sizeof(counter), "%02u / %02u", v.menu + 1, count);
    ui_pixel_label_set_text(menu_count_label, counter);

    const bool has_shelf = v.shelf.count > 0;
    const Entry active_entry = entries[v.menu];
    const bool hero_active = has_shelf && active_entry == Entry::Resume;
    uint8_t hero_prog = 0;
    if (has_shelf) {
        const Book &b = v.shelf.books[0];
        if (b.offset == kFinished) hero_prog = 100;
        else if (b.tracks && b.chapter) hero_prog = static_cast<uint8_t>(std::clamp<unsigned>(b.chapter * 100 / b.tracks, 6, 100));
        else if (b.chapter) hero_prog = 15;
    }
    style_card_box(menu_hero, hero_active);
    if (hero_active != menu_hero_active || has_shelf != menu_hero_has_book || hero_prog != menu_hero_progress) {
        menu_hero_active = hero_active;
        menu_hero_has_book = has_shelf;
        menu_hero_progress = hero_prog;
        lv_obj_invalidate(menu_hero);
    }
    if (has_shelf) {
        const Book &b = v.shelf.books[0];
        ui_pixel_label_set_text(menu_hero_tag, PASSPORT_TR("继续收听", "繼續收聽"));
        ui_pixel_text_color(menu_hero_tag, hero_active ? UI_ACCENT : UI_TERTIARY);
        char meta[28] = "";
        if (b.tracks && b.chapter) {
            std::snprintf(meta, sizeof(meta), "%lu/%lu",
                          static_cast<unsigned long>(b.chapter),
                          static_cast<unsigned long>(b.tracks));
        } else if (b.chapter) {
            std::snprintf(meta, sizeof(meta), "CH %lu", static_cast<unsigned long>(b.chapter));
        }
        ui_pixel_label_set_text(menu_hero_meta, meta);
        ui_pixel_label_set_text(menu_hero_title, shown(b.title).c_str());
        ui_pixel_text_color(menu_hero_title, hero_active ? UI_TEXT : UI_TEXT_DIM);
    } else {
        ui_pixel_label_set_text(menu_hero_tag, PASSPORT_TR("口袋书架", "口袋書架"));
        ui_pixel_text_color(menu_hero_tag, UI_ACCENT);
        ui_pixel_label_set_text(menu_hero_meta, "");
        ui_pixel_label_set_text(menu_hero_title, PASSPORT_TR("选分类或双击小智点书", "選分類或雙擊小智點書"));
        ui_pixel_text_color(menu_hero_title, UI_TEXT_DIM);
    }

    static constexpr Entry kTileEntries[4] = {Entry::Hot, Entry::Mystery, Entry::History, Entry::Classics};
    static constexpr const char *kTileTitles[4] = {PASSPORT_TR("热播有声书", "熱播有聲書"), PASSPORT_TR("悬疑推理", "懸疑推理"), PASSPORT_TR("历史评书", "歷史評書"), "名著科幻"};
    static constexpr const char *kTileSubs[4] = {PASSPORT_TR("热门榜", "熱門榜"), PASSPORT_TR("烧脑精选", "燒腦精選"), PASSPORT_TR("说书江湖", "說書江湖"), PASSPORT_TR("经典必听", "經典必聽")};
    for (unsigned t = 0; t < 4; ++t) {
        const bool active = active_entry == kTileEntries[t];
        style_card_box(menu_tiles[t], active);
        if (active != menu_tile_active[t]) {
            menu_tile_active[t] = active;
            lv_obj_invalidate(menu_tiles[t]);
        }
        ui_pixel_label_set_text(menu_tile_labels[t], kTileTitles[t]);
        ui_pixel_text_color(menu_tile_labels[t], active ? UI_TEXT : UI_TEXT_DIM);
        ui_pixel_label_set_text(menu_tile_subs[t], kTileSubs[t]);
    }

    set_visible(menu_shelf_row, has_shelf);
    if (has_shelf) {
        const bool shelf_active = active_entry == Entry::Shelf;
        style_card_box(menu_shelf_row, shelf_active);
        if (shelf_active != menu_shelf_active) {
            menu_shelf_active = shelf_active;
            lv_obj_invalidate(menu_shelf_row);
        }
        char shelf_text[32];
        std::snprintf(shelf_text, sizeof(shelf_text), PASSPORT_TR("我的书架 (%u)", "我的書架 (%u)"), unsigned(v.shelf.count));
        ui_pixel_label_set_text(menu_shelf_label, shelf_text);
        ui_pixel_text_color(menu_shelf_label, shelf_active ? UI_TEXT : UI_TEXT_DIM);
        ui_pixel_text_color(menu_shelf_arrow, shelf_active ? UI_ACCENT : UI_TEXT_DIM);
    }
    set_footer(v.message ? v.message : PASSPORT_TR("上下选择 · 确定打开", "上下選擇 · 確定開啟"), PASSPORT_TR("双击小智点书 · 长按返回", "雙擊小智點書 · 長按返回"));
}

void refresh_list(Session &v) {
    show_group(list_group);
    char counter[24] = "";
    unsigned total = 0;
    unsigned active_index = 0;
    std::string heading;
    if (v.view == View::Shelf) {
        heading = PASSPORT_TR("我的书架", "我的書架");
        total = v.shelf.count;
        active_index = v.shelf_index;
        if (total) std::snprintf(counter, sizeof(counter), "%u / %u", active_index + 1, total);
    } else if (v.view == View::Books) {
        heading = v.feed == Feed::Search ? shown(v.query) : feed_name(v.feed);
        total = v.books.count;
        active_index = v.book_index;
        if (total) std::snprintf(counter, sizeof(counter), "%u / %u", active_index + 1, total);
    } else {
        heading = shown(v.book.title);
        total = v.page_data.count;
        active_index = v.selected;
        const unsigned pages = v.page_data.total ? (v.page_data.total + kPageSize - 1) / kPageSize : 0;
        if (pages) std::snprintf(counter, sizeof(counter), PASSPORT_TR("%u/%u页", "%u/%u頁"), v.page, pages);
        else std::snprintf(counter, sizeof(counter), PASSPORT_TR("第%u页", "第%u頁"), v.page);
    }
    ui_pixel_label_set_text(list_heading, heading.c_str());
    ui_pixel_label_set_text(list_counter, counter);

    const unsigned first = total <= kListSlots ? 0u
        : std::min(active_index > 1 ? active_index - 1 : 0u, total - unsigned(kListSlots));
    const unsigned visible = total > first ? std::min<unsigned>(total - first, kListSlots) : 0u;
    for (std::size_t r = 0; r < kListSlots; ++r) {
        if (r >= visible) { set_visible(list_cards[r], false); continue; }
        set_visible(list_cards[r], true);
        const unsigned idx = first + static_cast<unsigned>(r);
        const bool active = idx == active_index;
        style_row(list_cards[r], list_bars[r], active);
        ui_pixel_text_color(list_titles[r], active ? UI_TEXT : UI_TEXT_DIM);
        ui_pixel_text_color(list_metas[r], active ? UI_ACCENT : UI_TEXT_DIM);
        char meta[64];
        const char *title = "";
        if (v.view == View::Shelf) {
            title = v.shelf.books[idx].title;
            format_shelf_meta(v.shelf.books[idx], meta, sizeof(meta));
        } else if (v.view == View::Books) {
            title = v.books.items[idx].title;
            format_book_meta(v.books.items[idx], meta, sizeof(meta));
        } else {
            title = v.page_data.episodes[idx].title;
            format_chapter_meta(v, idx, meta, sizeof(meta));
        }
        ui_pixel_label_set_text(list_titles[r], shown(title).c_str());
        ui_pixel_label_set_text(list_metas[r], meta);
    }
    set_visible(list_scroll, total > kListSlots);
    if (first != scroll_first || visible != scroll_visible || total != scroll_total) {
        scroll_first = first;
        scroll_visible = visible;
        scroll_total = total;
        if (list_scroll) lv_obj_invalidate(list_scroll);
    }
    set_visible(list_empty, visible == 0);
    if (!visible) {
        ui_pixel_label_set_text(list_empty, v.message ? v.message
            : v.view == View::Shelf ? PASSPORT_TR("书架还是空的", "書架還是空的") : PASSPORT_TR("暂无内容", "暫無內容"));
    }
    if (v.view == View::Shelf) set_footer(v.message ? v.message : PASSPORT_TR("确定续听 · 长按上移出", "確定續聽 · 長按上移出"), PASSPORT_TR("长按确定返回", "長按確定返回"));
    else if (v.view == View::Books) set_footer(v.message ? v.message : PASSPORT_TR("上下选择 · 确定选章", "上下選擇 · 確定選章"), PASSPORT_TR("长按上刷新 · 长按确定返回", "長按上更新 · 長按確定返回"));
    else set_footer(v.message ? v.message : PASSPORT_TR("上下选章 · 长按上下翻页", "上下選章 · 長按上下翻頁"), PASSPORT_TR("长按确定返回", "長按確定返回"));
}

void refresh_player(Session &v) {
    show_group(player_group);
    const auto playback = v.player_ready ? radio_player_episode() : EpisodePlayback{};
    const auto &ep = v.page_data.episodes[std::min<unsigned>(v.selected, kPageSize - 1)];
    const uint32_t ch = chapter_number(v, v.selected);

    char ch_digits[16];
    if (ch < 1000) std::snprintf(ch_digits, sizeof(ch_digits), "%03lu", static_cast<unsigned long>(ch));
    else std::snprintf(ch_digits, sizeof(ch_digits), "%lu", static_cast<unsigned long>(ch));
    ui_pixel_label_set_text(player_chapter_num, ch_digits);

    if (v.book.tracks) {
        char book_line[128];
        std::snprintf(book_line, sizeof(book_line), "%s · %lu集",
                      shown(v.book.title).c_str(), static_cast<unsigned long>(v.book.tracks));
        ui_pixel_label_set_text(player_book, book_line);
    } else {
        ui_pixel_label_set_text(player_book, shown(v.book.title).c_str());
    }

    const std::string ep_shown = shown(ep.title);
    if (!ep_shown.empty()) {
        ui_pixel_label_set_text(player_title, ep_shown.c_str());
    } else {
        char fallback[24];
        std::snprintf(fallback, sizeof(fallback), "第%lu集", static_cast<unsigned long>(ch));
        ui_pixel_label_set_text(player_title, fallback);
    }

    uint32_t dot_col = UI_TEXT_DIM;
    bool vol_showing = false;
    if (v.volume_notice && static_cast<int32_t>(lv_tick_get() - v.volume_until_ms) < 0) {
        vol_showing = true;
        char vol[24];
        std::snprintf(vol, sizeof(vol), "音量 %u%%", unsigned(radio_player_volume()));
        ui_pixel_label_set_text(player_status, vol);
        ui_pixel_text_color(player_status, UI_AMBER);
        dot_col = UI_AMBER;
    } else {
        v.volume_notice = false;
        ui_pixel_label_set_text(player_status, v.started || v.player_ready ? status_text(playback.state) : PASSPORT_TR("准备中", "準備中"));
        dot_col = v.started || v.player_ready ? status_color(playback.state) : UI_TEXT_DIM;
        ui_pixel_text_color(player_status, dot_col);
    }
    lv_obj_set_width(player_status_box, vol_showing ? 110 : 82);
    lv_obj_set_width(player_status, vol_showing ? 90 : 62);
    if (dot_col != status_dot_color) {
        status_dot_color = dot_col;
        lv_obj_invalidate(player_status_box);
    }

    const bool has_sleep = !vol_showing && (v.sleep_chapter || v.sleep_deadline != 0);
    set_visible(player_sleep_pill, has_sleep);
    if (has_sleep) {
        if (v.sleep_chapter) {
            // Style setters relayout and repaint even when unchanged (250 ms refresh).
            if (lv_obj_get_style_text_font(player_sleep_label, LV_PART_MAIN) != &buddy_font_16)
                lv_obj_set_style_text_font(player_sleep_label, &buddy_font_16, 0);
            lv_obj_set_pos(player_sleep_label, 4, 0);
            lv_obj_set_height(player_sleep_label, 20);
            ui_pixel_label_set_text(player_sleep_label, "本章停");
            ui_pixel_text_color(player_sleep_label, UI_ACCENT);
        } else {
            const int64_t left = std::max<int64_t>(0, v.sleep_deadline - esp_timer_get_time()) / 1000000;
            char sb[16];
            std::snprintf(sb, sizeof(sb), "%02u:%02u", unsigned(left / 60), unsigned(left % 60));
            if (lv_obj_get_style_text_font(player_sleep_label, LV_PART_MAIN) != &lv_font_montserrat_14)
                lv_obj_set_style_text_font(player_sleep_label, &lv_font_montserrat_14, 0);
            lv_obj_set_pos(player_sleep_label, 4, 3);
            lv_obj_set_height(player_sleep_label, 18);
            ui_pixel_label_set_text(player_sleep_label, sb);
            ui_pixel_text_color(player_sleep_label, ui_theme_is_studio() ? UI_SECONDARY : UI_ACCENT);
        }
    }

    const char *note = v.message;
    if (!note && v.started && playback.state == RadioPlaybackState::Error) note = PASSPORT_TR("播放中断，按确定重试", "播放中斷，按確定重試");
    set_visible(player_note, note != nullptr);
    if (note) {
        ui_pixel_label_set_text(player_note, note);
        ui_pixel_text_color(player_note, UI_WARNING);
    }

    char time_buf[32];
    int bar_w = 1;
    if (v.started && playback.total && ep.duration) {
        const auto elapsed = std::min(ep.duration,
            static_cast<uint32_t>(uint64_t(playback.offset) * ep.duration / playback.total));
        std::snprintf(time_buf, sizeof(time_buf), "%02u:%02u / %02u:%02u",
                      unsigned(elapsed / 60), unsigned(elapsed % 60),
                      unsigned(ep.duration / 60), unsigned(ep.duration % 60));
        bar_w = std::max(1, static_cast<int>(216ULL * elapsed / ep.duration));
    } else if (ep.duration) {
        std::snprintf(time_buf, sizeof(time_buf), "--:-- / %02u:%02u",
                      unsigned(ep.duration / 60), unsigned(ep.duration % 60));
    } else {
        std::snprintf(time_buf, sizeof(time_buf), "00:00 / --:--");
    }
    if (bar_w != progress_px) {
        progress_px = bar_w;
        lv_obj_invalidate(player_progress);
    }
    ui_pixel_label_set_text(player_time, time_buf);
    ui_pixel_label_set_text(player_quality, v.resume.backup ? "32K" : "64K");
    set_footer(PASSPORT_TR("确定暂停 · 上下音量", "確定暫停 · 上下音量"), PASSPORT_TR("长按上定时 · 长按下切章", "長按上定時 · 長按下切章"));
}

void refresh() {
    if (!session) {
        show_group(list_group);
        ui_pixel_label_set_text(list_heading, PASSPORT_TR("听书", "聽書"));
        ui_pixel_label_set_text(list_counter, "");
        for (std::size_t r = 0; r < kListSlots; ++r) set_visible(list_cards[r], false);
        set_visible(list_empty, true);
        ui_pixel_label_set_text(list_empty, PASSPORT_TR("内存不足，请退出重试", "記憶體不足，請離開重試"));
        set_footer(PASSPORT_TR("长按确定返回", "長按確定返回"), "");
        return;
    }
    auto &v = *session;
    if (v.view == View::Menu) refresh_menu(v);
    else if (v.view == View::Player) refresh_player(v);
    else refresh_list(v);
}

// ---- Playback ----------------------------------------------------------

void play(Session &v) {
    v.waiting = {};
    if (v.selected >= v.page_data.count) return;
    const auto &ep = v.page_data.episodes[v.selected];
    if (!ep.playable()) { v.message = ep.paid ? PASSPORT_TR("此章节需要付费", "此章節需要付費") : PASSPORT_TR("此章节暂无音频", "此章節暫無音訊"); return; }
    if (!WifiManager::GetInstance().IsConnected()) {
        v.waiting = {WifiAction::Play, v.page, ep.id};
        v.message = PASSPORT_TR("等待 Wi-Fi 连接", "等待 Wi-Fi 連線");
        return;
    }
    if (!v.player_ready) {
        v.player_ready = radio_player_init(true);
        if (!v.player_ready) { v.message = PASSPORT_TR("音频启动失败，按确定重试", "音訊啟動失敗，按確定重試"); return; }
        v.online = false;
    }
    if (!v.online) {
        v.online = true;
        radio_player_set_network(true);
    }
    if (!radio_player_wait_idle(0)) { v.message = PASSPORT_TR("音频正在暂停，请稍后重试", "音訊正在暫停，請稍後重試"); return; }
    const bool same_chapter = v.book.episode == ep.id;
    const uint32_t stored = same_chapter && v.book.offset != kFinished ? v.book.offset : 0;
    const auto resume = podcast::EpisodeResume::from_bookmark(stored, ep);
    phone_relay::set_title(ep.title);
    if (resume.start(ep)) {
        v.resume = resume;
        v.urls_refreshed = false;
        v.started = true;
        v.advance_failed = false;
        v.save_at = esp_timer_get_time();
        v.message = nullptr;
        if (!same_chapter) v.book.offset = 0;
        v.book.episode = ep.id;
        v.book.page = v.page;
        v.book.chapter = chapter_number(v, v.selected);
        shelf_put(v, v.book);
    } else v.message = PASSPORT_TR("音频启动失败，按确定重试", "音訊啟動失敗，按確定重試");
}

bool resume_after_wifi(Session &v) {
    if (v.waiting.action == WifiAction::None || v.returning || !WifiManager::GetInstance().IsConnected()) return false;
    const auto pending = v.waiting;
    v.waiting = {};
    if (pending.action == WifiAction::Play) {
        if (v.view == View::Player && v.selected < v.page_data.count &&
            v.page_data.episodes[v.selected].id == pending.episode) play(v);
    } else {
        if (pending.episode) v.urls_refreshed = true;
        if (!fetch(v, pending.action == WifiAction::Episodes, pending.page, pending.episode)) v.autoplay = false;
    }
    return true;
}

void tick(lv_timer_t *t) {
    if (!session || exiting.load()) return;
    auto &v = *session;
    const bool screen_on = app_registry_screen_is_on();
    lv_timer_set_period(t, !screen_on ? 1000 : v.view == View::Player ? 50 : 250);
    if (v.shutting_down) return;

    bool dirty = finish_fetch(v);
    if (v.player_ready) {
        const bool online = WifiManager::GetInstance().IsConnected();
        if (v.online != online) {
            v.online = online;
            radio_player_set_network(online);
            if (online) v.urls_refreshed = false;
            dirty = true;
        }
    }
    if (resume_after_wifi(v)) dirty = true;
    if (v.sleep_deadline && esp_timer_get_time() >= v.sleep_deadline) {
        bedtime(v);
        dirty = true;
    } else if (v.returning && radio_player_deinit(0)) {
        save_progress(v, radio_player_episode());
        v.player_ready = v.returning = v.started = false;
        v.volume_notice = false;
        std::memset(meter_value, 0, sizeof(meter_value));
        v.view = View::Chapters;
        v.message = nullptr;
        dirty = true;
    } else if (v.pending_next && !v.returning &&
               (!v.player_ready || (!radio_player_is_playing() && radio_player_wait_idle(0)))) {
        v.pending_next = false;
        if (v.player_ready && v.started) save_progress(v, radio_player_episode());
        v.started = false;
        advance(v);
        dirty = true;
    } else if (v.view == View::Player && v.started) {
        const auto playback = radio_player_episode();
        const bool idle = !radio_player_is_playing() && radio_player_wait_idle(0);
        const auto &episode = v.page_data.episodes[v.selected];
        if (idle || esp_timer_get_time() - v.save_at >= 60000000) save_progress(v, playback);
        if (idle && !request && !v.returning && v.online && playback.state == RadioPlaybackState::Error) {
            if (v.resume.recover(episode, playback)) {
                v.message = nullptr;
                dirty = true;
            } else if (!v.urls_refreshed) {
                v.urls_refreshed = true;
                fetch(v, true, v.page, episode.id);
                dirty = true;
            }
        } else if (idle && playback.state == RadioPlaybackState::Finished) {
            v.started = false;
            if (v.sleep_chapter) bedtime(v);
            else advance(v);
            dirty = true;
        } else if (playback.state == RadioPlaybackState::Playing && v.message) {
            v.message = nullptr;
            dirty = true;
        }
    }
    if (!screen_on) return;
    update_status_bar(false);
    if (v.view == View::Player) render_meter(v);
    const uint32_t now = lv_tick_get();
    if (dirty || !last_refresh_ms || now - last_refresh_ms >= 250) {
        last_refresh_ms = now ? now : 1;
        refresh();
    }
}

// ---- Lifecycle ---------------------------------------------------------

void build_ui() {
    screen = lv_obj_create(nullptr);
    ui_pixel_background(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *top = ui_pixel_top_bar(screen);
    ui_pixel_wifi_bars_create(top, UI_STATUS_WIFI_X, 18, wifi_bars);
    lv_obj_t *name = ui_pixel_label(top, PASSPORT_TR("听书", "聽書"), &buddy_font_16, UI_TEXT);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 42, 0);
    battery = ui_pixel_battery_create(top, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);

    const bool studio = ui_theme_is_studio();

    menu_group = make_group(screen);
    make_label(menu_group, PASSPORT_TR("喜马拉雅 · 口袋书架", "喜馬拉雅 · 口袋書架"), 12, 32, 160, 20, UI_TEXT_DIM);
    menu_count_label = make_label(menu_group, "", 174, 34, 54, 18, UI_TEXT_DIM,
                                  &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    menu_hero_active = menu_hero_has_book = menu_shelf_active = false;
    menu_hero_progress = 0;
    for (bool &a : menu_tile_active) a = false;

    menu_hero = make_box(menu_group, 12, 54, 216, 66, UI_SURFACE);
    lv_obj_set_style_border_width(menu_hero, 1, 0);
    lv_obj_set_style_border_color(menu_hero, lv_color_hex(UI_BORDER), 0);
    if (studio) lv_obj_set_style_radius(menu_hero, 8, 0);
    lv_obj_add_event_cb(menu_hero, draw_menu_hero, LV_EVENT_DRAW_MAIN_END, nullptr);
    menu_hero_tag = ui_pixel_label(menu_hero, "", &buddy_font_16, UI_ACCENT);
    lv_obj_set_pos(menu_hero_tag, 46, 6);
    lv_obj_set_size(menu_hero_tag, 80, 20);
    menu_hero_meta = ui_pixel_label(menu_hero, "", &lv_font_montserrat_14, UI_TEXT_DIM);
    lv_obj_set_pos(menu_hero_meta, 128, 8);
    lv_obj_set_size(menu_hero_meta, 76, 18);
    lv_obj_set_style_text_align(menu_hero_meta, LV_TEXT_ALIGN_RIGHT, 0);
    menu_hero_title = ui_pixel_label(menu_hero, "", &buddy_font_16, UI_TEXT);
    lv_obj_set_pos(menu_hero_title, 46, 28);
    lv_obj_set_size(menu_hero_title, 160, 22);
    lv_label_set_long_mode(menu_hero_title, LV_LABEL_LONG_DOT);

    for (unsigned t = 0; t < 4; ++t) {
        const int gx = 12 + static_cast<int>(t % 2) * 112;
        const int gy = 126 + static_cast<int>(t / 2) * 52;
        menu_tiles[t] = make_box(menu_group, gx, gy, 104, 48, UI_SURFACE);
        lv_obj_set_style_border_width(menu_tiles[t], 1, 0);
        lv_obj_set_style_border_color(menu_tiles[t], lv_color_hex(UI_BORDER), 0);
        if (studio) lv_obj_set_style_radius(menu_tiles[t], 8, 0);
        lv_obj_add_event_cb(menu_tiles[t], draw_menu_tile, LV_EVENT_DRAW_MAIN_END,
                            reinterpret_cast<void *>(static_cast<uintptr_t>(t)));
        menu_tile_labels[t] = ui_pixel_label(menu_tiles[t], "", &buddy_font_16, UI_TEXT_DIM);
        lv_obj_set_pos(menu_tile_labels[t], 12, 4);
        lv_obj_set_size(menu_tile_labels[t], 84, 20);
        lv_label_set_long_mode(menu_tile_labels[t], LV_LABEL_LONG_DOT);
        menu_tile_subs[t] = ui_pixel_label(menu_tiles[t], "", &buddy_font_16, UI_TEXT_DIM);
        lv_obj_set_pos(menu_tile_subs[t], 12, 24);
        lv_obj_set_size(menu_tile_subs[t], 84, 20);
        lv_label_set_long_mode(menu_tile_subs[t], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_opa(menu_tile_subs[t], LV_OPA_70, 0);
    }

    menu_shelf_row = make_box(menu_group, 12, 234, 216, 30, UI_SURFACE);
    lv_obj_set_style_border_width(menu_shelf_row, 1, 0);
    lv_obj_set_style_border_color(menu_shelf_row, lv_color_hex(UI_BORDER), 0);
    if (studio) lv_obj_set_style_radius(menu_shelf_row, 6, 0);
    lv_obj_add_event_cb(menu_shelf_row, draw_menu_shelf, LV_EVENT_DRAW_MAIN_END, nullptr);
    menu_shelf_label = ui_pixel_label(menu_shelf_row, "", &buddy_font_16, UI_TEXT_DIM);
    lv_obj_set_pos(menu_shelf_label, 28, 5);
    lv_obj_set_size(menu_shelf_label, 148, 20);
    menu_shelf_arrow = ui_pixel_label(menu_shelf_row, ">", &lv_font_montserrat_14, UI_TEXT_DIM);
    lv_obj_set_pos(menu_shelf_arrow, 182, 7);
    lv_obj_set_size(menu_shelf_arrow, 22, 18);
    lv_obj_set_style_text_align(menu_shelf_arrow, LV_TEXT_ALIGN_RIGHT, 0);

    list_group = make_group(screen);
    list_heading = make_label(list_group, "", 12, 34, 136, 20, UI_ACCENT);
    list_counter = make_label(list_group, "", 150, 34, 78, 20, UI_TEXT_DIM,
                              &buddy_font_16, LV_TEXT_ALIGN_RIGHT);
    for (std::size_t r = 0; r < kListSlots; ++r) {
        const int y = 60 + static_cast<int>(r) * 68;
        list_cards[r] = make_box(list_group, 12, y, 212, 62, UI_SURFACE);
        lv_obj_set_style_border_width(list_cards[r], 1, 0);
        lv_obj_set_style_border_color(list_cards[r], lv_color_hex(UI_BORDER), 0);
        if (studio) lv_obj_set_style_radius(list_cards[r], 8, 0);
        list_bars[r] = make_accent_bar(list_cards[r], 62);
        list_titles[r] = ui_pixel_label(list_cards[r], "", &buddy_font_16, UI_TEXT_DIM);
        lv_obj_set_pos(list_titles[r], 10, 7);
        lv_obj_set_size(list_titles[r], 192, 22);
        lv_label_set_long_mode(list_titles[r], LV_LABEL_LONG_DOT);
        list_metas[r] = ui_pixel_label(list_cards[r], "", &buddy_font_16, UI_TEXT_DIM);
        lv_obj_set_pos(list_metas[r], 10, 35);
        lv_obj_set_size(list_metas[r], 192, 20);
        lv_label_set_long_mode(list_metas[r], LV_LABEL_LONG_DOT);
    }
    scroll_first = scroll_visible = scroll_total = 0;
    list_scroll = make_box(list_group, 230, 60, 3, 198, UI_BG);
    lv_obj_set_style_bg_opa(list_scroll, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(list_scroll, draw_list_scroll, LV_EVENT_DRAW_MAIN, nullptr);
    list_empty = make_label(list_group, "", 12, 132, 216, 48, UI_TEXT_DIM,
                            &buddy_font_16, LV_TEXT_ALIGN_CENTER, LV_LABEL_LONG_WRAP);

    player_group = make_group(screen);
    player_art = make_box(player_group, 12, 34, 64, 74, UI_BG);
    lv_obj_set_style_bg_opa(player_art, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(player_art, draw_player_art, LV_EVENT_DRAW_MAIN, nullptr);

    status_dot_color = 0;
    player_status_box = make_box(player_group, 86, 33, 82, 22, UI_SURFACE_ALT);
    lv_obj_set_style_border_width(player_status_box, 1, 0);
    lv_obj_set_style_border_color(player_status_box, lv_color_hex(UI_BORDER), 0);
    if (studio) lv_obj_set_style_radius(player_status_box, 4, 0);
    lv_obj_add_event_cb(player_status_box, draw_status_badge, LV_EVENT_DRAW_MAIN, nullptr);
    player_status = ui_pixel_label(player_status_box, "", &buddy_font_16, UI_TEXT_DIM);
    lv_obj_set_pos(player_status, 15, 0);
    lv_obj_set_size(player_status, 62, 20);

    player_sleep_pill = make_box(player_group, 172, 33, 56, 22, UI_SURFACE);
    lv_obj_set_style_border_width(player_sleep_pill, 1, 0);
    lv_obj_set_style_border_color(player_sleep_pill, lv_color_hex(UI_BORDER), 0);
    if (studio) lv_obj_set_style_radius(player_sleep_pill, 4, 0);
    lv_obj_add_flag(player_sleep_pill, LV_OBJ_FLAG_HIDDEN);
    player_sleep_label = ui_pixel_label(player_sleep_pill, "", &lv_font_montserrat_14, UI_ACCENT);
    lv_obj_set_pos(player_sleep_label, 4, 3);
    lv_obj_set_size(player_sleep_label, 48, 18);
    lv_obj_set_style_text_align(player_sleep_label, LV_TEXT_ALIGN_CENTER, 0);

    make_label(player_group, "CH", 86, 68, 24, 18, UI_TEXT_DIM, &lv_font_montserrat_14);
    player_chapter_num = make_label(player_group, "001", 112, 56, 116, 34, UI_TEXT, &ui_digits_32);
    player_book = make_label(player_group, "", 86, 92, 142, 20, UI_TEXT_DIM);

    lv_obj_t *title_card = make_box(player_group, 12, 116, 216, 54, UI_SURFACE);
    lv_obj_set_style_border_width(title_card, 1, 0);
    lv_obj_set_style_border_color(title_card, lv_color_hex(UI_BORDER), 0);
    if (studio) lv_obj_set_style_radius(title_card, 8, 0);
    make_accent_bar(title_card, 54);
    player_title = ui_pixel_label(title_card, "", &buddy_font_16, UI_TEXT);
    lv_obj_set_pos(player_title, 12, 6);
    lv_obj_set_size(player_title, 192, 42);
    lv_label_set_long_mode(player_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(player_title, 2, 0);

    player_note = make_label(player_group, "", 12, 172, 216, 20, UI_WARNING,
                             &buddy_font_16, LV_TEXT_ALIGN_CENTER);
    player_meter = make_box(player_group, 12, 194, 216, 30, UI_BG);
    std::memset(meter_value, 0, sizeof(meter_value));
    lv_obj_add_event_cb(player_meter, draw_meter, LV_EVENT_DRAW_MAIN, nullptr);

    progress_px = 1;
    player_progress = make_box(player_group, 12, 231, 216, 10, UI_BG);
    lv_obj_set_style_bg_opa(player_progress, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(player_progress, draw_player_progress, LV_EVENT_DRAW_MAIN, nullptr);

    player_time = make_label(player_group, "", 12, 245, 142, 20, UI_TEXT_DIM,
                             &lv_font_montserrat_14, LV_TEXT_ALIGN_LEFT);
    player_quality = make_label(player_group, "", 158, 245, 70, 20, UI_TEXT_DIM,
                                &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);

    footer_primary = ui_pixel_footer(screen, "", "", &buddy_font_16);
    footer_secondary = lv_obj_get_child(screen, lv_obj_get_index(footer_primary) + 1);
    status_at = 0;
    last_refresh_ms = 0;
}

void apply_intent(Session &v, const voice_intent::Request &intent) {
    using voice_intent::Source;
    if (intent.stop_minutes) set_sleep(v, intent.stop_minutes, false);
    if (intent.source == Source::AudiobookResume) {
        if (v.shelf.count) resume_book(v, 0, View::Menu);
        else v.message = PASSPORT_TR("书架还没有书，请先选一本", "書架還沒有書，請先選一本");
        return;
    }
    if (intent.source == Source::AudiobookSearch) {
        // A book already on the shelf continues from its bookmark.
        for (unsigned i = 0; i < v.shelf.count; ++i) {
            if (strcasestr(v.shelf.books[i].title, intent.name)) { resume_book(v, i, View::Menu); return; }
        }
        std::memcpy(v.query, intent.name, sizeof(v.query));
        v.autoplay = true;
        open_feed(v, Feed::Search);
        return;
    }
    v.autoplay = true;
    open_feed(v, Feed::Hot);
}

void start() {
    if (!bsp_lvgl_lock(1000)) return;
    exiting.store(false);
    session = new (std::nothrow) Session;
    const auto intent = voice_intent::take(APP_ID_AUDIOBOOK);
    if (session) {
        session->shelf = load_shelf();
        if (intent.source != voice_intent::Source::None) apply_intent(*session, intent);
    }
    build_ui();
    update_status_bar(true);
    refresh();
    lv_screen_load(screen);
    timer = lv_timer_create(tick, 250, nullptr);
    bsp_lvgl_unlock();
}

bool prepare_stop() {
    exiting.store(true);
    if (!bsp_lvgl_lock(20)) return false;
    bool ready = true;
    if (request) {
        request->cancel.store(true);
        if (request->done.load(std::memory_order_acquire)) {
            delete request;
            request = nullptr;
        } else ready = false;
    }
    if (session && session->player_ready) {
        if (radio_player_deinit(0)) {
            save_progress(*session, radio_player_episode());
            session->player_ready = false;
        } else ready = false;
    }
    bsp_lvgl_unlock();
    return ready;
}

void stop() {
    if (!bsp_lvgl_lock(-1)) return;
    if (timer) { lv_timer_delete(timer); timer = nullptr; }
    if (screen) { lv_obj_delete(screen); screen = nullptr; }
    menu_group = list_group = player_group = nullptr;
    footer_primary = footer_secondary = nullptr;
    menu_count_label = list_heading = list_counter = list_scroll = list_empty = nullptr;
    menu_hero = menu_hero_tag = menu_hero_meta = menu_hero_title = nullptr;
    menu_shelf_row = menu_shelf_label = menu_shelf_arrow = nullptr;
    for (std::size_t i = 0; i < 4; ++i) menu_tiles[i] = menu_tile_labels[i] = menu_tile_subs[i] = nullptr;
    menu_hero_active = menu_hero_has_book = menu_shelf_active = false;
    menu_hero_progress = 0;
    for (bool &a : menu_tile_active) a = false;
    scroll_first = scroll_visible = scroll_total = 0;
    player_art = player_book = player_status_box = player_status = nullptr;
    player_sleep_pill = player_sleep_label = player_chapter_num = nullptr;
    player_title = player_note = player_meter = player_progress = player_time = player_quality = nullptr;
    status_dot_color = 0;
    progress_px = 1;
    for (auto &bar : wifi_bars) bar = nullptr;
    battery = {};
    for (std::size_t i = 0; i < kListSlots; ++i) list_cards[i] = list_bars[i] = list_titles[i] = list_metas[i] = nullptr;
    std::memset(meter_value, 0, sizeof(meter_value));
    delete session;
    session = nullptr;
    bsp_lvgl_unlock();
}

bool back() {
    if (!bsp_lvgl_lock(100)) return true;
    const bool nested = session && session->view != View::Menu;
    if (nested) {
        auto &v = *session;
        v.waiting = {};
        if (request) request->cancel.store(true);
        v.autoplay = v.advancing = v.pending_next = false;
        if (v.view == View::Player && v.player_ready) {
            v.returning = true;
            v.message = "正在停止播放";
        } else {
            v.volume_notice = false;
            std::memset(meter_value, 0, sizeof(meter_value));
            if (v.view == View::Player) v.view = View::Chapters;
            else if (v.view == View::Chapters) v.view = v.origin;
            else v.view = View::Menu;
            if (v.view == View::Shelf && !v.shelf.count) v.view = View::Menu;
            v.message = nullptr;
        }
        refresh();
    }
    bsp_lvgl_unlock();
    return nested;
}

void on_menu_key(Session &v, uint8_t button) {
    Entry entries[kMenuSlots];
    const unsigned count = menu_entries(v, entries);
    if (button == BSP_BTN_UP && v.menu) --v.menu;
    if (button == BSP_BTN_DOWN && v.menu + 1 < count) ++v.menu;
    if (button != BSP_BTN_OK || v.menu >= count) return;
    v.message = nullptr;
    switch (entries[v.menu]) {
        case Entry::Resume: resume_book(v, 0, View::Menu); break;
        case Entry::Shelf: v.view = View::Shelf; v.shelf_index = 0; break;
        case Entry::Hot: open_feed(v, Feed::Hot); break;
        case Entry::Mystery: open_feed(v, Feed::Mystery); break;
        case Entry::History: open_feed(v, Feed::History); break;
        case Entry::Classics: open_feed(v, Feed::Classics); break;
    }
}

void on_key(uint8_t button, app_btn_event_t event, uint16_t) {
    if ((event != BTN_EVT_CLICK && event != BTN_EVT_LONG) || !bsp_lvgl_lock(100)) return;
    if (!session || exiting.load() || session->returning || session->shutting_down) { bsp_lvgl_unlock(); return; }
    auto &v = *session;
    const unsigned previous_listing = v.book_index, previous_episode = v.selected;
    const bool remove_confirmed = v.remove_armed;
    if (remove_confirmed) { v.remove_armed = false; v.message = nullptr; }
    if (v.view == View::Menu && event == BTN_EVT_CLICK && !request) {
        on_menu_key(v, button);
    } else if (v.view == View::Shelf && !request) {
        if (event == BTN_EVT_LONG) {
            if (button == BSP_BTN_UP && v.shelf.count && !remove_confirmed) {
                v.remove_armed = true;
                v.message = PASSPORT_TR("再长按上键确认移出", "再長按上鍵確認移出");
            } else if (button == BSP_BTN_UP && v.shelf.count) {
                shelf_remove(v, v.shelf_index);
                if (v.shelf_index && v.shelf_index >= v.shelf.count) --v.shelf_index;
                v.message = v.shelf.count ? PASSPORT_TR("已移出书架", "已移出書架") : nullptr;
                if (!v.shelf.count) { v.view = View::Menu; v.menu = 0; }
            }
        } else if (button == BSP_BTN_UP && v.shelf_index) { --v.shelf_index; v.message = nullptr; }
        else if (button == BSP_BTN_DOWN && v.shelf_index + 1 < v.shelf.count) { ++v.shelf_index; v.message = nullptr; }
        else if (button == BSP_BTN_OK) resume_book(v, v.shelf_index, View::Shelf);
    } else if (v.view == View::Books && !request) {
        if (event == BTN_EVT_CLICK) {
            if (button == BSP_BTN_UP && v.book_index) { --v.book_index; v.message = nullptr; }
            if (button == BSP_BTN_DOWN && v.book_index + 1 < v.books.count) { ++v.book_index; v.message = nullptr; }
            if (button == BSP_BTN_OK) {
                if (v.books.count) open_book(v, book_from_listing(v, v.books.items[v.book_index]), View::Books);
                else fetch(v, false);
            }
        } else if (button == BSP_BTN_UP) {
            fetch(v, false);
        }
    } else if (v.view == View::Chapters && !request) {
        if (event == BTN_EVT_LONG) {
            if (button == BSP_BTN_UP && v.page > 1) fetch(v, true, v.page - 1);
            if (button == BSP_BTN_DOWN && has_more_pages(v)) fetch(v, true, v.page + 1);
        } else if (button == BSP_BTN_UP && v.selected) { --v.selected; v.message = nullptr; }
        else if (button == BSP_BTN_DOWN && v.selected + 1 < v.page_data.count) { ++v.selected; v.message = nullptr; }
        else if (button == BSP_BTN_UP && v.page > 1) { v.select_last = fetch(v, true, v.page - 1); }
        else if (button == BSP_BTN_DOWN && v.page_data.count && has_more_pages(v)) fetch(v, true, v.page + 1);
        else if (button == BSP_BTN_OK) {
            if (!v.page_data.count) fetch(v, true, v.page);
            else if (v.page_data.episodes[v.selected].paid) v.message = PASSPORT_TR("此章节需要付费", "此章節需要付費");
            else {
                enter_player(v);
                play(v);
            }
        }
    } else if (v.view == View::Player) {
        if (event == BTN_EVT_LONG) {
            if (button == BSP_BTN_UP) cycle_sleep(v);
            else if (button == BSP_BTN_DOWN && !request && !v.pending_next) {
                if (v.player_ready && radio_player_is_playing()) radio_player_set_playing(false);
                v.waiting = {};
                v.pending_next = true;
                v.message = PASSPORT_TR("正在切换下一章", "正在切換下一章");
            }
        } else if (button == BSP_BTN_OK && !request && !v.pending_next) {
            if (v.player_ready && radio_player_is_playing()) {
                radio_player_set_playing(false);
                v.message = nullptr;
            } else if (v.advance_failed) {
                advance(v);
            } else {
                const auto state = radio_player_episode();
                if (v.started && radio_player_wait_idle(0)) save_progress(v, state);
                const auto &ep = v.page_data.episodes[v.selected];
                if ((v.started && state.state == RadioPlaybackState::Error) || (!ep.playable() && !ep.paid)) {
                    v.urls_refreshed = true;
                    fetch(v, true, v.page, ep.id);
                } else play(v);
            }
        } else if (button == BSP_BTN_UP || button == BSP_BTN_DOWN) {
            radio_player_set_volume(static_cast<uint8_t>(std::clamp(
                int(radio_player_volume()) + (button == BSP_BTN_UP ? 5 : -5), 0, 100)));
            v.volume_notice = true;
            v.volume_until_ms = lv_tick_get() + 2000;
        }
    }
    if (event == BTN_EVT_CLICK && (button == BSP_BTN_UP || button == BSP_BTN_DOWN) &&
        (v.book_index != previous_listing || v.selected != previous_episode)) {
        v.waiting = {};
        v.autoplay = false;
    }
    refresh();
    bsp_lvgl_unlock();
}
} // namespace

size_t read_shelf_summary(ShelfItem *out, size_t cap) {
    if (!out || !cap) return 0;
    const Shelf shelf = load_shelf();
    const size_t n = std::min<size_t>(cap, shelf.count);
    for (size_t i = 0; i < n; ++i) {
        const Book &book = shelf.books[i];
        out[i].chapter = book.chapter;
        out[i].tracks = book.tracks;
        out[i].finished = book.offset == kFinished;
        std::snprintf(out[i].title, sizeof(out[i].title), "%s", book.title);
    }
    return n;
}

} // namespace audiobook

extern const passport_app_t g_audiobook_app = {
    .id = APP_ID_AUDIOBOOK,
    .name = PASSPORT_TR("听书", "聽書"),
    .en_name = "AUDIOBOOK",
    .desc = PASSPORT_TR("长篇有声书与睡前定时", "長篇有聲書與睡前定時"),
    .tag = "Wi-Fi",
    .theme_color = 0xD9A86C,
    .init = nullptr,
    .start = audiobook::start,
    .stop = audiobook::stop,
    .on_key = audiobook::on_key,
    .prepare_stop = audiobook::prepare_stop,
    .on_back = audiobook::back,
    .key = "audiobook", .in_launcher = true, .openable = true, .toggleable = true,
    .default_enabled = true, .streaming = true,
    .heap_largest_kb = 24, .heap_free_kb = 48,
};
