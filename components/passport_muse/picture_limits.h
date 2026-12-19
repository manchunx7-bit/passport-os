#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace muse_picture {
constexpr size_t max_bytes = 9 * 1024;
// The sender is asked for at most this many bytes; the remainder covers an
// inserted JFIF header and an encoder that slightly overshoots.
constexpr size_t target_bytes = 4500;
static_assert(target_bytes + 18 <= max_bytes);
constexpr char prefix[] = "data:image/jpeg;base64,";

// Only fetch directly from public IPv4 addresses. Pass the checked numeric IP
// to the transport so a second DNS lookup cannot change the destination.
inline bool public_ip(uint32_t ip) {
    unsigned a = ip >> 24, b = (ip >> 16) & 255, c = (ip >> 8) & 255;
    return a && a < 224 && a != 10 && a != 127 &&
           !(a == 100 && b >= 64 && b <= 127) && !(a == 169 && b == 254) &&
           !(a == 172 && b >= 16 && b <= 31) &&
           !(a == 192 && (b == 168 || b == 0 || (b == 88 && c == 99))) &&
           !(a == 198 && (b == 18 || b == 19 || (b == 51 && c == 100))) &&
           !(a == 203 && b == 0 && c == 113);
}
struct Address {
    char host[254];
    const char *path;
    bool tls;
    bool parse(const char *url) {
        tls = !strncmp(url, "https://", 8);
        if ((!tls && strncmp(url, "http://", 7)) || strlen(url) > 1024) return false;
        const char *start = url + (tls ? 8 : 7);
        path = strchr(start, '/');
        if (!path || path == start || size_t(path-start) >= sizeof(host)) return false;
        for (auto p = start; p < path; ++p) {
            char ch = *p;
            if (!(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z') &&
                !(ch >= '0' && ch <= '9') && ch != '.' && ch != '-') return false;
        }
        for (auto p = path; *p; ++p)
            if (*p <= ' ' || *p > '~' || *p == '#' || *p == '\\') return false;
        memcpy(host, start, path-start);
        host[path-start] = 0;
        return strchr(host, '.') && host[0] != '.' && path[-1] != '.';
    }
};

// LVGL checks for a 16-byte APP0 segment even when the JPEG starts with
// EXIF or a quantization table. Add only the missing JFIF header in place.
inline bool normalize(uint8_t *p, size_t &n, size_t capacity) {
    static constexpr uint8_t app[] = {255,224,0,16,'J','F','I','F',0,1,1,0,0,1,0,1,0,0};
    if (n > capacity || n < 12 || p[0] != 255 || p[1] != 216 || p[2] != 255) return false;
    if (!memcmp(p + 2, app, 9)) return true;
    if (capacity - n < sizeof app) return false;
    memmove(p + 2 + sizeof app, p + 2, n - 2);
    memcpy(p + 2, app, sizeof app);
    n += sizeof app;
    return true;
}

// Reject unsupported
// frame types, bad segment lengths and large dimensions before invoking it.
inline bool dimensions(const uint8_t *p, size_t n, unsigned &w, unsigned &h) {
    static constexpr uint8_t jfif[] = {255,216,255,224,0,16,'J','F','I','F',0};
    if (n < 32 || n > max_bytes || memcmp(p, jfif, sizeof jfif) ||
        p[n-2] != 255 || p[n-1] != 217) return false;
    bool frame = false;
    for (size_t i = 2; i + 4 <= n;) {
        if (p[i++] != 255) return false;
        unsigned type = p[i++];
        size_t len = p[i] * 256u + p[i+1];
        if (len < 2 || len > n - i) return false;
        if (type == 0xc0) {
            if (frame || len < 11 || p[i+2] != 8) return false;
            unsigned components = p[i+7];
            if ((components != 1 && components != 3) || len != 8 + 3 * components) return false;
            h = p[i+3] * 256u + p[i+4];
            w = p[i+5] * 256u + p[i+6];
            if (!w || !h || w > 240 || h > 320) return false;
            frame = true;
        } else if (type == 0xda) {
            return frame && len >= 8 && i + len + 2 < n;
        } else if (type != 0xc4 && type != 0xdb && type != 0xdd &&
                   type != 0xfe && (type < 0xe0 || type > 0xef)) return false;
        i += len;
    }
    return false;
}
}
