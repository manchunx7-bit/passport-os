#pragma once

#include <cstddef>
#include <cstdint>

namespace qq_catalog {

constexpr size_t kPageSize = 10;
// Search (voice only): the id is the query; one page of the best matches.
enum class Kind { Hot, Pop, Favorites, Playlists, Playlist, NewSongs, Featured, Guess, Collected, PublicPlaylist, Search };

inline bool lists_playlists(Kind kind) {
    return kind == Kind::Playlists || kind == Kind::Featured || kind == Kind::Collected;
}

struct Item {
    char id[33];
    char title[64];
    char artist[44];
    uint32_t duration;  // seconds
};

struct Page {
    Item items[kPageSize];
    uint8_t count;
    bool more;
};

}  // namespace qq_catalog
