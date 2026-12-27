"""Run the production player loop: skips keep the saved station, brief drops back off, an ended episode stays ended."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
player = (root / 'main/apps/radio/radio_player.cc').read_text(encoding='utf-8')


def cut(first, last):
    start = player.index(first)
    return player[start:player.index(last, start) + len(last)] + '\n'


def function(signature):
    return cut(signature + ' {', '\n}\n')


# A failed directory lookup still returns the built-in stations; only a list that
# really came from the directory may be pinned in the 30-minute catalog cache.
catalog = (root / 'main/apps/radio/radio_catalog.cc').read_text(encoding='utf-8')
body = catalog[catalog.index('std::size_t discover_for_location('):catalog.index('#ifdef ESP_PLATFORM\nstruct CatalogCache')]
assert body.index('if (from_directory) *from_directory = count;') < body.index('stations[std::min(national, capacity - 1)] = kChinaVoice;')
assert body.index('if (from_directory) *from_directory = count;') < body.index('for (const auto &preset : kRadioPresets)')
entry = catalog[catalog.index('std::size_t radio_catalog_discover_location('):catalog.index('bool radio_catalog_known_place(')]
assert '&from_directory);' in entry and 'found > 0 && from_directory > 0 && !cancelled(stop)' in entry, entry
assert entry.count('s_catalog_cache.save(') == 1

fixture = r'''
#include "apps/radio/radio_player.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#define PASSPORT_TR(zh, tw) (zh)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define pdMS_TO_TICKS(ms) (ms)
struct RadioSource { struct LiveCursor {}; };
enum class StreamResult { Played, Failed, OutOfMemory, Finished, Moved };
void *s_player_stopped = nullptr;
void xSemaphoreGive(void *) {}
void vTaskSuspend(void *) {}
void clear_episode_levels() {}
int64_t now_ms = 0;
int64_t esp_timer_get_time() { return now_ms * 1000; }
std::function<void()> on_tick;                    // what the listener or the network does meanwhile
void vTaskDelay(int ms) { now_ms += ms; assert(now_ms < 3600000); if (on_tick) on_tick(); }
enum class WifiPowerSaveLevel { LOW_POWER, BALANCED, PERFORMANCE };
struct WifiManager {
    WifiPowerSaveLevel level = WifiPowerSaveLevel::BALANCED;
    int changes = 0;
    static WifiManager &GetInstance() { static WifiManager wifi; return wifi; }
    void SetPowerSaveLevel(WifiPowerSaveLevel next) { level = next; ++changes; }
};
std::string saved_name, shown_text;
int saved_index = -1;
std::size_t shown_station = 0;
RadioPlaybackState shown_state{};
void save_setting(const char *key, uint8_t value) { assert(!std::strcmp(key, "station")); saved_index = value; }
void save_station_name(const char *name) { saved_name = name; }
void radio_ui_set_station(std::size_t index, std::size_t count, RadioStation) { assert(count == 4); shown_station = index; }
void radio_ui_set_playback(RadioPlaybackState state, const char *text) { shown_state = state; shown_text = text; }
bool s_finite_stream = false;
namespace phone_relay {
    bool enabled = false, attached = false;
    bool active() { return enabled; }
    bool connected() { return attached; }
}
std::atomic<RadioPlaybackState> s_episode_state{RadioPlaybackState::Stopped};
std::atomic<uint32_t> s_episode_offset{0}, s_episode_total{0};
RadioStation radio_player_station(std::size_t index) {
    RadioStation station{};
    std::snprintf(station.name, sizeof(station.name), "station %zu", index);
    return station;
}
''' + cut('constexpr uint8_t kMaxFailedAttempts', '== 96);') \
    + cut('std::atomic<bool> s_network_connected{false};', 'std::atomic<bool> s_shutdown_requested{false};') + r'''
std::size_t radio_player_station_count() { return 4; }
''' + ''.join(function(signature) for signature in (
        'void report_playback(RadioPlaybackState state, const char *message)',
        'bool request_still_current(uint32_t generation, std::size_t station)',
        'bool radio_player_is_playing()',
        'bool radio_player_waiting_for_phone()',
        'EpisodePlayback radio_player_episode()',
        'void radio_player_set_network(bool connected)',
        'void radio_player_set_playing(bool playing)',
        'void select_station(std::size_t index, bool remember)',
        'void radio_player_set_station(std::size_t index)')) + r'''
struct Step { int seconds; StreamResult result; };
struct Attempt { int64_t gap; std::size_t station; };  // ms since the previous stream ended
std::vector<Step> script;
std::vector<Attempt> attempts;
int64_t ended = 0;
StreamResult stream_station(std::size_t station, uint32_t generation, RadioSource::LiveCursor &) {
    attempts.push_back({now_ms - ended, station});
    if (attempts.size() > script.size()) { s_shutdown_requested = true; return StreamResult::Failed; }
    const Step step = script[attempts.size() - 1];
    report_playback(RadioPlaybackState::Playing, "正在播放");
    bool current = true;
    for (int i = 0; i < step.seconds * 10 && (current = request_still_current(generation, station)); ++i) vTaskDelay(100);
    ended = now_ms;
    return current ? step.result : StreamResult::Played;
}
''' + cut('void player_task(void *) {', '    vTaskSuspend(nullptr);\n}\n') + r'''
void run(std::vector<Step> steps, std::function<void()> meanwhile = nullptr, bool finite = false) {
    script = std::move(steps);
    attempts.clear();
    now_ms = ended = 0;
    saved_index = -1;
    saved_name.clear();
    on_tick = std::move(meanwhile);
    s_finite_stream = finite;
    s_network_connected = s_wanted_playing = true;
    s_shutdown_requested = false;
    s_station_index = shown_station = 0;
    WifiManager::GetInstance() = {};
    player_task(nullptr);
}
std::vector<std::size_t> stations() {
    std::vector<std::size_t> out;
    for (const auto &attempt : attempts) out.push_back(attempt.station);
    return out;
}

int main() {
    using State = RadioPlaybackState;
    // The radio's speaker shortcut is available only while the silent
    // phone route is waiting. Neither a pause nor a Wi-Fi outage opts in.
    s_network_connected = s_wanted_playing = true;
    assert(!radio_player_waiting_for_phone());
    phone_relay::enabled = true;
    assert(radio_player_waiting_for_phone());
    radio_player_set_station(1);
    assert(radio_player_waiting_for_phone());
    radio_player_set_playing(false);
    assert(!radio_player_waiting_for_phone());
    radio_player_set_playing(true);
    radio_player_set_network(false);
    assert(!radio_player_waiting_for_phone());
    radio_player_set_network(true);
    phone_relay::attached = true;
    assert(!radio_player_waiting_for_phone());
    phone_relay::attached = false;
    assert(radio_player_waiting_for_phone() && phone_relay::active());
    s_finite_stream = true;
    assert(!radio_player_waiting_for_phone());
    s_finite_stream = phone_relay::enabled = false;
    assert(!radio_player_waiting_for_phone());
    puts("Radio phone wait: station change, pause, network, attach, detach, speaker and episode PASS");

    const Step fail{1, StreamResult::Failed}, brief{5, StreamResult::Played}, longer{30, StreamResult::Played};

    // Brief drops back off up to 9.6 s; a longer run starts over at 0.6 s.
    run({brief, brief, brief, brief, brief, brief, brief, longer, brief});
    const int64_t gaps[] = {600, 1200, 2400, 4800, 9600, 9600, 9600, 600, 600};
    for (std::size_t i = 0; i < std::size(gaps); ++i) assert(attempts[i + 1].gap == gaps[i] && !attempts[i + 1].station);
    // So does another station.
    bool picked = false;
    run({brief, brief, brief, brief, brief}, [&] {
        if (attempts.size() == 3 && !picked) { picked = true; radio_player_set_station(3); }
    });
    assert((stations() == std::vector<std::size_t>{0, 0, 0, 3, 3, 3}));
    assert(attempts[2].gap == 1200 && attempts[4].gap == 600 && attempts[5].gap == 1200);

    // Three silent failures move on, twice at most, and never replace the saved station.
    run(std::vector<Step>(9, fail));
    assert((stations() == std::vector<std::size_t>{0, 0, 0, 1, 1, 1, 2, 2, 2, 2}));
    assert(saved_index == -1 && saved_name.empty() && shown_station == 2 && shown_text == "网络无法访问电台，重试中");
    // A station picked while the skip notice shows is honoured, and remembered.
    picked = false;
    run({fail, fail, fail, longer}, [&] {
        if (shown_state == State::Error && !picked) { picked = true; radio_player_set_station(3); }
    });
    assert((stations() == std::vector<std::size_t>{0, 0, 0, 3, 3}) && saved_index == 3 && saved_name == "station 3");
    // Pausing during the notice does not skip either.
    int64_t paused = 0;
    run({fail, fail, fail, longer}, [&] {
        if (shown_state == State::Error && !paused) { paused = now_ms; radio_player_set_playing(false); }
        else if (paused && !radio_player_is_playing() && now_ms - paused >= 5000) radio_player_set_playing(true);
    });
    assert((stations() == std::vector<std::size_t>{0, 0, 0, 0, 0}) && attempts[3].gap >= 5000);
    // The modem stays awake for playback only, not through a pause.
    WifiPowerSaveLevel while_playing{}, while_paused{};
    run({longer, longer}, [&] {
        auto &wifi = WifiManager::GetInstance();
        if (now_ms == 5000) { while_playing = wifi.level; radio_player_set_playing(false); }
        if (now_ms == 9000) { while_paused = wifi.level; radio_player_set_playing(true); }
    });
    assert(while_playing == WifiPowerSaveLevel::PERFORMANCE && while_paused == WifiPowerSaveLevel::BALANCED);
    assert(WifiManager::GetInstance().level == WifiPowerSaveLevel::PERFORMANCE && WifiManager::GetInstance().changes == 3);
    // Losing the network says so and plays on once it is back.
    std::string offline_text;
    run({longer, longer}, [&] {
        if (now_ms == 10000) radio_player_set_network(false);
        if (now_ms == 12000) { offline_text = shown_text; assert(shown_state == State::Stopped); radio_player_set_network(true); }
    });
    assert(offline_text == "等待网络" && attempts[1].gap >= 2000 && !attempts[1].station);

    // An episode that ended stays finished without network: the app saves its last
    // byte as a place to resume from otherwise.
    std::vector<State> seen;
    const auto offline = [&](bool wanted) {
        return [&seen, wanted] {
            if (now_ms == 9000 && !wanted) radio_player_set_playing(false);
            if (now_ms == 15000) radio_player_set_network(false);
            if (now_ms == 16000) seen.push_back(radio_player_episode().state);
            if (now_ms == 17000) radio_player_set_network(true);
            if (now_ms == 18000) seen.push_back(radio_player_episode().state);
            if (now_ms >= 20000 && !radio_player_is_playing()) s_shutdown_requested = true;
        };
    };
    run({{8, StreamResult::Finished}}, offline(true), true);
    assert((seen == std::vector<State>{State::Finished, State::Finished}) && attempts.size() == 1);
    seen.clear();
    run({{60, StreamResult::Finished}}, offline(false), true);   // paused by the listener
    assert((seen == std::vector<State>{State::Stopped, State::Stopped}) && attempts.size() == 1);
    seen.clear();
    run({{60, StreamResult::Finished}, {60, StreamResult::Finished}}, offline(true), true);  // still wanted: resumes by itself
    assert((seen == std::vector<State>{State::Reconnecting, State::Playing}) && attempts.size() == 2);
    assert(radio_player_episode().state == State::Finished);
    assert(!WifiManager::GetInstance().changes);  // the podcast app keeps its own level
    static_assert(kBriefPlayUs == 20000000);
    puts("Radio recovery: 0.6-9.6 s backoff, skips without saving, picks and pauses during a skip, network loss, ended episode PASS");
}
'''

with tempfile.TemporaryDirectory(prefix='radio-recovery-') as tmp:
    src = Path(tmp) / 'probe.cc'
    exe = Path(tmp) / 'probe'
    src.write_text(fixture, encoding='utf-8')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(root / 'main'), str(src), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
