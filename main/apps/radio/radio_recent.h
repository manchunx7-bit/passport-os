#pragma once
#include "radio_hls.h"
#include "radio_national.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

// Stations as stored in the 24 KiB NVS partition: a version byte, then per
// station its frequency and three NUL-terminated strings. A QingTing address
// is kept as "q<id>", which is most of them.
namespace radio_recent {
inline constexpr std::size_t kBytes = 900;     // all eight typical stations; long ones push out the oldest
inline constexpr std::size_t kOneBytes = 424;  // any single station
inline constexpr uint8_t kVersion = 1;
static_assert(kOneBytes >= 1 + 2 + sizeof(RadioStation::name) + sizeof(RadioStation::description) +
                               sizeof(RadioStation::url));

inline bool same(const RadioStation &a, const RadioStation &b) {
    const unsigned id = radio_national::channel_id(a.url);
    return id ? id == radio_national::channel_id(b.url) : !std::strcmp(a.url, b.url);
}

// Appends one station and returns its size, or 0 when it does not fit.
inline std::size_t pack(const RadioStation &station, uint8_t *out, std::size_t capacity) {
    char address[sizeof(RadioStation::url)], hls[64];
    const unsigned id = radio_national::channel_id(station.url);
    if (id && radio_hls::qingting_hls(station.url, hls, sizeof(hls)))
        std::snprintf(address, sizeof(address), "q%u", id);
    else std::snprintf(address, sizeof(address), "%s", station.url);
    const std::size_t name = std::strlen(station.name) + 1, text = std::strlen(station.description) + 1,
                      url = std::strlen(address) + 1, total = 2 + name + text + url;
    if (name < 2 || url < 2 || total > capacity) return 0;
    out[0] = static_cast<uint8_t>(station.frequency_decihz);
    out[1] = static_cast<uint8_t>(station.frequency_decihz >> 8);
    std::memcpy(out + 2, station.name, name);
    std::memcpy(out + 2 + name, station.description, text);
    std::memcpy(out + 2 + name + text, address, url);
    return total;
}

inline std::size_t pack(const RadioDirectoryPage &page, uint8_t *out, std::size_t capacity) {
    std::size_t used = 0;
    out[used++] = kVersion;
    for (std::size_t i = 0; i < page.count; ++i) {
        const std::size_t size = pack(page.rows[i], out + used, capacity - used);
        if (!size) break;
        used += size;
    }
    return used;
}

// Reads at most `limit` stations and stops at the first damaged one.
inline std::size_t unpack(const uint8_t *data, std::size_t bytes, RadioStation *out, std::size_t limit) {
    if (!bytes || data[0] != kVersion) return 0;
    std::size_t at = 1, count = 0;
    const auto text = [&](char *target, std::size_t capacity) {
        const void *end = std::memchr(data + at, 0, bytes - at);
        const std::size_t size = end ? static_cast<const uint8_t *>(end) - (data + at) + 1 : 0;
        if (!size || size > capacity) return false;
        std::memcpy(target, data + at, size);
        at += size;
        return true;
    };
    while (count < limit && at + 2 < bytes) {
        RadioStation station{};
        station.frequency_decihz = static_cast<uint16_t>(data[at] | data[at + 1] << 8);
        at += 2;
        if (!text(station.name, sizeof(station.name)) || !text(station.description, sizeof(station.description)) ||
            !text(station.url, sizeof(station.url)) || !station.name[0]) break;
        if (station.url[0] == 'q') {
            const unsigned long id = std::strtoul(station.url + 1, nullptr, 10);
            if (!id) break;
            std::snprintf(station.url, sizeof(station.url), "http://lhttp.qingting.fm/live/%lu/64k.mp3", id);
        } else if (!radio_hls::starts(station.url, "http://") && !radio_hls::starts(station.url, "https://")) break;
        out[count++] = station;
    }
    return count;
}

inline void insert_first(RadioDirectoryPage &page, const RadioStation &station) {
    std::size_t at = 0;
    while (at < page.count && !same(page.rows[at], station)) ++at;
    if (at == page.count && page.count < RadioDirectoryPage::kSize) ++page.count;
    for (at = at < page.count ? at : page.count - 1; at; --at) page.rows[at] = page.rows[at - 1];
    page.rows[0] = station;
}
}  // namespace radio_recent
