#pragma once
#include "netease_api.h"
#include "netease_json.h"
#include "netease_lyrics.h"
#include "qq_catalog.h"
#include "qq_scan.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace qq_direct {
using netease::Cancelled;
using qq_catalog::Kind;
using qq_catalog::Page;
using Event = netease::JsonScanner::Event;

inline bool identifier(const char *s, size_t limit, bool numeric = false) {
    const size_t n = std::strlen(s);
    return n && n <= limit &&
           std::strspn(s, numeric ? "0123456789"
                                  : "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") == n;
}
inline void text(char *dst, size_t cap, const char *src) {
    size_t n = std::min(std::strlen(src), cap - 1);
    while (n && (static_cast<unsigned char>(src[n]) & 0xc0) == 0x80)
        --n;
    std::memcpy(dst, src, n);
    dst[n] = 0;
}
inline bool append(char *dst, size_t cap, const char *s, size_t n) {
    const size_t len = std::strlen(dst);
    if (len + n >= cap || std::strlen(s) != n)
        return false;
    std::memcpy(dst + len, s, n + 1);
    return true;
}

// Keep only the requested ten rows, even for unpaged feeds and very large playlists.
struct Response {
    Kind kind = Kind::Hot;
    Page *page = nullptr;
    unsigned skip = 0, total = 0;
    int code = -1, result = -1;
    qq_catalog::Item row{};
    char media[33]{}, path[768]{};
    unsigned interval = 0;  // song detail: seconds
    bool overflow = false;
    // Song detail may carry req_1 GetPlayLyricInfo: base64 LRC, decoded as it streams in.
    netease::Lyrics *lyrics = nullptr;
    int lyric_code = -1;
    uint32_t bits = 0;
    uint8_t bit_count = 0, lyric_mode = 0;  // 0 unknown, 1 base64, 2 plain LRC
    void lyric_chunk(const char *v, size_t n) {
        if (!lyric_mode && n)
            lyric_mode = v[0] == '[' ? 2 : 1;
        if (lyric_mode == 2) {
            lyrics->feed(v, n);
            return;
        }
        char out[192];
        size_t k = 0;
        for (size_t i = 0; i < n; ++i) {
            const char c = v[i];
            int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26
                  : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
            if (d < 0)
                continue;
            bits = (bits << 6 | unsigned(d)) & 0xfff;
            bit_count += 6;
            if (bit_count >= 8) {
                bit_count -= 8;
                out[k++] = char(bits >> bit_count & 0xff);
                if (k == sizeof out) {
                    lyrics->feed(out, k);
                    k = 0;
                }
            }
        }
        if (k)
            lyrics->feed(out, k);
    }
    const char *root() const {
        switch (kind) {
        case Kind::Hot:
        case Kind::Pop:
            return "songInfoList[]";
        case Kind::Playlists:
            return "v_playlist[]";
        case Kind::Collected:
            return "v_list[]";
        case Kind::Featured:
            return "List[].Playlist.basic";
        case Kind::Guess:
            return "tracks[]";
        default:
            return "songlist[]";
        }
    }
    void finish() {
        if (row.id[0] && row.title[0]) {
            if (skip)
                --skip;
            else if (page->count < qq_catalog::kPageSize)
                page->items[page->count++] = row;
            else
                page->more = true;
        }
        row = {};
    }
    static void field(void *ctx, Event event, const char *p, const char *v, size_t n) {
        auto &r = *static_cast<Response *>(ctx);
        if (r.kind == Kind::Search && r.page) {  // smartbox_new.fcg: {"code":0,"data":{"song":{"itemlist":[...]}}}
            if (!std::strcmp(p, "code")) {
                r.code = std::atoi(v);
                return;
            }
            constexpr char rows[] = "data.song.itemlist[]";
            if (std::strncmp(p, rows, sizeof(rows) - 1))
                return;
            p += sizeof(rows) - 1;
            if (event == Event::ObjectEnd) {
                if (!*p)
                    r.finish();
                return;
            }
            if (!std::strcmp(p, ".mid") && identifier(v, 32))
                text(r.row.id, sizeof r.row.id, v);
            if (!std::strcmp(p, ".name"))
                text(r.row.title, sizeof r.row.title, v);
            if (!std::strcmp(p, ".singer"))
                text(r.row.artist, sizeof r.row.artist, v);
            return;
        }
        if (r.lyrics && event != Event::ObjectEnd) {
            if (!std::strcmp(p, "req_1.code"))
                r.lyric_code = std::atoi(v);
            else if (!std::strcmp(p, "req_1.data.lyric"))
                r.lyric_chunk(v, n);
        }
        if (!std::strcmp(p, "req_0.code")) {
            r.code = std::atoi(v);
            return;
        }
        constexpr char prefix[] = "req_0.data.";
        if (std::strncmp(p, prefix, sizeof(prefix) - 1))
            return;
        p += sizeof(prefix) - 1;
        if (!r.page) {
            if (!std::strcmp(p, "track_info.file.media_mid") && identifier(v, 32))
                text(r.media, sizeof r.media, v);
            if (!std::strcmp(p, "track_info.interval"))
                r.interval = unsigned(std::min(86400, std::max(0, std::atoi(v))));
            if (!std::strcmp(p, "midurlinfo[].result"))
                r.result = std::atoi(v);
            if (!std::strcmp(p, "midurlinfo[].purl") && !append(r.path, sizeof r.path, v, n))
                r.overflow = true;
            return;
        }
        if (!std::strcmp(p, "total_song_num") || !std::strcmp(p, "data.totalNum") || !std::strcmp(p, "total"))
            r.total = std::strtoul(v, nullptr, 10);
        if (!std::strcmp(p, "HasMore") || !std::strcmp(p, "hasmore"))
            r.page->more |= !std::strcmp(v, "1") || !std::strcmp(v, "true");
        const char *base = r.root();
        const size_t len = std::strlen(base);
        if (std::strncmp(p, base, len))
            return;
        p += len;
        if (event == Event::ObjectEnd) {
            if (!*p)
                r.finish();
            return;
        }
        auto &item = r.row;
        if (qq_catalog::lists_playlists(r.kind)) {
            if ((!std::strcmp(p, ".tid") || !std::strcmp(p, ".dissid") || !std::strcmp(p, ".id")) &&
                identifier(v, 20, true) && std::strcmp(v, "0"))
                text(item.id, sizeof item.id, v);
            if (!std::strcmp(p, ".title") || !std::strcmp(p, ".dissname") || !std::strcmp(p, ".name") ||
                !std::strcmp(p, ".dirName"))
                text(item.title, sizeof item.title, v);
        } else {
            if (!std::strcmp(p, ".mid") && identifier(v, 32))
                text(item.id, sizeof item.id, v);
            if ((!std::strcmp(p, ".title") && *v) || (!std::strcmp(p, ".name") && !item.title[0]))
                text(item.title, sizeof item.title, v);
            if (!std::strcmp(p, ".interval"))
                item.duration = std::min(86400, std::max(0, std::atoi(v)));
            if (!std::strcmp(p, ".singer[].name") && !item.artist[0])
                text(item.artist, sizeof item.artist, v);
        }
    }
    bool playback_url(char *out, size_t capacity) const {
        if (code || result || overflow || !path[0] || path[0] == '/' || std::strstr(path, "://"))
            return false;
        for (auto p = path; *p; ++p)
            if (*p <= 32 || *p >= 127 || *p == '\\')
                return false;
        const int n = std::snprintf(out, capacity, "https://aqqmusic.tc.qq.com/%s", path);
        return n > 0 && size_t(n) < capacity;
    }
};

bool signed_in();
bool logout();
using Update = void (*)(const char *link, const qq_scan::Image *image, bool scanned);
const char *login(bool mobile_qq, Cancelled cancel, Update update);
const char *fetch(Kind kind, const char *id, unsigned page, Page &out, Cancelled cancel);
// Lyrics, when given, ride on the song detail request; they are left empty if unavailable.
// duration (optional) receives the song length in seconds, 0 if unknown.
const char *resolve(const char *mid, char *url, size_t size, netease::Lyrics *lyrics, Cancelled cancel,
                    unsigned *duration = nullptr);
// Percent-encodes UTF-8 for a query string; false if it does not fit.
inline bool url_encode(char *out, size_t cap, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (; *s; ++s) {
        const unsigned char c = static_cast<unsigned char>(*s);
        const bool plain = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           c == '-' || c == '_' || c == '.' || c == '~';
        if (n + (plain ? 1 : 3) >= cap)
            return false;
        if (plain) {
            out[n++] = char(c);
        } else {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15];
        }
    }
    out[n] = 0;
    return true;
}
} // namespace qq_direct
