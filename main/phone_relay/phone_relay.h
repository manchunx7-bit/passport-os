#pragma once
#include <cstddef>
#include <cstdint>

// Phone listening: a phone on the same network opens http://<device>:8080/ and plays
// everything the device would, so sound reaches whatever headphones the phone uses.
// Music, episodes and radio are passed on undecoded; other sounds go out as live PCM.
namespace phone_relay {
bool start();      // listen; false when memory or the port is unavailable
void stop();       // closes the server and the phone
bool active();     // started: the speaker stays silent
bool connected();  // a phone page is open and wants sound
void restore();    // once after boot: keep listening across a clean-launch restart
void set_title(const char *title, const char *artist = nullptr);  // shown by the next session

// One compressed stream, pulled by the calling player task.
struct Stream {
    int (*read)(void *, uint8_t *, std::size_t);  // > 0 bytes, 0 nothing yet, < 0 broken
    bool (*complete)(void *);                     // whole file read
    bool (*cancelled)(void *);
    // What the phone is playing: time since this stream began, matching input offset.
    void (*progress)(void *, uint32_t ms, uint32_t bytes, bool playing);
    void *context;
    bool finite;
};
enum class End : uint8_t {
    Finished,   // the phone played all of it
    Cancelled,
    Left,       // phone gone or relay switched off: resume from `bytes`
    Broken,     // the source failed
    NotAudio,   // no MP3/AAC found
};
struct Played {
    End end;
    uint32_t ms, bytes;
    bool heard;  // the phone reported sound
};
constexpr std::size_t kScratchBytes = 2304;
bool wait_phone(bool (*cancelled)(void *), void *context);  // false: cancelled or switched off
Played play(const Stream &stream, uint8_t *scratch);        // kScratchBytes
}  // namespace phone_relay
