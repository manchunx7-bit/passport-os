#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mp3_trailer {
inline uint32_t le32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Match a complete metadata suffix left by a decoder after the final MP3 frame.
inline bool complete(const uint8_t *data, size_t size) {
    if (size >= 128 && std::memcmp(data + size - 128, "TAG", 3) == 0) {
        size -= 128;
        if (!size) return true;
    }
    if (size < 32) return false;
    const uint8_t *footer = data + size - 32;
    if (std::memcmp(footer, "APETAGEX", 8) || le32(footer + 8) != 2000) return false;
    const uint32_t flags = le32(footer + 20);
    if (flags & 0x60000000u) return false; // not a footer
    if (flags & 0x80000000u) {
        if (size < 64 || std::memcmp(data, footer, 20) || le32(data + 20) != (flags | 0x20000000u)) return false;
        data += 32;
        size -= 32;
    }
    if (le32(footer + 12) != size) return false;
    const uint32_t items = le32(footer + 16);
    for (uint32_t i = 0; i < items; ++i) {
        if (footer - data < 10) return false; // value size, flags, nonempty key and terminator
        const uint32_t value_size = le32(data);
        data += 8;
        const auto *zero = static_cast<const uint8_t *>(std::memchr(data, 0, footer - data));
        if (!zero || zero == data || value_size > size_t(footer - (zero + 1))) return false;
        data = zero + 1 + value_size;
    }
    return data == footer;
}
}  // namespace mp3_trailer
