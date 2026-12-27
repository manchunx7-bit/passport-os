#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Splits a downloaded byte stream into whole-stream MP3 or ADTS AAC frames without
// decoding: tags, cover art and damaged bytes are dropped, and frame headers give the
// exact playing time. MPEG-TS input (HLS stations) is unwrapped to its ADTS audio.
namespace phone_relay {
class FrameFilter {
public:
    enum class Kind : uint8_t { Unknown, Mp3, Aac };
    static constexpr std::size_t kHeaderBytes = 10;
    // feed() writes at most this much more than it was given: a header and, for
    // MPEG-TS, the packet that an earlier call left incomplete.
    static constexpr std::size_t kSlack = kHeaderBytes + 188;

    // Appends playable bytes to out (capacity >= bytes + kSlack) and returns their count.
    std::size_t feed(const uint8_t *data, std::size_t bytes, uint8_t *out) {
        if (!fed_ && bytes) ts_ = data[0] == 0x47 && (bytes <= 188 || data[188] == 0x47);
        fed_ += bytes;
        out_ = out;
        out_size_ = 0;
        if (ts_) for (std::size_t i = 0; i < bytes; ++i) packet_byte(data[i]);
        else elementary(data, bytes, fed_ - bytes);
        return out_size_;
    }
    Kind kind() const { return kind_; }
    uint32_t ms() const { return static_cast<uint32_t>(micros_ / 1000); }
    // Input offset at which the newest frame starts; a bookmark there replays nothing else.
    uint32_t frame_offset() const { return frame_at_; }

private:
    void elementary(const uint8_t *data, std::size_t bytes, uint32_t offset) {
        for (std::size_t i = 0; i < bytes;) {
            if (skip_) {
                const std::size_t n = skip_ < bytes - i ? skip_ : bytes - i;
                skip_ -= n;
                i += n;
            } else if (left_) {
                const std::size_t n = left_ < bytes - i ? left_ : bytes - i;
                std::memcpy(out_ + out_size_, data + i, n);
                out_size_ += n;
                left_ -= n;
                i += n;
            } else {
                header_[held_++] = data[i++];
                while (held_ && !accept(data + i, bytes - i, offset + i)) {
                    // Not a frame here: slide by one byte and look again.
                    std::memmove(header_, header_ + 1, --held_);
                    if (++lost_ > kForgetBytes) locked_ = false;
                }
            }
        }
    }

    // False: header_ cannot start a frame. True: consumed, or more bytes are needed.
    bool accept(const uint8_t *next, std::size_t available, uint32_t next_offset) {
        if (header_[0] == 'I') {  // ID3v2, also between HLS segments
            static constexpr char kId3[] = "ID3";
            for (unsigned i = 1; i < held_ && i < 3; ++i) if (header_[i] != kId3[i]) return false;
            if (held_ < kHeaderBytes) return true;
            if ((header_[6] | header_[7] | header_[8] | header_[9]) & 0x80) return false;
            skip_ = uint32_t(header_[6]) << 21 | uint32_t(header_[7]) << 14 | uint32_t(header_[8]) << 7 | header_[9];
            held_ = 0;
            return true;
        }
        if (header_[0] != 0xff) return false;
        if (held_ < 2) return true;
        const bool aac = (header_[1] & 0xf6) == 0xf0;
        if (!aac && ((header_[1] & 0xe0) != 0xe0 || (header_[1] & 0x06) != 0x02)) return false;
        if (kind_ != Kind::Unknown && aac != (kind_ == Kind::Aac)) return false;
        const unsigned need = aac ? 7 : 4;
        if (held_ < need) return true;
        uint32_t size = 0, rate = 0, samples = 0;
        uint8_t format = 0;
        if (!(aac ? parse_aac(size, rate, samples, format) : parse_mp3(size, rate, samples, format))) return false;
        if (locked_ && format != format_) return false;
        // Before trusting the first header, check the following one when it is in reach.
        if (!locked_ && size - held_ + 1 < available) {
            const uint8_t *after = next + size - held_;
            if (after[0] != 0xff || (after[1] & (aac ? 0xf6 : 0xe6)) != (aac ? 0xf0 : 0xe2)) return false;
        }
        kind_ = aac ? Kind::Aac : Kind::Mp3;
        format_ = format;
        locked_ = true;
        lost_ = 0;
        frame_at_ = next_offset - held_;
        micros_ += uint64_t(samples) * 1000000 / rate;
        std::memcpy(out_ + out_size_, header_, held_);
        out_size_ += held_;
        left_ = size - held_;
        held_ = 0;
        return true;
    }

    bool parse_mp3(uint32_t &size, uint32_t &rate, uint32_t &samples, uint8_t &format) const {
        static constexpr uint16_t kRates[] = {44100, 48000, 32000};
        static constexpr uint8_t kV1[] = {0, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40};   // x 8 kbps
        static constexpr uint8_t kV2[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20};
        const unsigned version = header_[1] >> 3 & 3, bitrate = header_[2] >> 4, index = header_[2] >> 2 & 3;
        if (version == 1 || !bitrate || bitrate == 15 || index == 3) return false;
        const bool v1 = version == 3;
        rate = kRates[index] >> (v1 ? 0 : version == 2 ? 1 : 2);
        samples = v1 ? 1152 : 576;
        size = samples / 8 * (v1 ? kV1 : kV2)[bitrate] * 8000 / rate + (header_[2] >> 1 & 1);
        // Mono and stereo frames may alternate inside one file; the rate may not.
        format = static_cast<uint8_t>(version << 2 | index);
        return true;
    }

    bool parse_aac(uint32_t &size, uint32_t &rate, uint32_t &samples, uint8_t &format) const {
        static constexpr uint32_t kRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                              22050, 16000, 12000, 11025, 8000, 7350};
        const unsigned index = header_[2] >> 2 & 15;
        if (index >= sizeof(kRates) / sizeof(kRates[0])) return false;
        rate = kRates[index];
        size = uint32_t(header_[3] & 3) << 11 | uint32_t(header_[4]) << 3 | header_[5] >> 5;
        samples = 1024 * ((header_[6] & 3) + 1);
        format = static_cast<uint8_t>(index << 3 | (header_[2] & 1) << 2 | header_[3] >> 6);
        return size > 7;
    }

    void packet_byte(uint8_t byte) {
        if (!packet_size_ && byte != 0x47) return;
        packet_[packet_size_++] = byte;
        if (packet_size_ < sizeof(packet_)) return;
        packet_size_ = 0;
        const bool start = packet_[1] & 0x40, payload = packet_[3] & 0x10;
        const uint16_t pid = static_cast<uint16_t>((packet_[1] & 0x1f) << 8 | packet_[2]);
        std::size_t at = 4;
        if (packet_[3] & 0x20) at += 1u + packet_[4];
        if (!payload || at >= sizeof(packet_)) return;
        if (start) {
            const uint8_t *pes = packet_ + at;
            const bool audio = at + 9 <= sizeof(packet_) && !pes[0] && !pes[1] && pes[2] == 1 && (pes[3] & 0xe0) == 0xc0;
            if (!audio) return;  // tables or video
            if (!pid_) pid_ = pid;
            if (pid != pid_) return;
            at += 9u + pes[8];
            if (at >= sizeof(packet_)) return;
        } else if (!pid_ || pid != pid_) return;
        elementary(packet_ + at, sizeof(packet_) - at, fed_);
    }

    static constexpr uint32_t kForgetBytes = 8192;  // then a station may have changed format
    uint8_t *out_ = nullptr;
    std::size_t out_size_ = 0;
    uint64_t micros_ = 0;
    uint32_t fed_ = 0, frame_at_ = 0, left_ = 0, skip_ = 0, lost_ = 0;
    uint16_t pid_ = 0;
    uint8_t held_ = 0, format_ = 0, packet_size_ = 0;
    Kind kind_ = Kind::Unknown;
    bool locked_ = false, ts_ = false;
    uint8_t header_[kHeaderBytes]{};
    uint8_t packet_[188];
};
}  // namespace phone_relay
