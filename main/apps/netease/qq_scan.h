#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace qq_scan {

// ptqrshow?s=1 returns one pixel per module, including a small white border.
struct Image {
    static constexpr int kMax = 45;
    uint8_t side;
    uint8_t rows[kMax * (1 + (kMax + 7) / 8)];

    int stride() const { return 1 + (side + 7) / 8; }
    bool dark(int x, int y) const {
        return !(rows[y * stride() + 1 + x / 8] & (128 >> (x % 8)));
    }
    // LVGL I1, index 0 white, index 1 black. Keep an integer scale and quiet zone.
    void paint(uint8_t *pixels, int pitch, int width) const {
        const int scale = width / (side + 4);
        const int pad = (width - side * scale) / 2;
        memset(pixels, 0, pitch * width);
        for (int y = 0; y < side * scale; ++y)
            for (int x = 0; x < side * scale; ++x)
                if (dark(x / scale, y / scale))
                    pixels[(pad + y) * pitch + (pad + x) / 8] |= 128 >> ((pad + x) % 8);
    }
};

inline uint32_t be32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

// Only accept the small non-interlaced 1-bit grayscale PNG sent by QQ.
template<class Inflate>
bool decode(const uint8_t *png, size_t n, Image &out, Inflate inflate) {
    out = {};
    if (n < 57 || memcmp(png, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16) ||
        memcmp(png + 24, "\1\0\0\0\0", 5))
        return false;
    const auto side = be32(png + 16);
    if (side < 21 || side > Image::kMax || be32(png + 20) != side)
        return false;
    const uint8_t *data = nullptr;
    size_t size = 0;
    for (size_t i = 33; i <= n - 12;) {
        const size_t len = be32(png + i);
        if (len > n - i - 12)
            return false;
        if (!memcmp(png + i + 4, "IDAT", 4)) {
            if (data || !len) return false;
            data = png + i + 8;
            size = len;
        } else if (!memcmp(png + i + 4, "IEND", 4)) {
            if (len || i != n - 12 || !data) return false;
            const int stride = 1 + (side + 7) / 8;
            if (!inflate(data, size, out.rows, side * stride)) return false;
            for (unsigned y = 0; y < side; ++y)
                if (out.rows[y * stride]) return false;
            out.side = side;
            return true;
        }
        i += len + 12;
    }
    return false;
}

inline unsigned hash33(const char *value, unsigned seed = 0) {
    for (; *value; ++value) seed = seed * 33 + static_cast<unsigned char>(*value);
    return seed & 0x7fffffff;
}

inline int status(const char *body) {
    if (strncmp(body, "ptuiCB('", 8)) return -1;
    const char *s = body + 8;
    const size_t n = strspn(s, "0123456789");
    if (!n || n > 3 || strncmp(s + n, "',", 2)) return -1;
    int result = 0;
    for (size_t i = 0; i < n; ++i) result = result * 10 + s[i] - '0';
    return result;
}

// Parse only the expected values. Never follow a URL supplied by the callback.
template<size_t N>
bool param(const char *s, const char *name, char (&out)[N], bool numeric = false) {
    const size_t k = strlen(name);
    while (*s) {
        const size_t n = strcspn(s, "&#'");
        if (n > k && !strncmp(s, name, k) && s[k] == '=') {
            const size_t len = n - k - 1;
            const char *v = s + k + 1;
            const char *allowed = numeric ? "0123456789" :
                "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-";
            if (!len || len >= N || strspn(v, allowed) != len) return false;
            memcpy(out, v, len);
            out[len] = 0;
            return true;
        }
        if (s[n] != '&') break;
        s += n + 1;
    }
    return false;
}

// Preserve QQ's ticket, service options and encoding, but pin the HTTPS origin.
template<size_t N>
bool confirmation(const char *body, char (&url)[N]) {
    constexpr char endpoint[] = "https://ssl.ptlogin2.graph.qq.com/check_sig?";
    if (status(body) != 0) return false;
    const char *start = strstr(body, "','");
    if (!start || !(start = strstr(start + 3, "','"))) return false;
    start += 3;
    const char *end = strchr(start, '\'');
    if (!end || strncmp(start, endpoint, sizeof endpoint - 1)) return false;
    const size_t n = end - start;
    if (n >= N) return false;
    for (auto p = start; p != end; ++p)
        if (*p <= 32 || *p >= 127 || *p == '\\' || *p == '#') return false;
    memcpy(url, start, n);
    url[n] = 0;
    return true;
}

struct Headers {
    char sig[193]{}, skey[193]{}, cookies[1280]{}, state[33]{}, code[129]{};
    enum class Callback { Missing, Other, Login, Graph, Music, Error, Invalid, Mismatch, Ready };
    Callback callback = Callback::Missing;
    bool saw_code = false, saw_state = false;
    bool cookie(const char *s, bool create) {
        if (create && strncmp(s, "qrsig=", 6)) return true;
        const size_t n = strcspn(s, ";");
        if (create) {
            if (n <= 6 || n - 6 >= sizeof sig || strcspn(s, " \t\r\n,") < n) return false;
            snprintf(sig, sizeof sig, "%.*s", int(n - 6), s + 6);
            return true;
        }
        // Only cookies scoped for graph.qq.com are available to the authorization POST.
        bool scoped = false, deleted = false;
        for (auto a = s+n; *a;) {
            ++a;
            a += strspn(a, " \t");
            const size_t len = strcspn(a, ";");
            if (!strncasecmp(a, "Domain=", 7)) {
                const char *d = a + 7;
                if (*d == '.') ++d;
                const size_t k = a+len-d;
                scoped = (k == 6 && !strncasecmp(d, "qq.com", k)) ||
                         (k == 12 && !strncasecmp(d, "graph.qq.com", k));
            } else if (!strncasecmp(a, "Path=", 5)) {
                constexpr char path[] = "/oauth2.0/authorize";
                size_t size = len - 5;
                if (!size || size >= sizeof path || strncmp(a+5, path, size) ||
                    (path[size] && path[size] != '/' && path[size-1] != '/')) return true;
            } else if (len == 9 && !strncasecmp(a, "Max-Age=0", 9)) deleted = true;
            a += len;
        }
        if (!scoped) return true;
        const size_t name = strcspn(s, "=");
        if (!name || name >= n || strcspn(s, " \t\r\n,") < n) return false;
        // Keep the effective value and use that same value for the form token.
        for (char *item = cookies; *item;) {
            char *next = strstr(item, "; ");
            if (!strncmp(item, s, name + 1)) {
                if (next) memmove(item, next+2, strlen(next+2)+1);
                else if (item != cookies) item[-2] = 0;
                else cookies[0] = 0;
                break;
            }
            if (!next) break;
            item = next + 2;
        }
        if (deleted || n == name + 1) {
            if (!strncmp(s, "p_skey=", 7)) skey[0] = 0;
            return true;
        }
        if (!strncmp(s, "p_skey=", 7)) {
            if (n - 7 >= sizeof skey) return false;
            snprintf(skey, sizeof skey, "%.*s", int(n - 7), s + 7);
        }
        const size_t used = strlen(cookies);
        if (used + n + 2 >= sizeof cookies) return false;
        snprintf(cookies + used, sizeof cookies - used, "%s%.*s", used ? "; " : "", int(n), s);
        return true;
    }
    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    template<size_t N>
    static bool field(const char *s, size_t len, char (&out)[N]) {
        size_t j = 0;
        for (size_t i = 0; i < len; ++i) {
            char c = s[i];
            if (c == '%') {
                if (i + 2 >= len || hex(s[i+1]) < 0 || hex(s[i+2]) < 0) return false;
                c = char(hex(s[i+1]) * 16 + hex(s[i+2]));
                i += 2;
            }
            if (j >= N-1 || !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                (c >= 'A' && c <= 'Z') || c == '_' || c == '-')) return false;
            out[j++] = c;
        }
        out[j] = 0;
        return j != 0;
    }
    Callback parse_redirect(const char *url) {
        constexpr char target[] = "https://y.qq.com/portal/wx_redirect.html";
        const char *p = url + strcspn(url, "?#");
        if (size_t(p - url) != sizeof target - 1 || strncmp(url, target, sizeof target - 1)) {
            if (!strncmp(url, "https://graph.qq.com/", 21))
                return strstr(url, "/oauth2.0/show") ? Callback::Login : Callback::Graph;
            if (!strncmp(url, "https://y.qq.com/", 17)) return Callback::Music;
            return Callback::Other;
        }
        char returned[sizeof state]{};
        while (*p) {
            ++p;
            const size_t n = strcspn(p, "&#");
            if (!strncmp(p, "code=", 5)) {
                if (saw_code || !field(p + 5, n - 5, code)) return Callback::Invalid;
                saw_code = true;
            } else if (!strncmp(p, "state=", 6)) {
                if (saw_state || !field(p + 6, n - 6, returned)) return Callback::Invalid;
                saw_state = true;
            } else if (!strncmp(p, "error=", 6) || !strncmp(p, "error_code=", 11)) {
                return Callback::Error;
            }
            p += n;
        }
        if (!saw_state || strcmp(returned, state)) return Callback::Mismatch;
        return saw_code ? Callback::Ready : Callback::Invalid;
    }
    bool redirect(const char *url) {
        saw_code = saw_state = false;
        callback = parse_redirect(url);
        if (callback != Callback::Ready) code[0] = 0;
        return callback == Callback::Ready;
    }
};
} // namespace qq_scan
