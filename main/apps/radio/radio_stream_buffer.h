#pragma once

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <climits>
#include <cstring>

namespace radio_stream {
// Single producer (HTTP) / single consumer (decoder). Positions run modulo
// twice the capacity, so full and empty stay distinct for any capacity and the
// counters never overflow. Storage is owned by the session and outlives both
// workers.
class Buffer {
public:
    Buffer(uint8_t *storage, std::size_t capacity) : Buffer(storage, capacity, nullptr, 0) {}
    // Optional second block: a reserved area plus a temporary heap extension
    // behave as one ring without needing one large contiguous allocation.
    Buffer(uint8_t *first, std::size_t first_bytes, uint8_t *second, std::size_t second_bytes)
        : first_(first), second_(second_bytes ? second : nullptr), split_(first_bytes),
          capacity_(first_bytes + (second_ ? second_bytes : 0)) {
        assert(first && first_bytes && capacity_ <= UINT32_MAX / 2);
    }
    std::size_t capacity() const { return capacity_; }
    std::size_t available() const {
        return distance(write_.load(std::memory_order_acquire), read_.load(std::memory_order_acquire));
    }
    uint8_t *write_data(std::size_t &contiguous) {
        const auto written = write_.load(std::memory_order_relaxed);
        const auto used = distance(written, read_.load(std::memory_order_acquire));
        const auto offset = written % capacity_;
        contiguous = std::min<std::size_t>(capacity_ - used, run(offset));
        return at(offset);
    }
    void commit(std::size_t bytes) {
        write_.store(advance(write_.load(std::memory_order_relaxed), bytes), std::memory_order_release);
    }
    std::size_t read(uint8_t *target, std::size_t capacity) {
        const auto consumed = read_.load(std::memory_order_relaxed);
        const auto bytes = std::min<std::size_t>(capacity,
            distance(write_.load(std::memory_order_acquire), consumed));
        for (std::size_t done = 0; done < bytes;) {
            const auto offset = (consumed + done) % capacity_;
            const auto n = std::min<std::size_t>(bytes - done, run(offset));
            std::memcpy(target + done, at(offset), n);
            done += n;
        }
        read_.store(advance(consumed, bytes), std::memory_order_release);
        return bytes;
    }
private:
    std::size_t distance(uint32_t to, uint32_t from) const {
        return to >= from ? to - from : to + 2 * capacity_ - from;
    }
    uint32_t advance(uint32_t position, std::size_t bytes) const {
        const std::size_t next = position + bytes;
        return static_cast<uint32_t>(next >= 2 * capacity_ ? next - 2 * capacity_ : next);
    }
    // Bytes until the end of the block holding `offset`.
    std::size_t run(std::size_t offset) const {
        return offset < split_ ? split_ - offset : capacity_ - offset;
    }
    uint8_t *at(std::size_t offset) const {
        return offset < split_ ? first_ + offset : second_ + (offset - split_);
    }
    uint8_t *const first_;
    uint8_t *const second_;
    const std::size_t split_;
    const std::size_t capacity_;
    std::atomic<uint32_t> read_{0}, write_{0};
};

// Bytes to queue before (re)starting playback. Live HLS stalls while the next
// segment opens, so it keeps most of the FIFO; direct streams and episodes
// keep the short 8 KiB start so tune-in latency does not grow with the FIFO.
inline std::size_t resume_bytes(std::size_t capacity, bool live_hls) {
    return live_hls ? capacity * 3 / 4 : std::min<std::size_t>(capacity / 2, 8 * 1024);
}

// Some broadcasters send ICY metadata even when the request opts out. Strip it
// before MP3 parsing, including length/data split across reads or FIFO wraps.
class IcyFilter {
public:
    explicit IcyFilter(uint32_t interval = 0) : interval_(interval), audio_left_(interval) {}
    std::size_t filter(uint8_t *data, std::size_t bytes) {
        if (!interval_) return bytes;
        std::size_t out = 0;
        for (std::size_t i = 0; i < bytes; ++i) {
            if (metadata_left_) {
                if (--metadata_left_ == 0) audio_left_ = interval_;
            } else if (audio_left_) {
                data[out++] = data[i];
                --audio_left_;
            } else {
                metadata_left_ = static_cast<uint32_t>(data[i]) * 16;
                if (!metadata_left_) audio_left_ = interval_;
            }
        }
        return out;
    }
private:
    const uint32_t interval_;
    uint32_t audio_left_, metadata_left_{0};
};
}  // namespace radio_stream
