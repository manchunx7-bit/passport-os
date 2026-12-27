#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

struct RadioStation {
    char name[64];
    char description[96];
    char url[256];
    // Real FM frequency in units of 0.1 MHz (for example 947 means 94.7 MHz).
    // Zero means the directory entry carried no usable frequency, and the dial
    // falls back to spreading the station across the scale by its position.
    uint16_t frequency_decihz;
};

struct RadioDirectoryPage {
    static constexpr std::size_t kSize = 8;
    RadioStation rows[kSize];
    std::size_t count = 0;
    bool more = false;
    std::size_t next = 0;  // directory offset of the following page
};
enum class RadioBank { Local, Featured, Online };
std::size_t radio_player_local_count();
RadioStation radio_player_local_station(std::size_t index);
// Stations heard for a while, latest first; null when there are none.
std::unique_ptr<RadioDirectoryPage> radio_player_recent();
// Adds the current station to that list once it has been heard long enough.
// Call on the input task before a pause, a station change or the app's exit.
void radio_player_remember_heard();
// Online also plays from the recent list. Only a confirmed online choice
// transfers ownership of the page.
bool radio_player_choose(RadioBank bank, std::size_t index, std::unique_ptr<RadioDirectoryPage> &page);

enum class RadioPlaybackState {
    Stopped,
    Connecting,
    Buffering,
    Playing,
    Reconnecting,
    Error,
    Finished,
};

// A finite stream shares the radio decoder/workspace but has no station UI or auto-skip.
inline constexpr std::size_t kEpisodeUrlBytes = 2048;  // Includes the terminating NUL.
inline constexpr std::size_t kEpisodeMeterBars = 18;
struct EpisodePlayback {
    RadioPlaybackState state;
    uint32_t offset;
    uint32_t total;
};
bool radio_player_init(bool finite_stream = false);
bool radio_player_play_episode(const char *url, uint32_t offset);
EpisodePlayback radio_player_episode();
void radio_player_episode_levels(uint8_t out[kEpisodeMeterBars]);
// Stops the streaming task and releases decoder, codec, I2S/DMA and sync
// resources. Returns false when the worker did not exit within the bounded
// wait; in that case resources are deliberately kept to avoid use-after-free.
bool radio_player_deinit(uint32_t timeout_ms = 5000);
void radio_player_set_network(bool connected);
void radio_player_toggle();
void radio_player_set_playing(bool playing);
bool radio_player_is_playing();
// Live radio only. Paused playback and station discovery do not wait for audio.
bool radio_player_waiting_for_phone();
bool radio_player_wait_idle(uint32_t timeout_ms);
void radio_player_select_relative(int delta);
void radio_player_set_station(std::size_t index);
std::size_t radio_player_station_index();
std::size_t radio_player_station_count();
RadioStation radio_player_station(std::size_t index);
bool radio_player_replace_stations(const RadioStation *stations, std::size_t count);
// Installs a catalog and keeps listening to the station the user last chose
// when the new catalog still offers it, so a restart resumes where it left off.
bool radio_player_replace_stations_resuming(const RadioStation *stations,
                                           std::size_t count);
// Same persisted system volume used by Settings and Xiaozhi, including 0=mute.
void radio_player_set_volume(uint8_t volume);
uint8_t radio_player_volume();
