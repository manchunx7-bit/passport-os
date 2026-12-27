#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
typedef void (*bsp_audio_sink_t)(const int16_t *samples, size_t count, uint32_t hz);
inline std::atomic<bsp_audio_sink_t> audio_sink{nullptr};
inline std::atomic<uint8_t> master_volume{80};
inline void bsp_audio_set_sink(bsp_audio_sink_t sink) { audio_sink = sink; }
inline uint8_t bsp_audio_get_master_volume() { return master_volume; }
