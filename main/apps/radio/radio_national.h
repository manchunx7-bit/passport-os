#pragma once

#include "radio_player.h"
#include "app_locale.h"
#include <cstdio>
#include <cstring>
#include <string_view>

namespace radio_national {

// Keep short descriptors in flash. Only the selected channel needs a full
// RadioStation, including its URL, in the decoder's existing snapshot.
struct Channel {
    const char *name;
    const char *description;
    unsigned id;
    uint16_t frequency;

    void load(RadioStation &out) const {
        std::snprintf(out.name, sizeof(out.name), "%s", name);
        std::snprintf(out.description, sizeof(out.description), "%s", description);
        std::snprintf(out.url, sizeof(out.url), "http://lhttp.qingting.fm/live/%u/64k.mp3", id);
        out.frequency_decihz = frequency;
    }
};

inline constexpr char kNews[] = PASSPORT_TR("全国精选 · 新闻", "全國精選 · 新聞");
inline constexpr char kMusic[] = PASSPORT_TR("全国精选 · 音乐", "全國精選 · 音樂");
inline constexpr char kTraffic[] = PASSPORT_TR("全国精选 · 交通", "全國精選 · 交通");
inline constexpr char kArts[] = PASSPORT_TR("全国精选 · 文艺", "全國精選 · 文藝");
inline constexpr char kRegional[] = PASSPORT_TR("全国精选 · 地方特色", "全國精選 · 地方特色");

// QingTing public channel IDs, grouped in tuning order. Zero uses the
// position on the dial where a single terrestrial frequency is uncertain.
inline constexpr Channel kChannels[] = {
    {"北京新闻广播", kNews, 339, 945},
    {"上海新闻广播", kNews, 270, 934},
    {"广东新闻广播", kNews, 1254, 0},
    {"四川新闻广播", kNews, 4906, 1061},
    {"陕西新闻广播", kNews, 1600, 0},
    {"云南新闻广播", kNews, 1926, 0},
    {"龙广新闻台", kNews, 4974, 0},

    {"北京音乐广播", kMusic, 332, 974},
    {"上海动感101", kMusic, 274, 1017},
    {"上海经典947", kMusic, 267, 947},
    {"江苏经典流行音乐", kMusic, 4938, 0},
    {"广东音乐之声", kMusic, 1260, 0},
    {"四川岷江音乐广播", kMusic, 1110, 0},
    {"芒果音乐台", kMusic, 4979, 893},
    {"内蒙古音乐之声", kMusic, 1886, 0},

    {"北京交通广播", kTraffic, 336, 1039},
    {"上海交通广播", kTraffic, 266, 1057},
    {"杭州交通广播", kTraffic, 1133, 918},
    {"四川交通广播", kTraffic, 4886, 1017},
    {"郑州交通广播", kTraffic, 1211, 0},
    {"长春交通之声", kTraffic, 4967, 0},
    {"乌鲁木齐交通广播", kTraffic, 1919, 974},

    {"北京文艺广播", kArts, 333, 876},
    {"济南故事广播", kArts, 1672, 0},
    {"上海戏曲广播", kArts, 269, 972},
    {"安徽戏曲广播", kArts, 1952, 0},
    {"潮州戏曲广播", kArts, 4595, 0},
    {"合肥文旅广播", kArts, 1961, 0},

    {"杭州西湖之声", kRegional, 1163, 0},
    {"湖北之声", kRegional, 1303, 0},
    {"广东珠江经济电台", kRegional, 1259, 0},
    {"广西北部湾之声", kRegional, 1757, 0},
    {"海峡之声", kRegional, 1744, 0},
    {"海南旅游广播", kRegional, 1862, 0},
    {"大连体育广播", kRegional, 1085, 0},
    {"青海交通音乐", kRegional, 5009, 0},
};
inline constexpr std::size_t kCount = sizeof(kChannels) / sizeof(kChannels[0]);

// Radio Browser lists the same live channel on multiple CDN hosts, sometimes
// with a tracking query or a different display name.
inline unsigned channel_id(std::string_view url) {
    if (url.substr(0, 7) == "http://") url.remove_prefix(7);
    else if (url.substr(0, 8) == "https://") url.remove_prefix(8);
    else return 0;
    const auto slash = url.find('/');
    const auto host = url.substr(0, slash);
    if (slash == url.npos || (host != "lhttp.qingting.fm" && host != "lhttp.qtfm.cn" &&
                              host != "lhttp-hw.qtfm.cn")) return 0;
    url.remove_prefix(slash);
    if (url.substr(0, 6) != "/live/") return 0;
    url.remove_prefix(6);
    const auto end = url.find_first_not_of("0123456789");
    if (!end || end > 9 || url[end] != '/') return 0;
    unsigned id = 0;
    for (char digit : url.substr(0, end)) id = id * 10 + (digit - '0');
    return id;
}

inline bool featured_description(const char *text) {
    for (const auto *group : {kNews, kMusic, kTraffic, kArts, kRegional})
        if (!std::strcmp(text, group)) return true;
    return false;
}

// Accessed under the station mutex. Local indices stay unchanged for voice
// selection. The extra channels cost one byte each and no extra HTTP request.
struct Lineup {
    uint8_t extra[kCount];
    std::size_t local_count;

    std::size_t build(const RadioStation *local, std::size_t count,
                      const char *remembered, std::size_t &selected) {
        local_count = count;
        selected = 0;
        for (std::size_t i = 0; i < count; ++i)
            if (remembered && !std::strcmp(remembered, local[i].name)) selected = i;
#ifndef PASSPORT_RADIO_HLS_TEST
        std::size_t total = count;
        for (std::size_t i = 0; i < kCount; ++i) {
            const auto &channel = kChannels[i];
            std::size_t j = 0;
            while (j < count && channel.id != channel_id(local[j].url) &&
                   std::strcmp(channel.name, local[j].name)) ++j;
            if (j == count) {
                j = total++;
                extra[j - count] = static_cast<uint8_t>(i);
            }
            if (remembered && !std::strcmp(remembered, channel.name)) selected = j;
        }
        return total;
#else
        return count;
#endif
    }

    void read(const RadioStation *local, std::size_t index, RadioStation &out) const {
        if (index < local_count) out = local[index];
        else kChannels[extra[index - local_count]].load(out);
    }
};
}  // namespace radio_national
