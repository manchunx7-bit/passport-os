// gzip (RFC 1952) framing for AIHOT replies.
//
// Since 2026-12 aihot.news answers its API only with compressed bodies (HTTP
// 406 for Accept-Encoding: identity). The device keeps the small gzip body in
// 1 KB pieces and inflates them with the ROM tinfl. This header holds the pure
// parts - header/trailer framing and the CRC check - so host tests can run
// them on real server replies.
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace aihot {

inline bool is_gzip(const uint8_t *data, size_t size) {
    return size >= 2 && data[0] == 0x1F && data[1] == 0x8B;
}

// Parses a member header within data[0, size); *offset receives the first
// byte of the deflate stream. Optional fields must fit in the given bytes.
inline bool gzip_header(const uint8_t *data, size_t size, size_t *offset) {
    constexpr uint8_t kHeaderCrc = 2, kExtra = 4, kName = 8, kComment = 16, kReserved = 0xE0;
    if (size < 10 || !is_gzip(data, size) || data[2] != 8 /* deflate */) return false;
    const uint8_t flags = data[3];
    if (flags & kReserved) return false;
    size_t at = 10;
    if (flags & kExtra) {
        if (at + 2 > size) return false;
        at += 2 + (data[at] | (data[at + 1] << 8));
    }
    for (uint8_t zero_terminated : {kName, kComment}) {
        if (!(flags & zero_terminated)) continue;
        while (at < size && data[at]) ++at;
        if (at >= size) return false;
        ++at;
    }
    if (flags & kHeaderCrc) at += 2;
    if (at >= size) return false;
    *offset = at;
    return true;
}

// The 8-byte trailer: CRC-32 and uncompressed length (mod 2^32), little endian.
inline void gzip_trailer(const uint8_t trailer[8], uint32_t *crc, uint32_t *size) {
    auto le32 = [&](int i) {
        return static_cast<uint32_t>(trailer[i]) | static_cast<uint32_t>(trailer[i + 1]) << 8 |
               static_cast<uint32_t>(trailer[i + 2]) << 16 | static_cast<uint32_t>(trailer[i + 3]) << 24;
    };
    *crc = le32(0);
    *size = le32(4);
}

// Raw deflate stream inside one contiguous gzip member, and its trailer.
struct GzipMember {
    size_t offset = 0;   // first byte of the deflate stream
    size_t length = 0;   // deflate bytes, trailer excluded
    uint32_t crc = 0;    // CRC-32 of the uncompressed data
    uint32_t size = 0;   // uncompressed length (mod 2^32)
};

inline bool gzip_member(const uint8_t *data, size_t size, GzipMember *member) {
    if (size < 18) return false;
    const size_t end = size - 8;
    size_t offset = 0;
    if (!gzip_header(data, end, &offset)) return false;
    member->offset = offset;
    member->length = end - offset;
    gzip_trailer(data + end, &member->crc, &member->size);
    return true;
}

// Standard CRC-32 (zlib/gzip). Bitwise: ~2 ms for a 17 KB reply, no table RAM.
inline uint32_t crc32(const uint8_t *data, size_t size, uint32_t crc = 0) {
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

}  // namespace aihot
