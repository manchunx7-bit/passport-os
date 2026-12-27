"""Exercise both apps' playback and bookmark writes without an MCU or network."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PRELUDE = r'''
#include "app_locale.h"
#include "apps/podcast/episode_bookmark.h"
#include "apps/podcast/podcast_catalog.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
namespace voice_intent { constexpr size_t kNameBytes = 64; }
bool wifi_connected = true;
struct WifiManager {
    static WifiManager GetInstance() { return {}; }
    bool IsConnected() const { return wifi_connected; }
};
bool radio_player_init(bool) { return true; }
void radio_player_set_network(bool) {}
bool radio_player_wait_idle(uint32_t) { return true; }
std::string url;
uint32_t requested;
namespace phone_relay { void set_title(const char *) {} bool active() { return false; } bool connected() { return false; } }
bool radio_player_play_episode(const char *next, uint32_t offset) {
    url = next; requested = offset; return true;
}
int64_t esp_timer_get_time() { return 1; }
using nvs_handle_t = int;
constexpr int ESP_OK = 0, NVS_READWRITE = 1;
int nvs_open(const char *, int, int *handle) { *handle = 1; return ESP_OK; }
int nvs_set_blob(int, const char *, const void *, size_t) { return ESP_OK; }
int nvs_commit(int) { return ESP_OK; }
void nvs_close(int) {}
constexpr int pdPASS = 1;
int xTaskCreate(void (*)(void *), const char *, int, void *, int, void *) { return pdPASS; }
'''

CHECKS = r'''
    auto &ep = v.page_data.episodes[0];
    v.page_data.count = 1;
    ep.id = record.episode = 17;
    ep.url.reset(new char[8]);
    ep.backup_url.reset(new char[7]);
    std::strcpy(ep.url.get(), "primary");
    std::strcpy(ep.backup_url.get(), "backup");
    record.offset = 100000;
    using State = RadioPlaybackState;
    for (int i = 0; i < 3; ++i) {
        play(v);
        assert(url == "primary" && requested == 84000 && record.offset == 100000);
        save_progress(v, {State::Error, requested, 0});
        save_progress(v, {State::Stopped, 99999, 200000});
        assert(record.offset == 100000);
    }
    save_progress(v, {State::Stopped, 106000, 200000});
    assert(record.offset == 106000);
    assert(v.resume.recover(ep, {State::Error, 106000, 200000}));
    assert(url == "backup" && requested == 37000);
    save_progress(v, {State::Error, requested, 0});
    assert(record.offset == 106000);
    save_progress(v, {State::Stopped, 55000, 100000});
    assert(record.offset == (podcast::kBackupBookmark | 55000));
    const auto saved_record = record;
    auto saved_page = std::move(v.page_data);
    v = Session{};
    v.page_data = std::move(saved_page);
    record = saved_record;
    play(v);
    assert(url == "backup" && requested == 39000);
    save_progress(v, {State::Error, requested, 0});
    assert(record.offset == (podcast::kBackupBookmark | 55000));
    assert(v.resume.recover(ep, {State::Error, requested, 0}));
    assert(url == "primary" && requested == 94000);
    assert(v.resume.recover(ep, {State::Error, requested, 0}) && requested == 0);
    assert(!v.resume.recover(ep, {State::Error, requested, 0}));
    ep.backup_url.reset();
    play(v);
    assert(url == "primary" && requested == 94000);
    save_progress(v, {State::Error, 0, 0});
    assert(record.offset == (podcast::kBackupBookmark | 55000));
    ep.id = 18;
    play(v);
    assert(url == "primary" && requested == 0);
    save_progress(v, {State::Stopped, 500, 5000});
    assert(record.episode == 18 && record.offset == 500);
    play(v);
    assert(requested == 0);
    save_progress(v, {State::Error, 0, 0});
    assert(record.offset == 500);
    save_progress(v, {State::Finished, 100, 100});
    assert(record.offset == finished);
    play(v);
    assert(requested == 0);
    save_progress(v, {State::Error, 0, 0});
    assert(record.offset == finished);
    ep.id = 19;
    ep.backup_url = std::move(ep.url);
    std::strcpy(ep.backup_url.get(), "32k");
    play(v);
    assert(url == "32k" && requested == 0 && v.resume.backup);
    record.episode = 19;
    record.offset = 50000;
    play(v);
    assert(url == "32k" && requested == 34000);
    assert(v.resume.recover(ep, {State::Error, requested, 0}) && requested == 0);
    record.offset = 0;
    play(v);

    // No second encoding: a broken stream queues one async refresh of the
    // current page. A replacement may move this episode to a different row.
    v.view = View::Player;
    v.page = 1;
    v.online = true;
    const auto error = EpisodePlayback{State::Error, 24000, 50000};
    drive(v, error);
    assert(request && request->retry_episode == 19 && v.urls_refreshed);
    drive(v, error);
    assert(!finish_fetch(v));
    request->result.count = 2;
    request->result.episodes[0].id = 88;
    auto &updated = request->result.episodes[1];
    updated.id = 19;
    updated.backup_url.reset(new char[8]);
    std::strcpy(updated.backup_url.get(), "fresh");
    request->ok = request->done = true;
    assert(finish_fetch(v) && !request && v.selected == 1 && url == "fresh" && requested == 8000);
    // Even when the replacement fails, the same playback never refetches in a loop.
    drive(v, {State::Error, requested, 0});
    assert(!request && v.urls_refreshed);
    click_retry(v, {State::Error, requested, 0});
    assert(request && request->retry_episode == 19);
    // A changed page without this id, or leaving the player while the request
    // runs, must never start the song now occupying the old row.
    request->result.count = 1;
    request->result.episodes[0].id = 88;
    request->ok = request->done = true;
    url.clear();
    assert(finish_fetch(v) && url.empty() && v.page_data.episodes[v.selected].id == 19);
    click_retry(v, {State::Error, requested, 0});
    request->done = request->cancel = true;
    assert(!finish_fetch(v) && !request && url.empty());
    v.returning = true;
    drive(v, error);
    assert(!request);
    v.returning = false;
    v.urls_refreshed = true;
    network_changed(v, false);
    drive(v, error);
    assert(!request && v.urls_refreshed);
    network_changed(v, true);
    drive(v, error);
    assert(request && request->retry_episode == 19);
    request->done = request->cancel = true;
    assert(!finish_fetch(v) && !request);
    return 0;
}
'''


def function(source, signature):
    start = source.index(signature + ' {')
    return source[start:source.index('\n}', start) + 2]


def main():
    with tempfile.TemporaryDirectory(prefix='episode-bookmark-') as directory:
        temp = Path(directory)
        for app in ('podcast', 'audiobook'):
            source = (ROOT / f'main/apps/{app}/app_{app}.cc').read_text(encoding='utf-8')
            code = PRELUDE + source[source.index(f'namespace {app} {{'):source.index('Session *session;')]
            if app == 'podcast':
                code += 'void save_recent(Session &v, const Recent &recent) { v.recent = recent; }\n'
                record, finished = 'bookmark', 'podcast::kFinishedBookmark'
            else:
                code += 'void shelf_put(Session &v, const Book &book) { v.shelf.books[0] = book; }\n'
                code += function(source, 'uint32_t chapter_number(const Session &v, unsigned index)')
                record, finished = 'book', 'kFinished'
            code += function(source, 'void save_progress(Session &v, EpisodePlayback playback)')
            code += function(source, 'void play(Session &v)')
            code += 'Request *request = nullptr; void fetch_task(void *) {}\n'
            if app == 'podcast':
                fetch_decl = 'bool fetch(Session &v, unsigned page = 1, uint32_t retry_episode = 0, Landing landing = Landing::Bookmark)'
            else:
                code += function(source, 'Discovery feed_discovery(Feed feed)')
                fetch_decl = 'bool fetch(Session &v, bool chapters, unsigned page = 1, uint32_t retry_episode = 0)'
            code += function(source, fetch_decl)
            finish = source[source.index('bool finish_fetch(Session &v) {'):]
            code += finish[:finish.index('        return current;') + len('        return current;')] + '\n} return false; }\n'
            network = source[source.index('        if (v.online != online)'): ]
            code += ('void network_changed(Session &v, bool online) { [[maybe_unused]] bool dirty=false;\n' +
                     network[:network.index('\n        }') + len('\n        }')] + '\n}\n')
            recover = source[source.index('        if (idle || esp_timer_get_time() - v.save_at >= 60000000)'): ]
            code += ('void drive(Session &v, EpisodePlayback playback) { const bool idle=true; '
                     '[[maybe_unused]] bool dirty=false; const auto &episode=v.page_data.episodes[v.selected];\n')
            code += recover[:recover.index('\n        } else if (')] + '\n        }\n}\n'
            button = source[source.index('                const auto state = radio_player_episode();'):]
            code += 'void click_retry(Session &v, EpisodePlayback state) {\n'
            code += button[button.index('                if (v.started'):button.index('} else play(v);') + len('} else play(v);')] + '\n}\n'
            code += f'\n}} }}\nint main() {{ using namespace {app}; Session v{{}}; '
            code += f'auto &record = v.{record}; constexpr auto finished = {finished};\n' + CHECKS
            test_cc = temp / f'{app}.cc'
            executable = temp / app
            test_cc.write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I' + str(ROOT / 'main'),
                            str(test_cc), '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)
            print(f'{app}: bookmark retry, pause, fallback, chapter change and completion PASS')


if __name__ == '__main__':
    main()
