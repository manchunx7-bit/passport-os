#pragma once

#include "apps/netease/netease_api.h"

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

struct Login {
    char state[16];
    char url[176];
};
bool login(bool start, Login &out, char *error, size_t error_size, netease::Cancelled cancelled);

// Pages start at one. Song lists take a playlist ID, new releases take a region ID.
bool fetch(Kind kind, const char *id, unsigned page, Page &out,
           char *error, size_t error_size, netease::Cancelled cancelled);
bool resolve(const char *mid, char *url, size_t url_size, char *error, size_t error_size,
             netease::Cancelled cancelled);

}  // namespace qq_catalog
