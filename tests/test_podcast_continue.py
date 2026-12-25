"""After a finished episode, continue moves only towards newer ones and never replays a heard one."""
from pathlib import Path
import subprocess
import tempfile

from test_episode_bookmark import ROOT, PRELUDE, function


def program():
    source = (ROOT / 'main/apps/podcast/app_podcast.cc').read_text(encoding='utf-8')
    code = '#include <atomic>\n#include <vector>\n' + PRELUDE + '''
unsigned podcast::match_program(const ProgramList &p,const char*) { return p.count; }
enum app_btn_event_t { BTN_EVT_CLICK, BTN_EVT_LONG };
constexpr uint8_t BSP_BTN_UP = 0, BSP_BTN_DOWN = 1, BSP_BTN_OK = 2;
bool bsp_lvgl_lock(int) { return true; }
void bsp_lvgl_unlock() {}
uint32_t lv_tick_get() { return 0; }
EpisodePlayback playback{};
EpisodePlayback radio_player_episode() { return playback; }
bool radio_player_is_playing() { return false; }
void radio_player_set_playing(bool) {}
uint8_t radio_player_volume() { return 50; }
void radio_player_set_volume(uint8_t) {}
'''
    code += source[source.index('namespace podcast {'):source.index('Session *session;')]
    code += '''Session *session{}; Request *request{}; std::atomic<bool> exiting{false};
void fetch_task(void*) {} unsigned meter_value[18]{}; void refresh() {}
Bookmark stored{};
Bookmark load_bookmark(uint32_t) { return stored; }
void save_recent(Session &v, const Recent &r) { v.recent=r; }
'''
    for sig in ('uint8_t played_percent(const Episode &ep, const EpisodePlayback &playback)',
                'void save_progress(Session &v, EpisodePlayback playback)',
                'bool fetch(Session &v, unsigned page = 1, uint32_t retry_episode = 0, Landing landing = Landing::Bookmark)',
                'void play(Session &v)', 'void open_program(Session &v)', 'void open_feed(Session &v, Feed feed)',
                'void open_resume(Session &v)', 'unsigned menu_count(const Session &v)',
                'Feed menu_feed(const Session &v, unsigned index)', 'bool finish_fetch(Session &v)',
                'bool resume_after_wifi(Session &v)',
                'void on_key(uint8_t button, app_btn_event_t event, uint16_t)'):
        code += function(source, sig)
    return code + '} }\n' + r'''
using namespace podcast;
const char *const kNothingNew = "暂无可播放的新单集";
const char *const kChoose = "上次已听完，请选择单集";
const char *const kNothing = "暂无可播放单集";
constexpr uint32_t kDay = 86400, kEpoch = 1700000000;
constexpr auto kNew = PageOrder::NewestFirst, kOld = PageOrder::OldestFirst;

struct Item { uint32_t id, day; bool free = true; };
struct Show { PageOrder order; std::vector<Item> items; };
unsigned pages_fetched;

// Answer one request the way the catalog does.
void answer(Session &v, const Show &show) {
    assert(request && !request->done);
    auto &page = request->result;
    page = {};
    page.order = show.order;
    page.total = show.items.size();
    for (std::size_t i = (request->page - 1) * kPageSize; i < show.items.size() && page.count < kPageSize; ++i) {
        const auto &item = show.items[i];
        auto &ep = page.episodes[page.count++];
        ep.id = item.id;
        ep.created = kEpoch + item.day * kDay;
        ep.paid = !item.free;
        ep.url.reset(new char[16]);
        std::snprintf(ep.url.get(), 16, "ep-%u", unsigned(item.id));
    }
    ++pages_fetched;
    request->ok = request->done = true;
    assert(finish_fetch(v));
}

// Open a show as Continue listening, or by voice ("the latest episode").
// Returns the id that starts playing, 0 when nothing does.
uint32_t listen(Session &v, const Show &show, Bookmark bookmark, bool voice = false, bool latest = false) {
    delete request;
    request = nullptr;
    v = Session{};
    stored = bookmark;
    url.clear();
    pages_fetched = 0;
    if (voice) {
        v.feed = Feed::Search;
        v.programs.count = 1;
        v.programs.items[0].id = 10;
        v.autoplay = true;
        v.latest = latest;
        open_program(v);
    } else {
        v.recent.program = 10;
        std::snprintf(v.recent.title, sizeof(v.recent.title), "show");
        open_resume(v);
    }
    while (request) { assert(pages_fetched < 4); answer(v, show); }
    assert(!v.autoplay && (v.view == View::Player) == !url.empty());
    if (url.empty()) return 0;
    const auto id = v.page_data.episodes[v.selected].id;
    assert(url == "ep-" + std::to_string(id));
    return id;
}

Bookmark finished_at(const Show &show, unsigned index) {
    return {show.items[index].id, index / kPageSize + 1, kFinishedBookmark};
}

void key(Session &v, uint8_t button, app_btn_event_t event) { session = &v; on_key(button, event, 0); }

int main() {
    Session v{};
    // Every list length, order, free/paid mix and finished position: play the nearest
    // newer free episode of this or the neighbouring page, else stop with the reason.
    unsigned cases = 0;
    for (const auto order : {kNew, kOld}) for (unsigned n = 1; n <= 8; ++n) for (unsigned mask = 0; mask < 1u << n; ++mask) {
        Show show{order, {}};
        for (unsigned i = 0; i < n; ++i) {
            const uint32_t age = order == kNew ? n - i : i + 1;  // id and day grow with the publish date
            show.items.push_back({age, age, (mask >> i & 1u) != 0});
        }
        for (unsigned from = 0; from < n; ++from, ++cases) {
            uint32_t expected = 0;
            bool end = true;
            for (unsigned at = from; order == kNew ? at-- > 0 : ++at < n;) {
                const int hop = int(at / kPageSize) - int(from / kPageSize);
                if (hop > 1 || hop < -1) { end = false; break; }
                if (show.items[at].free) { expected = show.items[at].id; break; }
            }
            const auto played = listen(v, show, finished_at(show, from));
            assert(played == expected && pages_fetched <= 2);
            assert(played ? played > show.items[from].id && requested == 0
                          : !std::strcmp(v.message, end ? kNothingNew : kChoose));
        }
    }
    assert(cases > 7000);

    // Heard to the end, a show stays quiet until it publishes again. A paid newest
    // episode used to send playback back and forth between the two below it.
    Show daily{kNew, {{23, 23, false}, {22, 22}, {21, 21}, {20, 20}}};
    assert(listen(v, daily, finished_at(daily, 2)) == 22);
    for (int again = 0; again < 3; ++again) assert(!listen(v, daily, finished_at(daily, 1)) && !std::strcmp(v.message, kNothingNew));
    daily.items.insert(daily.items.begin(), {24, 24});
    assert(listen(v, daily, {22, 1, kFinishedBookmark}) == 24);

    // An old episode pinned on top is neither newer nor where listening starts.
    Show pinned{kNew, {{1, 0}, {30, 300}, {29, 299}, {28, 298}}};
    assert(listen(v, pinned, finished_at(pinned, 2)) == 30);
    assert(!listen(v, pinned, finished_at(pinned, 1)) && !std::strcmp(v.message, kNothingNew) && v.selected == 1);
    pinned.items.insert(pinned.items.begin() + 1, {31, 301});
    assert(listen(v, pinned, {30, 1, kFinishedBookmark}) == 31);
    assert(listen(v, pinned, {}) == 31 && listen(v, pinned, {}, true, true) == 31);
    assert(!listen(v, pinned, finished_at(pinned, 0)) && !std::strcmp(v.message, kChoose));
    for (auto &item : pinned.items) item.free = item.id == 1;
    assert(listen(v, pinned, {}) == 1);                        // still better than silence
    const Show batch{kNew, {{41, 100}, {42, 101}, {40, 90}}};  // one upload batch, listed the other way round
    assert(listen(v, batch, finished_at(batch, 1)) == 41 && listen(v, batch, {}) == 41);
    const Show moved{kNew, {{9, 90}, {8, 89}, {7, 88}, {3, 10}, {6, 60}, {5, 59}}};  // only page 1 has pins
    assert(listen(v, moved, finished_at(moved, 4)) == 3);

    // "The latest episode" of an oldest-first show is its last, not its first.
    Show serial{kOld, {{1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}, {6, 6}, {7, 7}, {8, 8}}};
    assert(listen(v, serial, {2, 1, 64000}, true, true) == 8 && v.page == 3 && pages_fetched == 2);
    serial.items.back().free = false;
    assert(listen(v, serial, {}, true, true) == 7);
    serial.items.resize(6);
    serial.items.back().free = false;
    assert(listen(v, serial, {}, true, true) == 5);
    serial.items.resize(2);
    assert(listen(v, serial, {}, true, true) == 2 && pages_fetched == 1);
    assert(listen(v, serial, {}, true, false) == 1);

    // Without a list order there is nothing to go by: ask.
    const Show unknown{PageOrder::Unknown, {{3, 3}, {2, 2}, {1, 1}}};
    assert(!listen(v, unknown, finished_at(unknown, 1)) && !std::strcmp(v.message, kChoose) && v.selected == 1);
    // Unfinished bookmarks resume where they were; a vanished one starts over on page 1.
    assert(listen(v, daily, {21, 2, 64000}) == 21 && requested == 48000);
    assert(listen(v, daily, {99, 2, kFinishedBookmark}) == 24 && v.page == 1);
    const Show silent{kNew, {{2, 2, false}, {1, 1, false}}};
    assert(!listen(v, silent, {}) && !std::strcmp(v.message, kNothing));

    // Finishing writes the finished mark, never offset 0; choosing the episode again starts over.
    listen(v, daily, {});
    save_progress(v, {RadioPlaybackState::Stopped, 5000, 9000});
    assert(v.bookmark.episode == 24 && v.bookmark.offset == 5000);
    save_progress(v, {RadioPlaybackState::Finished, 9000, 9000});
    assert(v.bookmark.offset == kFinishedBookmark);
    play(v);
    assert(url == "ep-24" && requested == 0);
    save_progress(v, {RadioPlaybackState::Stopped, 4000, 9000});
    assert(v.bookmark.offset == 4000);
    static_assert(kFinishedBookmark != 0 && (kFinishedBookmark & kBackupBookmark) == 0);

    // Hot feed: a show heard to the end hands over to the next recommendation, three at most.
    listen(v, daily, {});
    v = Session{};
    v.feed = Feed::Hot;
    v.autoplay = true;
    v.programs.count = 5;
    for (unsigned i = 0; i < 5; ++i) v.programs.items[i].id = 10 + i;
    stored = finished_at(daily, 0);
    url.clear();
    open_program(v);
    answer(v, daily);
    assert(url.empty() && v.program == 1 && request && v.autoplay);
    answer(v, daily);
    assert(url.empty() && v.program == 2 && request);
    answer(v, daily);
    assert(url.empty() && v.program == 2 && !request && !v.autoplay && !std::strcmp(v.message, kNothingNew));

    // Opening a show by hand moves the cursor past the finished episode without playing.
    v = Session{};
    v.programs.count = 1;
    v.programs.items[0].id = 10;
    stored = finished_at(daily, 3);
    open_program(v);
    answer(v, daily);
    assert(url.empty() && !request && v.page == 2 && v.selected == 0 && v.view == View::Episodes);
    stored = finished_at(daily, 2);
    open_program(v);
    answer(v, daily);
    assert(url.empty() && v.selected == 0 && v.page_data.episodes[0].id == 24);

    // The step to the neighbouring page waits for Wi-Fi...
    const Show weekly{kNew, {{9, 9}, {8, 8}, {7, 7}, {6, 6}, {5, 5}, {4, 4}, {3, 3}, {2, 2}, {1, 1}}};
    const auto wait_for_step = [&] {
        delete request;
        request = nullptr;
        v = Session{};
        v.recent.program = 10;
        std::snprintf(v.recent.title, sizeof(v.recent.title), "show");
        stored = finished_at(weekly, 3);
        url.clear();
        wifi_connected = true;
        open_resume(v);
        assert(request && request->page == 2);
        wifi_connected = false;
        answer(v, weekly);
        assert(!request && url.empty() && v.waiting.page == 1 && v.landing == Landing::Newer && v.autoplay);
    };
    wait_for_step();
    wifi_connected = true;
    assert(resume_after_wifi(v));
    answer(v, weekly);
    assert(url == "ep-7" && v.page == 1 && v.selected == 2 && !v.autoplay);
    // ...unless the listener takes over: their page turn neither plays nor jumps.
    wait_for_step();
    key(v, BSP_BTN_DOWN, BTN_EVT_LONG);
    assert(!v.autoplay && v.waiting.page == 3 && v.landing == Landing::Bookmark);
    wifi_connected = true;
    assert(resume_after_wifi(v));
    answer(v, weekly);
    assert(url.empty() && !request && v.page == 3 && v.selected == 0 && v.view == View::Episodes);
    // UP from a page's first item lands on the last item above, also after waiting.
    wifi_connected = false;
    key(v, BSP_BTN_UP, BTN_EVT_CLICK);
    wifi_connected = true;
    assert(v.waiting.page == 2 && resume_after_wifi(v));
    answer(v, weekly);
    assert(url.empty() && v.page == 2 && v.selected == 2);
    // A page turn after a cancelled step starts from its own rules again.
    wifi_connected = false;
    key(v, BSP_BTN_UP, BTN_EVT_LONG);
    assert(v.landing == Landing::Bookmark);
    key(v, BSP_BTN_UP, BTN_EVT_CLICK);
    assert(v.waiting.action == WifiAction::None && v.selected == 1);
    wifi_connected = true;
    key(v, BSP_BTN_DOWN, BTN_EVT_LONG);
    answer(v, weekly);
    assert(v.page == 3 && v.selected == 0);

    // Deck progress: by time, or by bytes when the catalog lists no duration.
    Episode ep{};
    assert(played_percent(ep, {RadioPlaybackState::Playing, 50, 0}) == 0);
    assert(played_percent(ep, {RadioPlaybackState::Playing, 50, 200}) == 25);
    ep.duration = 3600;
    assert(played_percent(ep, {RadioPlaybackState::Playing, 50, 200}) == 25);
    assert(played_percent(ep, {RadioPlaybackState::Playing, 300, 200}) == 100);
    ep.duration = UINT32_MAX;
    assert(played_percent(ep, {RadioPlaybackState::Playing, UINT32_MAX - 1, UINT32_MAX}) == 99);

    delete request;
    request = nullptr;
    printf("Podcast continue: %u list/paid/position cases, pinned, latest, unknown order, finished mark, next show, manual open, Wi-Fi wait and takeover PASS\n", cases);
    return 0;
}
'''


with tempfile.TemporaryDirectory(prefix='podcast-continue-') as directory:
    test = Path(directory) / 'podcast.cc'
    binary = Path(directory) / 'podcast'
    test.write_text(program(), encoding='utf-8')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(ROOT / 'main'),
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
