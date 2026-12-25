#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <memory>
#include <utility>

namespace podcast {

enum class WifiAction { None, Catalog, Episodes, Play };
struct WaitingForWifi {
    WifiAction action = WifiAction::None;
    unsigned page = 1;
    uint32_t episode = 0;
};

constexpr unsigned kPageSize = 3;
struct Program { uint32_t id; const char *title; };
inline constexpr Program kPrograms[] = {
    {51076156, "声动早咖啡"}, {5574153, "日谈公园"},
    {35417311, "BBC 随身英语"}, {82749641, "TED 演讲精选"},
};
struct Episode {
    uint32_t id;
    uint32_t duration;
    bool paid;
    char title[112];
    std::unique_ptr<char[]> url;
    std::unique_ptr<char[]> backup_url;
    uint32_t created;  // publish time in Unix seconds, 0 when unknown
    bool playable() const { return !paid && (url || backup_url); }
};
// The publisher's list order ("isRecordDesc"); Unknown when a reply lacks it.
enum class PageOrder : uint8_t { Unknown, NewestFirst, OldestFirst };
struct Page {
    unsigned count;
    unsigned total;
    PageOrder order;
    Episode episodes[kPageSize];
};

// A refreshed page may be reordered while the listener is on the player screen.
inline bool select_refreshed_episode(Page &current, unsigned &selected, Page &fresh, uint32_t id) {
    if (selected >= current.count || current.episodes[selected].id != id) return false;
    for (unsigned i = 0; i < fresh.count; ++i) {
        if (fresh.episodes[i].id != id) continue;
        current = std::move(fresh);
        selected = i;
        return true;
    }
    return false;
}

bool fetch_page(uint32_t album, unsigned page, const std::atomic<bool> &cancel, Page &result);
// Book* channels feed the standalone 听书 app; Classics merges two searches.
enum class Discovery : uint8_t { Hot, Recommended, Business, Story, Crosstalk, Search,
                                 BookHot, BookMystery, BookHistory, BookClassics };
constexpr unsigned kDiscoveryLimit = 8;
constexpr unsigned kDiscoveryPages = 12;  // page cycle of the daily channels
struct Listing {
    uint32_t id;
    uint32_t plays;
    uint32_t tracks;
    char title[96];
};
struct ProgramList {
    unsigned count;
    Listing items[kDiscoveryLimit];
    unsigned found;  // the search's total hits (numFound), 0 when unknown
};

bool discover(Discovery source, const char *query, const std::atomic<bool> &cancel, ProgramList &result);
// The page a channel opens with on this Beijing date, out of `pages`.
unsigned daily_start_page(Discovery source, std::time_t now, unsigned pages = kDiscoveryPages);
const char *recommended_theme_name();
// Returns count when no title matches. Exact matches take precedence.
unsigned match_program(const ProgramList &list, const char *query);
// Spoken book titles rarely match decorated album names exactly: exact first,
// otherwise the most played title containing the query. Count when none.
unsigned match_book(const ProgramList &list, const char *query);
bool audio_url(const char *input, char *output, std::size_t capacity);

} // namespace podcast
