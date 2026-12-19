#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

// Foreground audio apps share this storage. Release it only after their worker
// has stopped using its stack or buffers.
namespace audio_workspace {
enum class Owner { None, Radio, Xiaozhi, Muse, MusePairing, Music };
constexpr std::size_t kRealtimeBytes = 22 * 1024;
// Same exclusive owner as the realtime stack/frame area. Xiaozhi's Opus
// half-duplex encoder/decoder, Muse reassembly and Radio compressed FIFO never
// coexist. Codec handoffs require the audio worker to be completely idle.
constexpr std::size_t kAuxBytes = 26 * 1024;
constexpr std::size_t kBytes = kRealtimeBytes + kAuxBytes;
alignas(16) inline std::uint8_t storage[kBytes];
inline std::uint8_t *aux() { return storage + kRealtimeBytes; }
// The foreground radio worker borrows this for its FIFO until its HTTP reader
// exits. Muse used it for its TLS RX record while the content limit was 8 KiB;
// at 16 KiB (since rc.71) that record does not fit and comes from the heap,
// which the launcher's Muse heap gate accounts for. Radio is heap-tight, so
// the slot stays.
namespace network_buffer {
enum class Use { None, MuseTls, RadioFifo, MusePicture };
alignas(16) inline std::uint8_t storage[9 * 1024];
inline std::atomic<Use> owner{Use::None};
inline bool acquire(Use use) {
    Use empty = Use::None;
    return owner.compare_exchange_strong(empty, use);
}
inline void release(Use use) {
    owner.compare_exchange_strong(use, Use::None);
}
}
// Explicit app layouts: these slices coexist only within the exclusive owner.
namespace muse {
constexpr std::size_t kReceiveBytes = 17 * 1024;
constexpr std::size_t kTransmitBytes = 4 * 1024;
constexpr std::size_t kSendScratchBytes = 3 * 1024;
inline std::uint8_t *service_scratch() { return aux() + kReceiveBytes; }
inline std::uint8_t *envelope_scratch() { return service_scratch() + kSendScratchBytes; }
constexpr std::size_t kQueueSlotBytes = 1152;
constexpr unsigned kQueueSlots = 2;
inline std::uint8_t *queue_slot(unsigned i) {
    return envelope_scratch() + kSendScratchBytes + i * kQueueSlotBytes;
}
static_assert(kReceiveBytes + kTransmitBytes <= kRealtimeBytes);
static_assert(kReceiveBytes + 2 * kSendScratchBytes + kQueueSlots * kQueueSlotBytes <= kAuxBytes);
}
namespace radio {
constexpr std::size_t kCompressedBytes = 16 * 1024;
inline std::uint8_t *stations() { return aux() + kCompressedBytes; }
constexpr std::size_t kStationBytes = kAuxBytes - kCompressedBytes;
}
// NetEase music: same realtime layout as Radio; aux = compressed FIFO, then
// the track/playlist/lyric model laid out by the app (static_assert there).
namespace music {
constexpr std::size_t kCompressedBytes = 16 * 1024;
inline std::uint8_t *model() { return aux() + kCompressedBytes; }
constexpr std::size_t kModelBytes = kAuxBytes - kCompressedBytes;
}
inline std::atomic<Owner> owner{Owner::None};
inline bool acquire(Owner requested) {
    Owner empty = Owner::None;
    return requested != Owner::None && owner.compare_exchange_strong(empty, requested);
}
inline bool release(Owner requested) {
    return requested != Owner::None && owner.compare_exchange_strong(requested, Owner::None);
}
}
