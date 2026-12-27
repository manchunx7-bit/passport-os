#include "radio_presets.h"
#include "radio_national.h"
#include "radio_recent.h"
#include "radio_player.h"
#include "launcher/app_registry.h"
#include "radio_stream_buffer.h"
#include "radio_source.h"
#include "mp3_trailer.h"
#include "radio_hls.h"
#include "phone_relay/phone_relay.h"

#include "bsp_audio.h"
#include "audio_workspace.h"
#include "speaker_dsp.h"
#include "launcher/settings.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "radio_ui.h"
#include "wifi_manager.h"

#include "decoder/esp_audio_dec_default.h"
#include "simple_dec/esp_audio_simple_dec.h"
#include "simple_dec/esp_audio_simple_dec_default.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <strings.h>
#include "app_locale.h"

namespace {

constexpr char kTag[] = "radio_player";
constexpr std::size_t kStreamStackBytes = 6144;
constexpr std::size_t kInputSize = 4096;
constexpr std::size_t kReaderReadSize = 1024;
constexpr std::size_t kOutputSize = 8192;
constexpr std::size_t kReaderStackBytes = 4096;
static_assert(kStreamStackBytes + kOutputSize + kReaderStackBytes + kInputSize <= audio_workspace::kRealtimeBytes);
// The simple decoder can return without consuming or producing while its
// parser advances internal state; the vendor sample simply calls it again.
constexpr unsigned kMaxIdleDecodeCalls = 8;
// Optional extension appended to the reserved 16 KiB compressed FIFO. A
// 230 kbps HLS stream drains 16 KiB in about half a second, shorter than a
// typical segment switch. Kept at 8 KiB: once the FIFO is full the TCP window
// and Wi-Fi RX buffers also fill, and 16 KiB left only ~9 KiB of heap.
constexpr std::size_t kFifoExtensionBytes = 8 * 1024;
// Free heap required before taking the extension; TS defers ~45 KiB inner-AAC
// allocation until the first packet, whereas AAC/MP3 already claimed it in
// open_decoder().
constexpr std::size_t kFifoExtensionMinFreeTs = 64 * 1024;
constexpr std::size_t kFifoExtensionMinFreeReady = 32 * 1024;
StaticTask_t s_stream_tcb;
StaticTask_t s_reader_tcb;
constexpr std::size_t kLevelCount = 18;
static_assert(kLevelCount == kEpisodeMeterBars);
constexpr std::size_t kMaxStations = 10;
// Consecutive silent failures tolerated before moving to the next station.
constexpr uint8_t kMaxFailedAttempts = 3;
// Two dead stations in a row is a network problem (hotspot without data,
// captive portal), not bad stations: stop walking the list and keep retrying.
constexpr uint8_t kMaxAutoSkips = 2;
// A stream that keeps dropping within this long of connecting backs off its
// reconnects (0.6 s first, then 1.2 / 2.4 / 4.8 / 9.6 s) instead of looping
// TLS handshakes every 0.6 s; a stream that ran longer reconnects at once.
constexpr int64_t kBriefPlayUs = 20 * 1000 * 1000;
constexpr uint8_t kMaxQuickDrops = 5;
constexpr unsigned played_reconnect_waits(uint8_t quick_drops) {
    return 6u << (quick_drops > 1 ? quick_drops - 1 : 0);  // x 100 ms
}
static_assert(played_reconnect_waits(0) == 6 && played_reconnect_waits(1) == 6 &&
              played_reconnect_waits(kMaxQuickDrops) == 96);

std::atomic<bool> s_network_connected{false};
std::atomic<bool> s_wanted_playing{true};
std::atomic<std::size_t> s_station_index{0};
std::atomic<std::size_t> s_station_count{0};
std::atomic<uint32_t> s_generation{1};
// The playback (its generation) that has been heard long enough to be recent.
std::atomic<uint32_t> s_heard_generation{0};
constexpr int64_t kHeardUs = 5 * 1000 * 1000;
std::atomic<bool> s_stream_active{false};
std::atomic<bool> s_shutdown_requested{false};
std::atomic<TaskHandle_t> s_player_task{nullptr};
SemaphoreHandle_t s_player_stopped;
SemaphoreHandle_t s_station_mutex;
bool s_decoders_registered;
RadioStation *s_stations;
radio_national::Lineup s_lineup{};
bool s_finite_stream;
// Finite playback has one track. Keep its signed URL in the remaining
// station slots, separate from both the station snapshot and HLS scratch.
char *episode_url() {
    static_assert(kEpisodeUrlBytes <= (kMaxStations - 1) * sizeof(RadioStation));
    return reinterpret_cast<char *>(audio_workspace::radio::stations() + sizeof(RadioStation));
}
std::atomic<RadioPlaybackState> s_episode_state{RadioPlaybackState::Stopped};
std::atomic<uint32_t> s_episode_offset{0};
std::atomic<uint32_t> s_episode_total{0};
std::atomic<uint8_t> s_episode_levels[kLevelCount]{};

void clear_episode_levels() {
    for (auto &level : s_episode_levels) level.store(0, std::memory_order_relaxed);
}

void report_playback(RadioPlaybackState state, const char *message) {
    if (s_finite_stream) s_episode_state.store(state);
    else radio_ui_set_playback(state, message);
}

RadioStation station_snapshot(std::size_t index) {
    RadioStation station = {};
    if (!s_stations || !s_station_mutex ||
        xSemaphoreTake(s_station_mutex, pdMS_TO_TICKS(250)) != pdTRUE) {
        return station;
    }
    const std::size_t count = std::max<std::size_t>(s_station_count.load(), 1);
    if (s_finite_stream) station = s_stations[0];
    else s_lineup.read(s_stations, index % count, station);
    xSemaphoreGive(s_station_mutex);
    return station;
}

// Copies the station name the listener last chose. Returns false when no
// station has been remembered yet.
bool load_station_name(char *name, std::size_t capacity) {
    if (!name || capacity == 0) return false;
    name[0] = '\0';
    nvs_handle_t handle;
    if (nvs_open("radio", NVS_READONLY, &handle) != ESP_OK) return false;
    std::size_t length = capacity;
    const esp_err_t error = nvs_get_str(handle, "station_name", name, &length);
    nvs_close(handle);
    if (error != ESP_OK) {
        name[0] = '\0';
        return false;
    }
    return name[0] != '\0';
}

// The chosen station with its address, so one found online also resumes.
void save_station(const RadioStation &station) {
    uint8_t data[radio_recent::kOneBytes];
    data[0] = radio_recent::kVersion;
    const std::size_t size = radio_recent::pack(station, data + 1, sizeof(data) - 1);
    nvs_handle_t handle;
    if (!size || nvs_open("radio", NVS_READWRITE, &handle) != ESP_OK) return;
    nvs_set_blob(handle, "last", data, size + 1);
    nvs_commit(handle);
    nvs_close(handle);
}

bool load_station(RadioStation &station) {
    station = {};
    uint8_t data[radio_recent::kOneBytes];
    std::size_t size = sizeof(data);
    nvs_handle_t handle;
    if (nvs_open("radio", NVS_READONLY, &handle) == ESP_OK) {
        const esp_err_t error = nvs_get_blob(handle, "last", data, &size);
        nvs_close(handle);
        if (error == ESP_OK && radio_recent::unpack(data, size, &station, 1)) return true;
    }
    // Firmware before the recent list stored only the name.
    return load_station_name(station.name, sizeof(station.name));
}

// Installs a catalog under the station mutex and reports the index that should
// stay selected. `preferred` keeps the previous station: from the fresh catalog
// or the built-in channels, else at the head of the recent list.
bool install_stations(const RadioStation *stations, std::size_t count,
                      const RadioStation *preferred, std::size_t *selected) {
    if (!stations || count == 0 || !s_stations || !s_station_mutex) return false;
    count = std::min(count, kMaxStations);

    // Stop the current request before replacing its backing catalog. The
    // streaming task uses a value snapshot, so the swap is atomic to users.
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    if (xSemaphoreTake(s_station_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
    std::memcpy(s_stations, stations, count * sizeof(RadioStation));
    if (count < kMaxStations) {
        std::memset(s_stations + count, 0,
                    (kMaxStations - count) * sizeof(RadioStation));
    }
    std::size_t index = 0;
    count = s_lineup.build(s_stations, count, preferred, index);
    if (index == count) {
        index = 0;
        if (preferred && preferred->url[0]) {
            auto page = radio_player_recent();
            if (!page) page.reset(new (std::nothrow) RadioDirectoryPage{});
            if (page) {
                radio_recent::insert_first(*page, *preferred);
                // Local stations fill the rest, so up and down always lead somewhere.
                for (std::size_t i = 0; i < s_lineup.local_count && page->count < RadioDirectoryPage::kSize; ++i) {
                    std::size_t seen = 0;
                    while (seen < page->count && !radio_recent::same(page->rows[seen], s_stations[i])) ++seen;
                    if (seen == page->count) page->rows[page->count++] = s_stations[i];
                }
                count = page->count;
                s_lineup.online = std::move(page);
            }
        }
    }
    s_station_count.store(count, std::memory_order_release);
    s_station_index.store(index, std::memory_order_release);
    xSemaphoreGive(s_station_mutex);
    if (selected) *selected = index;
    return true;
}

bool request_still_current(uint32_t generation, std::size_t station) {
    return !s_shutdown_requested.load(std::memory_order_acquire) &&
           s_network_connected.load(std::memory_order_acquire) &&
           s_wanted_playing.load(std::memory_order_acquire) &&
           s_generation.load(std::memory_order_acquire) == generation &&
           s_station_index.load(std::memory_order_acquire) == station;
}

void calculate_levels(const uint8_t *pcm, std::size_t bytes, uint8_t channels) {
    if (!pcm || bytes < 64) return;
    const auto *samples = reinterpret_cast<const int16_t *>(pcm);
    const std::size_t sample_count = bytes / sizeof(int16_t);
    if (sample_count < kLevelCount) return;
    const std::size_t frames = sample_count / std::max<uint8_t>(channels, 1);
    if (frames < kLevelCount) return;

    uint8_t levels[kLevelCount] = {};
    for (std::size_t band = 0; band < kLevelCount; ++band) {
        const std::size_t begin = band * frames / kLevelCount;
        const std::size_t end = (band + 1) * frames / kLevelCount;
        int64_t energy = 0;
        std::size_t count = 0;
        for (std::size_t frame = begin; frame < end; ++frame) {
            int32_t mixed = 0;
            for (uint8_t channel = 0; channel < channels; ++channel) {
                mixed += samples[frame * channels + channel];
            }
            mixed /= std::max<uint8_t>(channels, 1);
            energy += static_cast<int64_t>(mixed) * mixed;
            ++count;
        }
        const float rms = count ? std::sqrt(static_cast<float>(energy) / count) : 0.0f;
        float db = rms > 1.0f ? 20.0f * std::log10(rms / 32768.0f) : -80.0f;
        int value = static_cast<int>((db + 58.0f) * 2.25f);
        if (s_finite_stream) {
            s_episode_levels[band].store(
                static_cast<uint8_t>(std::clamp(value, 0, 100)),
                std::memory_order_relaxed);
            continue;
        }
        value += static_cast<int>((band * 13 + s_generation.load()) % 9) - 4;
        levels[band] = static_cast<uint8_t>(std::clamp(value, 2, 100));
    }
    if (!s_finite_stream) radio_ui_set_audio_levels(levels, kLevelCount);
}

std::size_t downmix_to_mono(uint8_t *pcm, std::size_t bytes, uint8_t channels) {
    if (!pcm || channels == 0) return 0;
    if (channels == 1) return bytes & ~static_cast<std::size_t>(1);

    auto *samples = reinterpret_cast<int16_t *>(pcm);
    const std::size_t frames = bytes / (sizeof(int16_t) * channels);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        int32_t mixed = 0;
        for (uint8_t channel = 0; channel < channels; ++channel) {
            mixed += samples[frame * channels + channel];
        }
        samples[frame] = static_cast<int16_t>(mixed / channels);
    }
    return frames * sizeof(int16_t);
}

// Out of memory is not the station's fault: it must not count toward skipping
// a healthy station, and retrying at the station back-off rate fragments the heap.
// Moved: sound changes between phone and speaker, or the phone left; go on at once.
enum class StreamResult { Played, Failed, OutOfMemory, Finished, Moved };

esp_audio_simple_dec_handle_t open_decoder(esp_audio_simple_dec_type_t type, bool *out_of_memory) {
    esp_audio_simple_dec_cfg_t config = {
        .dec_type = type,
        .dec_cfg = nullptr,
        .cfg_size = 0,
        .use_frame_dec = false,
    };
    esp_audio_simple_dec_handle_t decoder = nullptr;
    const esp_audio_err_t error = esp_audio_simple_dec_open(&config, &decoder);
    if (error != ESP_AUDIO_ERR_OK) {
        ESP_LOGE(kTag, "Audio decoder open failed: %d", error);
        *out_of_memory = error == ESP_AUDIO_ERR_MEM_LACK;
        return nullptr;
    }
    return decoder;
}

struct StreamReader {
    radio_stream::Buffer buffer;
    radio_stream::IcyFilter icy;
    RadioSource &source;
    std::size_t station;
    uint32_t generation;
    std::atomic<bool> stop{false}, finished{false};
    std::atomic<uint32_t> max_read_ms{0}, network_bytes{0};
    StreamReader(uint8_t *storage, std::size_t bytes, uint8_t *extension, std::size_t extension_bytes,
                 uint32_t interval, RadioSource &http, std::size_t index, uint32_t version)
        : buffer(storage, bytes, extension, extension_bytes), icy(interval), source(http), station(index), generation(version) {}
};

void stream_reader_task(void *arg) {
    auto &reader = *static_cast<StreamReader *>(arg);
    unsigned empty_reads = 0;
    while (!reader.stop.load(std::memory_order_acquire) &&
           request_still_current(reader.generation, reader.station)) {
        std::size_t room = 0;
        uint8_t *target = reader.buffer.write_data(room);
        if (!room) {
            // A notification is retained if the decoder frees room just before this wait.
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const std::size_t queued_before = reader.buffer.available();
        const int64_t begin = esp_timer_get_time();
        const int received = reader.source.read(target, std::min<std::size_t>(room, kReaderReadSize));
        const auto elapsed = static_cast<uint32_t>((esp_timer_get_time() - begin) / 1000);
        reader.max_read_ms.store(std::max(reader.max_read_ms.load(), elapsed));
        if (elapsed >= 1500) {
            ESP_LOGW(kTag, "Read stalled %u ms (queued before=%u now=%u)", (unsigned)elapsed,
                     (unsigned)queued_before, (unsigned)reader.buffer.available());
        }
        if (received < 0) {
            ESP_LOGW(kTag, "Stream read error: %d", received);
            break;
        }
        if (!received) {
            if (reader.source.complete() || ++empty_reads > 3) break;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        empty_reads = 0;
        reader.network_bytes.fetch_add(received, std::memory_order_relaxed);
        reader.buffer.commit(reader.icy.filter(target, received));
    }
    ESP_LOGI(kTag, "HTTP reader stopped. stack_free=%u", (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    reader.finished.store(true, std::memory_order_release);
    vTaskSuspend(nullptr);
}

// Hands an opened source to the phone undecoded; the decoder, FIFO and codec stay unused.
StreamResult stream_to_phone(RadioSource &source, std::size_t station, uint32_t generation,
                             uint32_t offset, uint8_t *scratch) {
    struct Feed {
        RadioSource &source;
        radio_stream::IcyFilter icy;
        std::size_t station;
        uint32_t generation, offset;
        RadioPlaybackState shown;
        void show(RadioPlaybackState state, const char *text) {
            if (state == shown) return;
            shown = state;
            report_playback(state, text);
        }
    } feed{source, radio_stream::IcyFilter(source.icy_interval()), station, generation, offset, RadioPlaybackState::Connecting};
    feed.show(RadioPlaybackState::Buffering, PASSPORT_TR("正在缓冲", "正在緩衝"));
    static constexpr uint8_t kSilent[kLevelCount] = {};
    if (!s_finite_stream) radio_ui_set_audio_levels(kSilent, kLevelCount);
    const auto played = phone_relay::play({
        [](void *context, uint8_t *data, std::size_t bytes) {
            auto &feed = *static_cast<Feed *>(context);
            for (;;) {
                const int n = feed.source.read(data, bytes);
                const auto kept = n > 0 ? feed.icy.filter(data, n) : 0;
                if (n <= 0 || kept) return n > 0 ? static_cast<int>(kept) : n;
            }
        },
        [](void *context) { return static_cast<Feed *>(context)->source.complete(); },
        [](void *context) {
            const auto &feed = *static_cast<Feed *>(context);
            return !request_still_current(feed.generation, feed.station);
        },
        [](void *context, uint32_t ms, uint32_t bytes, bool playing) {
            auto &feed = *static_cast<Feed *>(context);
            if (ms >= kHeardUs / 1000) s_heard_generation.store(feed.generation);
            if (s_finite_stream) s_episode_offset.store(feed.offset + bytes);
            if (playing) feed.show(RadioPlaybackState::Playing, "正在播放");
            else feed.show(RadioPlaybackState::Buffering, PASSPORT_TR("正在缓冲", "正在緩衝"));
        },
        &feed, s_finite_stream}, scratch);
    ESP_LOGI(kTag, "Phone session: end=%d ms=%u bytes=%u heard=%d free=%u", int(played.end), unsigned(played.ms),
             unsigned(played.bytes), played.heard, unsigned(esp_get_free_heap_size()));
    if (played.end == phone_relay::End::Left) return StreamResult::Moved;
    if (played.end == phone_relay::End::Finished && s_finite_stream) {
        s_episode_offset.store(offset + played.bytes);
        return StreamResult::Finished;
    }
    if (source.oom()) return StreamResult::OutOfMemory;
    return played.heard ? StreamResult::Played : StreamResult::Failed;
}

StreamResult stream_station(std::size_t station, uint32_t generation, RadioSource::LiveCursor &live_cursor) {
    if (!request_still_current(generation, station)) return StreamResult::Failed;
    if (phone_relay::active() && !phone_relay::connected()) {
        ESP_LOGI(kTag, "Waiting for phone audio; speaker muted");
        report_playback(RadioPlaybackState::Connecting, PASSPORT_TR("等待手机连接", "等待手機連線"));
        struct Wait { uint32_t generation; std::size_t station; } wait{generation, station};
        if (!phone_relay::wait_phone([](void *context) {
                const auto &w = *static_cast<Wait *>(context);
                return !request_still_current(w.generation, w.station);
            }, &wait)) return StreamResult::Moved;
    }
    const RadioStation preset = s_finite_stream ? RadioStation{} : station_snapshot(station);
    const char *url = s_finite_stream ? episode_url() : preset.url;
    if (!url[0]) {
        ESP_LOGE(kTag, "Station %u has no stream URL", static_cast<unsigned>(station));
        return StreamResult::Failed;
    }
    report_playback(RadioPlaybackState::Connecting, PASSPORT_TR("正在连接电台", "正在連線電台"));

    struct Request { uint32_t generation; std::size_t station; std::atomic<bool> stop{false}; } request{generation, station};
    // Use the unused auxiliary tail rather than fragment AAC's large heap block.
    constexpr size_t scratch_offset = (sizeof(RadioStation) * kMaxStations + 15) & ~size_t(15);
    constexpr size_t scratch_bytes = audio_workspace::radio::kStationBytes - scratch_offset;
    static_assert(scratch_bytes >= RadioSource::kHlsWorkspaceBytes);
    RadioSource source([](void *context) {
        const auto &r = *static_cast<Request *>(context);
        return r.stop.load(std::memory_order_acquire) || !request_still_current(r.generation, r.station);
    }, &request, audio_workspace::radio::stations() + scratch_offset, scratch_bytes);
    if (!s_finite_stream) source.set_live_cursor(&live_cursor);

    bool played_audio = false;
    bool reached_end = false;
    bool moved = false;
    StreamResult phone_result = StreamResult::Moved;
    uint32_t stream_offset = s_finite_stream ? s_episode_offset.load() : 0;
    bool out_of_memory = false;
    esp_audio_simple_dec_handle_t decoder = nullptr;
    uint8_t *output = audio_workspace::storage + kStreamStackBytes;
    uint8_t *input = output + kOutputSize + kReaderStackBytes;
    uint8_t *compressed = nullptr;
    uint8_t *extension = nullptr;
    if (s_finite_stream) clear_episode_levels();

    static radio_hls::QingtingRoute s_route;
    do {
        const auto gone = [&] {
            const int status = source.status();
            if (source.oom() || !request_still_current(generation, station) ||
                (status != 404 && status != 403 && status != 410)) return false;
            ESP_LOGW(kTag, "QingTing address unavailable (HTTP %d), trying the next one", status);
            return true;
        };
        const bool opened = request_still_current(generation, station) &&
                            (s_finite_stream ? source.open_episode(url, stream_offset)
                                             : radio_hls::open_station(preset.url, s_route,
                                                   [&](const char *address) { return source.open(address); }, gone));
        if (!opened) {
            out_of_memory = source.oom();
            break;
        }
        if (s_finite_stream) {
            s_episode_total.store(source.episode_total());
            if (!source.resume_episode(stream_offset, input, kInputSize)) break;
        }
        if (phone_relay::active()) {
            bsp_audio_deinit();  // its DMA buffers are better spent on the network
            if (!s_finite_stream) phone_relay::set_title(preset.name);
            phone_result = stream_to_phone(source, station, generation, stream_offset, output);
            moved = true;
            break;
        }
        if (bsp_audio_init_playback() != ESP_OK) break;
        const esp_audio_simple_dec_type_t dec_type = s_finite_stream ? ESP_AUDIO_SIMPLE_DEC_TYPE_MP3 : source.type();
        decoder = open_decoder(dec_type, &out_of_memory);
        if (!decoder) break;

        // The foreground owner already reserved this contiguous FIFO. Do not
        // allocate a 16 KiB heap block after HTTP/MP3 have fragmented the heap.
        constexpr std::size_t reserved = audio_workspace::radio::kCompressedBytes;
        static_assert(reserved <= audio_workspace::kAuxBytes);
        compressed = audio_workspace::aux();
        // Taken after the decoder so its large init block comes first; falls
        // back to the reserved 16 KiB alone when the heap is tight.
        const std::size_t min_free = dec_type == ESP_AUDIO_SIMPLE_DEC_TYPE_TS
                                         ? kFifoExtensionMinFreeTs
                                         : kFifoExtensionMinFreeReady;
        namespace netbuf = audio_workspace::network_buffer;
        static_assert(kFifoExtensionBytes <= sizeof(netbuf::storage));
        if (netbuf::acquire(netbuf::Use::RadioFifo)) {
            extension = netbuf::storage;
        } else if (esp_get_free_heap_size() >= min_free &&
            heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) >= kFifoExtensionBytes + 4096) {
            extension = static_cast<uint8_t *>(
                heap_caps_malloc(kFifoExtensionBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        }
        const auto icy_interval = source.icy_interval();
        const int64_t buffer_wait_us = source.buffer_wait_us();
        StreamReader reader(compressed, reserved, extension, extension ? kFifoExtensionBytes : 0,
                            icy_interval, source, station, generation);
        const std::size_t capacity = reader.buffer.capacity();
        // Priority 7, above the decoder (6): the reader only copies bytes, and draining
        // the socket promptly keeps lwIP from dropping a live stream's small segments.
        TaskHandle_t reader_task = xTaskCreateStatic(stream_reader_task, "radio_http", kReaderStackBytes,
            &reader, 7, reinterpret_cast<StackType_t *>(output + kOutputSize), &s_reader_tcb);
        if (!reader_task) break;
        ESP_LOGI(kTag, "Radio buffer: %u bytes, prefill=%u, icy=%u, free=%u",
            (unsigned)capacity, (unsigned)radio_stream::resume_bytes(capacity, !s_finite_stream && source.hls()),
            (unsigned)icy_interval,
            (unsigned)esp_get_free_heap_size());

        report_playback(RadioPlaybackState::Buffering, PASSPORT_TR("正在缓冲", "正在緩衝"));
        bool decode_failed = false;
        bool format_ready = false;
        bool showing_playing = false;
        std::size_t pending_input = 0;
        uint8_t source_channels = 1;
        uint32_t sample_rate = 0;
        // High-pass + limiter: at 100% the codec curve adds +6 dB, so loud
        // stations would otherwise clip hard inside the DAC.
        SpeakerDsp dsp;
        bool buffering = true;
        uint32_t refills = 0;
        int64_t stats_at = esp_timer_get_time();
        int64_t last_meter_us = 0;
        int64_t playing_since = 0;
        int64_t buffer_started = stats_at;
        int64_t decoding_since = 0;
        while (request_still_current(generation, station)) {
            if (phone_relay::active()) { moved = true; break; }
            const bool finished = reader.finished.load(std::memory_order_acquire);
            const auto available = reader.buffer.available();
            if (finished && !available && !pending_input) {
                // MP3 trailers can consume a few bytes without another PCM
                // frame. A whole unrendered input block is a playback loss.
                const bool unplayed_tail = s_finite_stream && decoding_since &&
                    stream_offset - s_episode_offset.load() >= kInputSize;
                reached_end = reader.source.complete() && !unplayed_tail;
                break;
            }
            // Live HLS can spend several hundred milliseconds opening the next
            // segment. Keep the larger reserve for first tune-in and every
            // recovery so playback does not resume into the same short gap.
            const auto resume_at = radio_stream::resume_bytes(capacity, !s_finite_stream && reader.source.hls());
            if (buffering && available < resume_at && !finished) {
                if (esp_timer_get_time() - buffer_started >= buffer_wait_us) {
                    ESP_LOGW(kTag, "Audio prefill timed out at %u/%u bytes", unsigned(available), unsigned(resume_at));
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            buffering = false;
            const std::size_t input_room = kInputSize - pending_input;
            if (!input_room && !(finished && !available)) {
                ESP_LOGE(kTag, "Decoder input carry is full: pending=%u", (unsigned)pending_input);
                decode_failed = true;
                break;
            }
            const auto received = reader.buffer.read(input + pending_input, input_room);
            if (received) xTaskNotifyGive(reader_task);
            if (!received && !(finished && pending_input)) {
                buffering = true;
                buffer_started = esp_timer_get_time();
                // The 12 s no-PCM watchdog measures decoding, not waiting for data.
                decoding_since = 0;
                if (s_finite_stream) clear_episode_levels();
                ++refills;
                showing_playing = false;
                report_playback(RadioPlaybackState::Buffering, PASSPORT_TR("正在缓冲", "正在緩衝"));
                continue;
            }

            if (s_finite_stream) stream_offset += received;
            const bool end_of_input = reader.finished.load(std::memory_order_acquire) && !reader.buffer.available();
            esp_audio_simple_dec_raw_t raw = {
                .buffer = input,
                .len = static_cast<uint32_t>(pending_input + received),
                .eos = s_finite_stream && end_of_input && reader.source.complete(),
                .consumed = 0,
                .frame_recover = ESP_AUDIO_SIMPLE_DEC_RECOVERY_NONE,
            };
            pending_input = 0;
            unsigned idle_calls = 0;
            while (raw.len > 0 && request_still_current(generation, station)) {
                if (!decoding_since) decoding_since = esp_timer_get_time();
                esp_audio_simple_dec_out_t frame = {
                    .buffer = output,
                    .len = kOutputSize,
                    .needed_size = 0,
                    .decoded_size = 0,
                };
                raw.consumed = 0;
                const esp_audio_err_t result =
                    esp_audio_simple_dec_process(decoder, &raw, &frame);
                if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    ESP_LOGE(kTag, "Decoder needs %u bytes, buffer has %u",
                             static_cast<unsigned>(frame.needed_size),
                             static_cast<unsigned>(kOutputSize));
                    decode_failed = true;
                    raw.len = 0;
                    break;
                }
                if (result == ESP_AUDIO_ERR_MEM_LACK) {
                    // The decoder retries its ~23 KiB init on every block; doing
                    // that per network read shreds the heap. End the session and
                    // let the player's back-off decide when to try again.
                    ESP_LOGW(kTag, "Audio decoder lacks memory; ending session");
                    out_of_memory = true;
                    decode_failed = true;
                    raw.len = 0;
                    break;
                }
                if (result != ESP_AUDIO_ERR_OK) {
                    ESP_LOGW(kTag, "Audio decode failed: %d", result);
                    decode_failed = true;
                    raw.len = 0;
                    break;
                }
                if (raw.consumed > raw.len) raw.consumed = raw.len;
                raw.buffer += raw.consumed;
                raw.len -= raw.consumed;

                if (frame.decoded_size > 0) {
                    esp_audio_simple_dec_info_t info = {};
                    if (!format_ready &&
                        esp_audio_simple_dec_get_info(decoder, &info) == ESP_AUDIO_ERR_OK) {
                        source_channels = std::clamp<uint8_t>(info.channel, 1, 2);
                        if (info.bits_per_sample != 16 || info.sample_rate < 8000 ||
                            info.sample_rate > 48000 ||
                            bsp_audio_set_format(info.sample_rate, 16, 1) != ESP_OK) {
                            ESP_LOGE(kTag, "Unsupported stream format: %luHz/%ubit/%uch",
                                     static_cast<unsigned long>(info.sample_rate),
                                     info.bits_per_sample, source_channels);
                            decode_failed = true;
                            raw.len = 0;
                            break;
                        }
                        // Radio and Xiaozhi share one user-visible master volume.
                        // Do not multiply it by the legacy radio NVS volume again.
                        bsp_audio_set_volume(100);
                        sample_rate = info.sample_rate;
                        ESP_LOGI(kTag, "Radio output: system=%u%%, app=100%%",
                                 static_cast<unsigned>(bsp_audio_get_master_volume()));
                        format_ready = true;
                        ESP_LOGI(kTag, "Playing %s at %luHz/%uch -> mono", preset.name,
                                 static_cast<unsigned long>(info.sample_rate), source_channels);
                    }
                    if (format_ready) {
                        const std::size_t mono_bytes =
                            downmix_to_mono(frame.buffer, frame.decoded_size, source_channels);
                        dsp.configure(sample_rate, bsp_audio_get_master_volume());
                        dsp.process(reinterpret_cast<int16_t *>(frame.buffer), mono_bytes / sizeof(int16_t));
                        esp_err_t written = bsp_audio_write(frame.buffer, mono_bytes);
                        for (unsigned retry = 0; written != ESP_OK && retry < 2 &&
                             request_still_current(generation, station); ++retry) {
                            vTaskDelay(pdMS_TO_TICKS(20));
                            written = bsp_audio_write(frame.buffer, mono_bytes);
                        }
                        if (written != ESP_OK) {
                            ESP_LOGW(kTag, "Speaker write failed; ending session");
                            decode_failed = true;
                            break;
                        }
                        decoding_since = 0;
                        // Meter updates are visual, not part of every MP3 frame's deadline.
                        const int64_t now = esp_timer_get_time();
                        if (s_finite_stream) s_episode_offset.store(stream_offset - raw.len);
                        if (app_registry_screen_is_on() && now - last_meter_us >= 50000) {
                            calculate_levels(frame.buffer, mono_bytes, 1);
                            last_meter_us = now;
                        }
                        if (showing_playing && now - playing_since >= kHeardUs)
                            s_heard_generation.store(generation, std::memory_order_relaxed);
                        if (!showing_playing) {
                            played_audio = true;
                            showing_playing = true;
                            playing_since = now;
                            report_playback(RadioPlaybackState::Playing, "正在播放");
                        }
                    }
                }

                // Always give newly refilled data a chance to produce a frame
                // before timing out a decoder that keeps consuming input.
                if (decoding_since && esp_timer_get_time() - decoding_since >= INT64_C(12000000)) {
                    ESP_LOGW(kTag, "Audio decoder produced no playable PCM for 12 s");
                    decode_failed = true;
                    break;
                }
                if (raw.consumed == 0 && frame.decoded_size == 0) {
                    // Call again like the vendor sample; only a parser that
                    // stays idle keeps its tail for the next network block.
                    if (++idle_calls >= kMaxIdleDecodeCalls) break;
                } else {
                    idle_calls = 0;
                }
            }
            if (raw.len > 0 && end_of_input) {
                if (!decode_failed && raw.eos && played_audio && dec_type == ESP_AUDIO_SIMPLE_DEC_TYPE_MP3 &&
                    mp3_trailer::complete(raw.buffer, raw.len)) {
                    reached_end = true;
                    break;
                }
                decode_failed = true;
            } else if (raw.len > 0) {
                // The simple decoder may cache an incomplete frame and leave
                // its input tail unconsumed. Keep that tail at the front so a
                // later network read cannot overwrite the decoder's frame.
                std::memmove(input, raw.buffer, raw.len);
                pending_input = raw.len;
            }
            if (out_of_memory || decode_failed) break;
            if (esp_timer_get_time() - stats_at >= 10000000) {
                stats_at = esp_timer_get_time();
                ESP_LOGI(kTag, "Radio health: queued=%u/%u refills=%u max_read_ms=%u bytes=%u heap=%u largest=%u",
                    (unsigned)reader.buffer.available(), (unsigned)capacity, (unsigned)refills,
                    (unsigned)reader.max_read_ms.load(), (unsigned)reader.network_bytes.load(),
                    (unsigned)esp_get_free_heap_size(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            }
        }
        // Never close the HTTP client or release FIFO/stack while a read is in flight.
        reader.stop.store(true, std::memory_order_release);
        request.stop.store(true, std::memory_order_release);
        xTaskNotifyGive(reader_task);
        while (!reader.finished.load(std::memory_order_acquire)) vTaskDelay(pdMS_TO_TICKS(10));
        vTaskDelete(reader_task);
        ESP_LOGI(kTag, "Radio session: refills=%u max_read_ms=%u bytes=%u stack_free=%u",
            (unsigned)refills, (unsigned)reader.max_read_ms.load(),
            (unsigned)reader.network_bytes.load(), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    } while (false);

    // compressed belongs to the shared workspace until the player is stopped.
    if (s_finite_stream) clear_episode_levels();
    if (decoder) esp_audio_simple_dec_close(decoder);
    if (extension == audio_workspace::network_buffer::storage)
        audio_workspace::network_buffer::release(audio_workspace::network_buffer::Use::RadioFifo);
    else heap_caps_free(extension);
    if (moved) return phone_result;
    out_of_memory |= source.oom();
    if (s_finite_stream && reached_end && played_audio) return StreamResult::Finished;
    if (played_audio) return StreamResult::Played;
    return out_of_memory ? StreamResult::OutOfMemory : StreamResult::Failed;
}

void select_station(std::size_t index, bool remember);

void player_task(void *) {
    RadioSource::LiveCursor live_cursor{};
    uint32_t cursor_generation = 0;
    std::size_t last_attempted_station = SIZE_MAX;
    uint8_t failed_attempts = 0;
    uint8_t auto_skips = 0;
    uint8_t quick_drops = 0;
    std::size_t auto_skip_target = SIZE_MAX;
    bool reported_no_network = false;
    bool reported_paused = false;
    // Live radio is latency-sensitive: keep the Wi-Fi modem awake while it plays,
    // so HLS segment reads do not wait for DTIM, but not through a pause that may
    // last all night. The registry starts and the app ends the session BALANCED.
    bool modem_awake = false;
    const auto keep_modem_awake = [&modem_awake](bool on) {
        if (s_finite_stream || on == modem_awake) return;
        modem_awake = on;
        WifiManager::GetInstance().SetPowerSaveLevel(on ? WifiPowerSaveLevel::PERFORMANCE
                                                        : WifiPowerSaveLevel::BALANCED);
    };

    while (!s_shutdown_requested.load(std::memory_order_acquire)) {
        if (!s_network_connected.load(std::memory_order_acquire)) {
            if (!reported_no_network) {
                // An episode the user still wants resumes by itself: say so, so OK
                // is not pressed to "resume" a stream that would then really pause.
                // One that has ended stays finished; "stopped" at its last byte
                // would be saved as a place to resume from.
                const bool wanted = s_finite_stream && s_wanted_playing.load(std::memory_order_acquire);
                if (wanted || !s_finite_stream || s_episode_state.load() != RadioPlaybackState::Finished) {
                    report_playback(wanted ? RadioPlaybackState::Reconnecting : RadioPlaybackState::Stopped,
                                    PASSPORT_TR("等待网络", "等待網路"));
                }
                reported_no_network = true;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        reported_no_network = false;

        if (!s_wanted_playing.load(std::memory_order_acquire)) {
            if (!reported_paused && !s_finite_stream) {
                report_playback(RadioPlaybackState::Stopped, PASSPORT_TR("已暂停", "已暫停"));
                reported_paused = true;
            }
            keep_modem_awake(false);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        reported_paused = false;
        keep_modem_awake(true);

        const std::size_t station = s_station_index.load(std::memory_order_acquire);
        const uint32_t generation = s_generation.load(std::memory_order_acquire);
        if (generation != cursor_generation) {
            live_cursor = {};
            cursor_generation = generation;
        }
        if (station != last_attempted_station) {
            if (station != auto_skip_target) auto_skips = 0; // the user changed station
            last_attempted_station = station;
            failed_attempts = 0;
            quick_drops = 0;
        }
        s_stream_active.store(true, std::memory_order_release);
        const int64_t stream_began_us = esp_timer_get_time();
        const StreamResult result = stream_station(station, generation, live_cursor);
        if (result == StreamResult::Moved) {
            s_stream_active.store(false, std::memory_order_release);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (s_finite_stream) {
            if (request_still_current(generation, station)) {
                s_wanted_playing.store(false);
                report_playback(result == StreamResult::Finished ? RadioPlaybackState::Finished
                                                                 : RadioPlaybackState::Error, "");
            }
            s_stream_active.store(false, std::memory_order_release);
            continue;
        }
        s_stream_active.store(false, std::memory_order_release);
        if (!request_still_current(generation, station)) continue;

        if (result == StreamResult::OutOfMemory) {
            // Keep the station and its failure count; give other tasks time
            // to release memory before the next ~23 KiB decoder attempt.
            ESP_LOGW(kTag, "Radio paused for memory; retrying station %u later",
                     static_cast<unsigned>(station));
            report_playback(RadioPlaybackState::Reconnecting,
                                  PASSPORT_TR("内存不足，稍后重试", "記憶體不足，稍後重試"));
            for (unsigned i = 0; i < 100 && request_still_current(generation, station); ++i) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }

        if (result == StreamResult::Played) {
            // The stream worked at least briefly, so this station is alive and
            // simply dropped. Keep it and reconnect.
            failed_attempts = 0;
            auto_skips = 0;
            const bool brief = esp_timer_get_time() - stream_began_us < kBriefPlayUs;
            quick_drops = brief ? std::min<uint8_t>(quick_drops + 1, kMaxQuickDrops) : 0;
            report_playback(RadioPlaybackState::Reconnecting,
                                  PASSPORT_TR("信号中断，正在重连", "訊號中斷，正在重連"));
            const unsigned waits = played_reconnect_waits(quick_drops);
            for (unsigned i = 0; i < waits && request_still_current(generation, station); ++i) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }

        ++failed_attempts;
        const std::size_t count = radio_player_station_count();
        // Public directories keep dead entries around. After a few silent
        // failures, move on instead of retrying the same address forever.
        if (failed_attempts >= kMaxFailedAttempts && count > 1 && auto_skips < kMaxAutoSkips) {
            ESP_LOGW(kTag, "Station %u unreachable, skipping to the next one",
                     static_cast<unsigned>(station));
            report_playback(RadioPlaybackState::Error,
                                  PASSPORT_TR("电台无法播放 已换台", "電台無法播放 已換台"));
            for (unsigned i = 0; i < 12 && !s_shutdown_requested.load(); ++i) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            // The user picked another station (or paused) during the notice:
            // honour that instead of skipping past their choice.
            if (!request_still_current(generation, station)) continue;
            failed_attempts = 0;
            ++auto_skips;
            // Not remembered: an outage that walks the list must not replace
            // the station the user chose for the next launch.
            select_station((station + 1) % count, false);
            auto_skip_target = s_station_index.load(std::memory_order_acquire);
            continue;
        }

        // Still retrying on its own: show progress, not a dead end.
        const bool network_suspect = auto_skips >= kMaxAutoSkips;
        report_playback(RadioPlaybackState::Reconnecting,
                              network_suspect ? PASSPORT_TR("网络无法访问电台，重试中", "網路無法存取電台，重試中") : PASSPORT_TR("连接失败，正在重试", "連線失敗，正在重試"));
        for (unsigned i = 0; i < (network_suspect ? 60u : 25u) && request_still_current(generation, station); ++i) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    s_stream_active.store(false, std::memory_order_release);
    ESP_LOGI(kTag, "Player task stopped");
    if (s_player_stopped != nullptr) xSemaphoreGive(s_player_stopped);
    vTaskSuspend(nullptr);
}

}  // namespace

bool radio_player_init(bool finite_stream) {
    if (s_player_task.load(std::memory_order_acquire) != nullptr) {
        // A bounded deinit may deliberately leave a slow worker and all of its
        // resources alive.  Do not let the next app entry mistake that
        // shutting-down worker for a reusable player instance.
        return finite_stream == s_finite_stream && !s_shutdown_requested.load(std::memory_order_acquire);
    }
    if (!audio_workspace::acquire(audio_workspace::Owner::Radio)) {
        ESP_LOGE(kTag, "Audio workspace still owned by another app");
        return false;
    }
    s_shutdown_requested.store(false, std::memory_order_release);
    s_network_connected.store(false, std::memory_order_release);
    s_wanted_playing.store(false, std::memory_order_release);
    s_stream_active.store(false, std::memory_order_release);
    s_finite_stream = finite_stream;
    s_episode_state.store(RadioPlaybackState::Stopped);
    s_episode_offset.store(0);
    s_episode_total.store(0);

    s_station_mutex = xSemaphoreCreateMutex();
    s_player_stopped = xSemaphoreCreateBinary();
    static_assert(kMaxStations * sizeof(RadioStation) <= audio_workspace::radio::kStationBytes);
    static_assert(audio_workspace::radio::kCompressedBytes % alignof(RadioStation) == 0);
    s_stations = reinterpret_cast<RadioStation *>(audio_workspace::radio::stations());
    std::memset(s_stations, 0, kMaxStations * sizeof(RadioStation));
    auto cleanup_failed_init = []() {
        if (s_stations) {
            s_stations = nullptr;
        }
        if (s_player_stopped) {
            vSemaphoreDelete(s_player_stopped);
            s_player_stopped = nullptr;
        }
        if (s_station_mutex) {
            vSemaphoreDelete(s_station_mutex);
            s_station_mutex = nullptr;
        }
        bsp_audio_deinit();
        audio_workspace::release(audio_workspace::Owner::Radio);
        ESP_LOGE(kTag, "Player init failed. free=%u largest=%u",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return false;
    };
    if (!s_station_mutex || !s_player_stopped || !s_stations) return cleanup_failed_init();
    if (finite_stream) {
        s_station_count.store(1);
        s_station_index.store(0);
    } else {
        // The saved index is relative to a changing city list. Restore by
        // address or name even if discovery fails and only built-in stations remain.
        RadioStation remembered;
        const bool known = load_station(remembered);
        if (!install_stations(kRadioPresets, sizeof(kRadioPresets) / sizeof(kRadioPresets[0]),
                              known ? &remembered : nullptr, nullptr)) return cleanup_failed_init();
    }

    if (bsp_audio_init_playback() != ESP_OK) return cleanup_failed_init();
    if (esp_audio_dec_register_default() != ESP_AUDIO_ERR_OK) {
        bsp_audio_deinit();
        return cleanup_failed_init();
    }
    if (esp_audio_simple_dec_register_default() != ESP_AUDIO_ERR_OK) {
        esp_audio_dec_unregister_default();
        bsp_audio_deinit();
        return cleanup_failed_init();
    }
    s_decoders_registered = true;
    bsp_audio_set_volume(100);

    if (!s_finite_stream) {
        radio_ui_set_station(s_station_index.load(), radio_player_station_count(),
                             radio_player_station(s_station_index.load()));
        radio_ui_set_volume(radio_player_volume());
    }
    TaskHandle_t task = xTaskCreateStatic(player_task, "radio_stream", kStreamStackBytes, nullptr, 6,
        reinterpret_cast<StackType_t *>(audio_workspace::storage), &s_stream_tcb);
    if (task == nullptr) {
        esp_audio_simple_dec_unregister_default();
        esp_audio_dec_unregister_default();
        s_decoders_registered = false;
        bsp_audio_deinit();
        return cleanup_failed_init();
    }
    s_player_task.store(task, std::memory_order_release);
    ESP_LOGI(kTag, "Player ready. free=%u largest=%u", (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return true;
}

bool radio_player_deinit(uint32_t timeout_ms) {
    s_wanted_playing.store(false, std::memory_order_release);
    s_network_connected.store(false, std::memory_order_release);
    s_shutdown_requested.store(true, std::memory_order_release);
    s_generation.fetch_add(1, std::memory_order_acq_rel);

    if (s_player_task.load(std::memory_order_acquire) != nullptr) {
        if (s_player_stopped == nullptr ||
            xSemaphoreTake(s_player_stopped, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
            if (timeout_ms) ESP_LOGE(kTag, "Player task did not stop in %ums; keeping resources alive",
                     (unsigned)timeout_ms);
            return false;
        }
    }

    // The worker reports completion and suspends. Delete it before allowing
    // the next application to use its stack/buffers in the shared workspace.
    if (auto task = s_player_task.exchange(nullptr)) vTaskDelete(task);
    if (s_decoders_registered) {
        esp_audio_simple_dec_unregister_default();
        esp_audio_dec_unregister_default();
        s_decoders_registered = false;
    }
    bsp_audio_deinit();
    if (s_player_stopped) {
        vSemaphoreDelete(s_player_stopped);
        s_player_stopped = nullptr;
    }
    if (s_station_mutex) {
        vSemaphoreDelete(s_station_mutex);
        s_station_mutex = nullptr;
    }
    if (s_stations) {
        s_stations = nullptr;
    }
    s_station_count.store(0, std::memory_order_release);
    s_lineup.online.reset();
    audio_workspace::release(audio_workspace::Owner::Radio);
    ESP_LOGI(kTag, "Player deinit complete. free=%u largest=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return true;
}

void radio_player_set_network(bool connected) {
    if (s_network_connected.exchange(connected) == connected) return;
    s_generation.fetch_add(1, std::memory_order_acq_rel);
}

bool radio_player_play_episode(const char *url, uint32_t offset) {
    if (!s_finite_stream || !s_player_task.load() || !url || !*url ||
        std::strlen(url) >= kEpisodeUrlBytes || s_shutdown_requested.load() || s_wanted_playing.load() ||
        s_stream_active.load()) return false;
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    std::strcpy(episode_url(), url);
    s_episode_offset.store(offset);
    s_episode_total.store(0);
    report_playback(RadioPlaybackState::Connecting, "");
    s_wanted_playing.store(true, std::memory_order_release);
    return true;
}

EpisodePlayback radio_player_episode() {
    return {s_episode_state.load(), s_episode_offset.load(), s_episode_total.load()};
}

void radio_player_episode_levels(uint8_t out[kEpisodeMeterBars]) {
    if (!out) return;
    if (!s_finite_stream || !s_stream_active.load(std::memory_order_acquire) ||
        !s_wanted_playing.load(std::memory_order_acquire)) {
        std::memset(out, 0, kEpisodeMeterBars);
        return;
    }
    for (std::size_t i = 0; i < kEpisodeMeterBars; ++i) {
        out[i] = s_episode_levels[i].load(std::memory_order_relaxed);
    }
}

void radio_player_toggle() {
    radio_player_set_playing(!radio_player_is_playing());
}

void radio_player_set_playing(bool playing) {
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    s_wanted_playing.store(playing, std::memory_order_release);
    if (!playing) {
        if (s_finite_stream) clear_episode_levels();
        report_playback(RadioPlaybackState::Stopped, PASSPORT_TR("已暂停", "已暫停"));
    }
}

bool radio_player_is_playing() {
    return s_wanted_playing.load(std::memory_order_acquire);
}

bool radio_player_waiting_for_phone() {
    return !s_finite_stream && s_network_connected.load() && radio_player_is_playing() &&
           phone_relay::active() && !phone_relay::connected();
}

bool radio_player_wait_idle(uint32_t timeout_ms) {
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    while (s_stream_active.load(std::memory_order_acquire)) {
        if (static_cast<int32_t>(deadline - xTaskGetTickCount()) <= 0) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

std::size_t radio_player_local_count() {
    return s_lineup.local_count; // stable while the initial catalog is installed
}

RadioStation radio_player_local_station(std::size_t index) {
    RadioStation result{};
    if (s_station_mutex && xSemaphoreTake(s_station_mutex, pdMS_TO_TICKS(250)) == pdTRUE) {
        if (s_stations && index < s_lineup.local_count) result = s_stations[index];
        xSemaphoreGive(s_station_mutex);
    }
    return result;
}

bool radio_player_choose(RadioBank bank, std::size_t index, std::unique_ptr<RadioDirectoryPage> &page) {
    if (s_finite_stream || !s_stations || !s_station_mutex || radio_player_is_playing() ||
        xSemaphoreTake(s_station_mutex, pdMS_TO_TICKS(250)) != pdTRUE) return false;
    const bool online = bank == RadioBank::Online;
    const std::size_t count = online ? (page ? page->count : 0) : s_lineup.base_count;
    if (bank == RadioBank::Featured) index = s_lineup.featured_index(s_stations, index);
    if (index >= count || (online && count > RadioDirectoryPage::kSize) ||
        (bank == RadioBank::Local && index >= s_lineup.local_count)) {
        xSemaphoreGive(s_station_mutex);
        return false;
    }
    if (online) s_lineup.online = std::move(page);
    else s_lineup.online.reset();
    s_station_count.store(count);
    s_station_index.store(index);
    xSemaphoreGive(s_station_mutex);
    radio_player_set_station(index);
    return true;
}

std::unique_ptr<RadioDirectoryPage> radio_player_recent() {
    std::unique_ptr<RadioDirectoryPage> page;
    std::unique_ptr<uint8_t[]> data(new (std::nothrow) uint8_t[radio_recent::kBytes]);
    nvs_handle_t handle;
    if (!data || nvs_open("radio", NVS_READONLY, &handle) != ESP_OK) return page;
    std::size_t size = radio_recent::kBytes;
    const esp_err_t error = nvs_get_blob(handle, "recent", data.get(), &size);
    nvs_close(handle);
    if (error != ESP_OK) return page;
    page.reset(new (std::nothrow) RadioDirectoryPage{});
    if (page) page->count = radio_recent::unpack(data.get(), size, page->rows, RadioDirectoryPage::kSize);
    if (page && !page->count) page.reset();
    return page;
}

void radio_player_remember_heard() {
    // A pause or station change starts a new generation, so this runs once per listen.
    if (s_finite_stream || s_heard_generation.load() != s_generation.load()) return;
    s_heard_generation.store(0);
    auto page = radio_player_recent();
    if (!page) page.reset(new (std::nothrow) RadioDirectoryPage{});
    std::unique_ptr<uint8_t[]> data(new (std::nothrow) uint8_t[radio_recent::kBytes]);
    if (!page || !data) return;
    const RadioStation station = radio_player_station(s_station_index.load());
    if (!station.url[0] || (page->count && radio_recent::same(page->rows[0], station))) return;
    radio_recent::insert_first(*page, station);
    const std::size_t size = radio_recent::pack(*page, data.get(), radio_recent::kBytes);
    nvs_handle_t handle;
    if (nvs_open("radio", NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_blob(handle, "recent", data.get(), size) != ESP_OK)
        ESP_LOGW(kTag, "Recent stations not saved");
    nvs_commit(handle);
    nvs_close(handle);
}

void radio_player_select_relative(int delta) {
    radio_player_remember_heard();
    const int count = static_cast<int>(radio_player_station_count());
    const int current = static_cast<int>(s_station_index.load());
    const std::size_t next = static_cast<std::size_t>((current + delta + count) % count);
    radio_player_set_station(next);
}

namespace {

void select_station(std::size_t index, bool remember) {
    index %= radio_player_station_count();
    s_station_index.store(index, std::memory_order_release);
    s_generation.fetch_add(1, std::memory_order_acq_rel);
    const RadioStation chosen = radio_player_station(index);
    if (remember) save_station(chosen);
    radio_ui_set_station(index, radio_player_station_count(), chosen);
    if (radio_player_is_playing()) {
        report_playback(RadioPlaybackState::Connecting, PASSPORT_TR("正在切换电台", "正在切換電台"));
    }
}

}  // namespace

void radio_player_set_station(std::size_t index) {
    select_station(index, true);
}

std::size_t radio_player_station_index() {
    return s_station_index.load(std::memory_order_acquire);
}

std::size_t radio_player_station_count() {
    return std::max<std::size_t>(s_station_count.load(std::memory_order_acquire), 1);
}

RadioStation radio_player_station(std::size_t index) {
    return station_snapshot(index);
}

bool radio_player_replace_stations(const RadioStation *stations, std::size_t count) {
    std::size_t selected = 0;
    if (!install_stations(stations, count, nullptr, &selected)) return false;

    const RadioStation chosen = radio_player_station(selected);
    radio_ui_set_station(selected, radio_player_station_count(), chosen);
    ESP_LOGI(kTag, "Installed local catalog with %u stations",
             static_cast<unsigned>(radio_player_station_count()));
    return true;
}

bool radio_player_replace_stations_resuming(const RadioStation *stations,
                                           std::size_t count) {
    // Nothing is saved here: a station missing from this catalog must stay remembered.
    RadioStation remembered;
    const bool has_remembered = load_station(remembered);

    std::size_t selected = 0;
    if (!install_stations(stations, count, has_remembered ? &remembered : nullptr,
                          &selected)) {
        return false;
    }

    const RadioStation chosen = radio_player_station(selected);
    radio_ui_set_station(selected, radio_player_station_count(), chosen);
    if (has_remembered) {
        ESP_LOGI(kTag, "Resumed station '%s' at index %u",
                 chosen.name, static_cast<unsigned>(selected));
    } else {
        ESP_LOGI(kTag, "Installed local catalog with %u stations",
                 static_cast<unsigned>(radio_player_station_count()));
    }
    return true;
}

void radio_player_set_volume(uint8_t volume) {
    settings_set_volume(volume);
    if (!s_finite_stream) radio_ui_set_volume(radio_player_volume());
}

uint8_t radio_player_volume() {
    return bsp_audio_get_master_volume();
}
