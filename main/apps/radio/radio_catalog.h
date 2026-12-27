#pragma once

#include "radio_player.h"

#include <cstddef>

struct RadioLocation {
    char country_code[4];
    char region[48];
    char city[48];
    char search_city[48];
};

using RadioCatalogCancelled = bool (*)();

enum class RadioFilter { Region, Genre };
struct RadioQuery {
    RadioFilter filter = RadioFilter::Region;
    std::size_t option = 0;
    std::size_t page = 0;    // shown to the listener
    std::size_t offset = 0;  // directory rows before this page
};
std::size_t radio_filter_count(RadioFilter filter);
const char *radio_filter_name(RadioFilter filter, std::size_t index);
// Index into the Region filter, or its count when the place is not known.
std::size_t radio_region_index(const char *region, const char *city);
// Most listened first. Built-in channels are left out of a genre that already
// lists them. A successful page may contain zero playable rows. Never pad it with presets.
bool radio_catalog_page(const RadioQuery &query, RadioDirectoryPage &out,
                        RadioCatalogCancelled cancelled = nullptr);

// Locates the radio from its public network address and loads playable MP3
// stations for the detected city. If the directory has no city result, it
// automatically falls back to the surrounding region/province.
std::size_t radio_catalog_discover(RadioStation *stations, std::size_t capacity,
                                   RadioLocation *location,
                                   RadioCatalogCancelled cancelled = nullptr);

// True for a Chinese city or province name (Chinese or pinyin, optional 市/县)
// the directory search understands; used to validate voice requests.
bool radio_catalog_known_place(const char *name);

// True when a station name contains the spoken station query. Known national
// station aliases are handled here so voice selection and catalog search agree.
bool radio_catalog_station_matches(const char *station_name, const char *query);

// Searches playable Chinese stations by station name without requiring a city.
// Curated presets are returned before the public directory results.
std::size_t radio_catalog_search_station(const char *query, RadioStation *stations,
                                         std::size_t capacity, RadioLocation *location,
                                         RadioCatalogCancelled cancelled = nullptr);

// Loads the most popular playable stations for a user-selected Chinese city.
// This skips IP geolocation and is used by the on-device city selector.
std::size_t radio_catalog_discover_city(const char *city, RadioStation *stations,
                                        std::size_t capacity,
                                        RadioLocation *location);

// Preferred profile location skips IP geolocation; empty city uses IP instead.
// Sparse local results are topped up with province results and curated presets.
// Voice requests may pass station keywords (including "" for any local station):
// stop directory lookups once that station is found, then add presets locally.
std::size_t radio_catalog_discover_location(const RadioLocation &preferred,
                                           RadioStation *stations, std::size_t capacity,
                                           RadioLocation *location,
                                           RadioCatalogCancelled cancelled = nullptr,
                                           const char *voice_station = nullptr);
