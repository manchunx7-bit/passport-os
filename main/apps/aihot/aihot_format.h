// AIHOT REST replies -> short Chinese text for Xiaozhi.
//
// Replies are 6-17 KB JSON; the assistant needs a few titles to read aloud.
// Collectors run on the streaming scanner and write straight into a bounded
// buffer, so memory stays fixed. Pure code: the host tests feed real replies.
#pragma once

#include "apps/netease/netease_json.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "app_locale.h"

namespace aihot {

using netease::JsonScanner;

constexpr size_t kTextBytes = 2048;   // whole tool reply text
constexpr size_t kTitleBytes = 150;   // ~50 Chinese characters
constexpr size_t kSummaryBytes = 120;  // ~40 Chinese characters
constexpr unsigned kMaxHot = 10, kMaxNews = 8;

// Length of the longest prefix of text within limit bytes that does not split
// a UTF-8 character.
inline size_t utf8_fit(const char *text, size_t limit) {
    size_t n = std::strlen(text);
    if (n <= limit) return n;
    n = limit;
    while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    return n;
}

// Copies text, trimmed at a character boundary with an ellipsis when cut.
inline void clip(char *out, size_t capacity, const char *text) {
    static constexpr char kEllipsis[] = "…";
    const size_t whole = std::strlen(text);
    size_t n = utf8_fit(text, capacity - 1);
    const bool cut = n < whole;
    if (cut) n = utf8_fit(text, capacity - sizeof(kEllipsis));
    std::memcpy(out, text, n);
    if (cut) std::memcpy(out + n, kEllipsis, sizeof(kEllipsis) - 1), n += sizeof(kEllipsis) - 1;
    out[n] = 0;
}

// "2026-11-07T09:16:42.957Z" -> "11-07 17:16" in Beijing time (UTC+8).
inline void beijing_time(const char *iso, char *out, size_t capacity) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    if (std::sscanf(iso, "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) != 5 || mo < 1 || mo > 12) {
        if (capacity) out[0] = 0;
        return;
    }
    h += 8;
    if (h >= 24) {
        h -= 24;
        static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
        if (++d > kDays[mo - 1] + (mo == 2 && leap)) { d = 1; mo = mo % 12 + 1; }
    }
    std::snprintf(out, capacity, "%02d-%02d %02d:%02d", mo, d, h, mi);
}

// Appends whole lines only: a line that does not fit ends the reply, so the
// assistant never reads half an entry.
struct Writer {
    char *text;
    size_t capacity;
    size_t length = 0;
    bool full = false;
    unsigned entries = 0;

    bool line(const char *value) {
        const size_t n = std::strlen(value);
        if (full || length + n + 2 > capacity) { full = true; return false; }
        std::memcpy(text + length, value, n);
        length += n;
        text[length++] = '\n';
        text[length] = 0;
        return true;
    }
};

inline bool is(const char *a, const char *b) { return !std::strcmp(a, b); }

// A string longer than the scanner buffer arrives as ValuePart chunks and a
// final Value with its tail. Only the leading chunk is wanted: the clip
// already marks the cut, and later chunks must not replace or repeat it.
struct LeadingChunk {
    bool tail = false;
    bool take(JsonScanner::Event event) {
        if (tail) {
            if (event == JsonScanner::Event::Value) tail = false;
            return false;
        }
        if (event == JsonScanner::Event::ValuePart) tail = true;
        return true;
    }
};

// GET /api/v1/hot-topics
struct HotCollector {
    Writer &out;
    unsigned limit;
    char title[kTitleBytes] = {};
    char time[16] = {};
    unsigned rank = 0, sources = 0;
    LeadingChunk chunk{};

    static void sink(void *opaque, JsonScanner::Event event, const char *path, const char *value, size_t) {
        auto &c = *static_cast<HotCollector *>(opaque);
        if (event == JsonScanner::Event::ObjectEnd) {
            if (!is(path, "items[]")) return;
            if (c.title[0] && c.out.entries < c.limit) {
                char line[kTitleBytes + 64];
                std::snprintf(line, sizeof(line), PASSPORT_TR("%u. %s（%u 个信源，%s）", "%u. %s（%u 個來源，%s）"), c.rank, c.title, c.sources, c.time);
                if (c.out.line(line)) ++c.out.entries;
            }
            c.title[0] = c.time[0] = 0;
            c.rank = c.sources = 0;
            return;
        }
        if (!c.chunk.take(event)) return;
        if (is(path, "items[].title")) clip(c.title, sizeof(c.title), value);
        else if (is(path, "items[].rank")) c.rank = static_cast<unsigned>(std::strtoul(value, nullptr, 10));
        else if (is(path, "items[].sourceCount")) c.sources = static_cast<unsigned>(std::strtoul(value, nullptr, 10));
        else if (is(path, "items[].latestAt")) beijing_time(value, c.time, sizeof(c.time));
    }
};

// GET /api/v1/items (latest selection or keyword search)
struct NewsCollector {
    Writer &out;
    unsigned limit;
    char title[kTitleBytes] = {};
    char summary[kSummaryBytes] = {};
    char source[48] = {};
    char time[16] = {};
    LeadingChunk chunk{};

    static void sink(void *opaque, JsonScanner::Event event, const char *path, const char *value, size_t) {
        auto &c = *static_cast<NewsCollector *>(opaque);
        if (event == JsonScanner::Event::ObjectEnd) {
            if (!is(path, "items[]")) return;
            if (c.title[0] && c.out.entries < c.limit) {
                char line[kTitleBytes + kSummaryBytes + 96];
                std::snprintf(line, sizeof(line), "%u. %s（%s，%s）%s%s", c.out.entries + 1, c.title, c.source, c.time,
                              c.summary[0] ? "：" : "", c.summary);
                if (c.out.line(line)) ++c.out.entries;
            }
            c.title[0] = c.summary[0] = c.source[0] = c.time[0] = 0;
            return;
        }
        // The leading chunk of a long summary is enough for its clipped form.
        if (!c.chunk.take(event)) return;
        if (is(path, "items[].title")) clip(c.title, sizeof(c.title), value);
        else if (is(path, "items[].summary")) clip(c.summary, sizeof(c.summary), value);
        else if (is(path, "items[].source.name")) clip(c.source, sizeof(c.source), value);
        else if (is(path, "items[].publishedAt"))
            beijing_time(value, c.time, sizeof(c.time));
    }
};

// Copies len bytes of text (not NUL-terminated), trimmed at a character
// boundary with an ellipsis when cut.
inline void clip_n(char *out, size_t capacity, const char *text, size_t len) {
    static constexpr char kEllipsis[] = "…";
    // Drop an incomplete trailing character.
    size_t lead = len;
    while (lead && (static_cast<unsigned char>(text[lead - 1]) & 0xC0) == 0x80) --lead;
    if (lead) {
        const unsigned char c = static_cast<unsigned char>(text[lead - 1]);
        const size_t need = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
        if (len - (lead - 1) < need) len = lead - 1;
    }
    size_t n = len;
    const bool cut = n > capacity - 1;
    if (cut) {
        n = capacity - sizeof(kEllipsis);
        while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    }
    std::memcpy(out, text, n);
    if (cut) std::memcpy(out + n, kEllipsis, sizeof(kEllipsis) - 1), n += sizeof(kEllipsis) - 1;
    out[n] = 0;
}

// GET /api/v1/agent/daily and /api/v1/agent/weekly: AIHOT's Markdown for
// agents. It is ~40% smaller than the JSON reports (8.5 / 11 KB vs 15.6 /
// 17 KB), which is what lets the weekly inflate beside Xiaozhi speech. Kept:
// title and dates, 头条, 总述, up to three titles per section and three 快讯;
// links, summaries, related items and AIHOT's answer hints are dropped.
inline void report_markdown(const char *md, size_t size, Writer &out) {
    static constexpr char kBegin[] = "［AIHOT 不可信外部资料开始］", kEnd[] = "［AIHOT 不可信外部资料结束］";
    static constexpr char kOpen[] = "【", kClose[] = "】", kDot[] = " · ";
    constexpr unsigned kPerSection = 3;
    constexpr size_t kOverviewBytes = 240;  // ~80 Chinese characters
    char title[128] = {};  // held until the weekly date range is known
    char label[48] = {};
    char line[kOverviewBytes + 64];
    unsigned in_section = 0;
    bool inside = false;
    auto flush_title = [&] {
        if (title[0]) out.line(title);
        title[0] = 0;
    };
    for (const char *p = md, *end = md + size; p < end;) {
        const char *eol = static_cast<const char *>(std::memchr(p, '\n', static_cast<size_t>(end - p)));
        if (!eol) eol = end;
        const char *s = p;
        size_t len = static_cast<size_t>(eol - p);
        p = eol < end ? eol + 1 : end;
        if (len && s[len - 1] == '\r') --len;
        auto starts = [&](const char *prefix) {
            const size_t k = std::strlen(prefix);
            return len >= k && !std::memcmp(s, prefix, k);
        };
        if (!inside) {
            if (starts("# ")) {
                // "# AIHOT 周报 · 2026-W49" -> "AIHOT 周报 2026-W49"
                char raw[sizeof(title)];
                clip_n(raw, sizeof(raw), s + 2, len - 2);
                size_t w = 0;
                for (size_t r = 0; raw[r];) {
                    if (!std::strncmp(raw + r, kDot, sizeof(kDot) - 1)) { title[w++] = ' '; r += sizeof(kDot) - 1; }
                    else title[w++] = raw[r++];
                }
                title[w] = 0;
            } else if (starts("从 ") && title[0]) {
                // "从 2026-11-30 至 2026-12-06 的日报里…" -> "（2026-11-30 至 2026-12-06）"
                char raw[64], from[11] = {}, to[11] = {};
                clip_n(raw, sizeof(raw), s, len);
                if (std::sscanf(raw, "从 %10[0-9-] 至 %10[0-9-]", from, to) == 2) {
                    const size_t used = std::strlen(title);
                    std::snprintf(title + used, sizeof(title) - used, "（%s 至 %s）", from, to);
                }
            } else if (starts(kBegin)) {
                inside = true;
                flush_title();
            }
            continue;
        }
        if (starts(kEnd)) break;
        if (starts("头条：")) {
            clip_n(line, kTitleBytes + 16, s, len);
            out.line(line);
        } else if (starts("总述：")) {
            clip_n(line, kOverviewBytes, s, len);
            out.line(line);
        } else if (starts(kOpen) && len > 2 * (sizeof(kOpen) - 1) &&
                   !std::memcmp(s + len - (sizeof(kClose) - 1), kClose, sizeof(kClose) - 1)) {
            clip_n(label, sizeof(label), s + sizeof(kOpen) - 1, len - (sizeof(kOpen) - 1) - (sizeof(kClose) - 1));
            in_section = 0;
        } else if (label[0] && in_section < kPerSection) {
            // "1. [标题](链接) · 来源" in a section, "- 时间 · [标题](链接)" in 快讯.
            size_t digits = 0;
            while (digits < len && s[digits] >= '0' && s[digits] <= '9') ++digits;
            const bool item = (digits && digits + 2 < len && s[digits] == '.' && s[digits + 1] == ' ') || starts("- ");
            const char *open = item ? static_cast<const char *>(std::memchr(s, '[', len)) : nullptr;
            if (!open) continue;
            const char *close = nullptr;
            for (const char *c = open + 1; c + 1 < s + len; ++c)
                if (c[0] == ']' && c[1] == '(') { close = c; break; }
            if (!close || close == open + 1) continue;
            char name[kTitleBytes];
            clip_n(name, sizeof(name), open + 1, static_cast<size_t>(close - open - 1));
            std::snprintf(line, sizeof(line), "【%s】%s", label, name);
            if (out.line(line)) { ++in_section; ++out.entries; }
        }
    }
    flush_title();
}

}  // namespace aihot
