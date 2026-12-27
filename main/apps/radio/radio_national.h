#pragma once

#include "radio_player.h"
#include "app_locale.h"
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

inline constexpr char kFinance[] = PASSPORT_TR("全国精选 · 财经", "全國精選 · 財經");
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
    {"苏州新闻广播", kNews, 2808, 0},
    {"宁波新闻综合广播", kNews, 1138, 0},
    {"郑州新闻广播", kNews, 1220, 0},
    {"济南新闻广播", kNews, 1667, 0},
    {"内蒙古新闻综合广播", kNews, 1883, 0},
    {"福州新闻广播", kNews, 5025, 0},
    {"石家庄新闻广播", kNews, 1652, 0},
    {"大连新闻广播", kNews, 1089, 0},
    {"长春新闻广播", kNews, 5013, 0},
    {"江西新闻广播", kNews, 1809, 0},
    {"西安新闻广播", kNews, 1610, 0},
    {"长沙新闻广播", kNews, 4877, 0},
    {"新疆新闻广播", kNews, 1902, 0},

    {"济南音乐广播", kMusic, 1671, 0},
    {"苏州音乐广播", kMusic, 2803, 0},
    {"广西音乐台", kMusic, 4875, 0},
    {"山西音乐广播", kMusic, 4932, 0},
    {"四川城市之音", kMusic, 1111, 0},
    {"黑龙江音乐广播", kMusic, 4969, 0},
    {"江西音乐广播", kMusic, 1802, 0},
    {"唐山音乐广播", kMusic, 4871, 0},
    {"厦门音乐广播", kMusic, 1739, 0},
    {"郑州音乐广播", kMusic, 4921, 0},
    {"太原音乐广播", kMusic, 1185, 0},
    {"南京音乐广播", kMusic, 4963, 0},
    {"云南音乐广播", kMusic, 1929, 0},
    {"上海流行音乐", kMusic, 273, 0},
    {"浙江音乐调频", kMusic, 4866, 0},
    {"西安音乐广播", kMusic, 1612, 0},
    {"北京音乐广播", kMusic, 332, 974},
    {"上海动感101", kMusic, 274, 1017},
    {"上海经典947", kMusic, 267, 947},
    {"江苏经典流行音乐", kMusic, 4938, 0},
    {"广东音乐之声", kMusic, 1260, 0},
    {"四川岷江音乐广播", kMusic, 1110, 0},
    {"芒果音乐台", kMusic, 4979, 893},
    {"内蒙古音乐之声", kMusic, 1886, 0},

    {"苏州交通广播", kTraffic, 2806, 0},
    {"沈阳交通广播", kTraffic, 1101, 0},
    {"济南交通广播", kTraffic, 1669, 0},
    {"黑龙江交通广播", kTraffic, 4973, 0},
    {"广西交通台", kTraffic, 1758, 0},
    {"深圳交通频率", kTraffic, 1272, 0},
    {"福建交通广播", kTraffic, 1733, 0},
    {"安徽交通广播", kTraffic, 1949, 0},
    {"长沙交通广播", kTraffic, 3967, 0},
    {"云南交通之声", kTraffic, 1928, 0},
    {"宁夏交通广播", kTraffic, 1840, 0},
    {"北京交通广播", kTraffic, 336, 1039},
    {"上海交通广播", kTraffic, 266, 1057},
    {"杭州交通广播", kTraffic, 1133, 918},
    {"四川交通广播", kTraffic, 4886, 1017},
    {"郑州交通广播", kTraffic, 1211, 0},
    {"长春交通之声", kTraffic, 4967, 0},
    {"乌鲁木齐交通广播", kTraffic, 1919, 974},

    {"苏州儿童广播", kArts, 2807, 0},
    {"陕西青少广播", kArts, 4885, 0},
    {"成都交通文艺广播", kArts, 4891, 0},
    {"安徽老年广播", kArts, 1951, 0},
    {"黑龙江高校广播", kArts, 4976, 0},
    {"唐山小说娱乐广播", kArts, 1660, 0},
    {"北京文艺广播", kArts, 333, 876},
    {"济南故事广播", kArts, 1672, 0},
    {"上海戏曲广播", kArts, 269, 972},
    {"安徽戏曲广播", kArts, 1952, 0},
    {"潮州戏曲广播", kArts, 4595, 0},
    {"合肥文旅广播", kArts, 1961, 0},

    {"投资传媒股市广播", kFinance, 4847, 0},
    {"福建经济广播", kFinance, 1732, 0},
    {"青岛经济广播", kFinance, 1674, 0},
    {"青海经济生活广播", kFinance, 5008, 0},
    {"济南经济广播", kFinance, 1668, 0},
    {"湖北经济广播", kFinance, 1295, 0},
    {"常州经济广播", kFinance, 2794, 0},
    {"长三角之声", kFinance, 275, 0},

    {"杭州西湖之声", kRegional, 1163, 0},
    {"广东城市之声", kRegional, 469, 0},
    {"龙广都市女性台", kRegional, 4968, 0},
    {"厦门综合广播", kRegional, 1737, 0},
    {"深圳生活广播", kRegional, 1273, 0},
    {"陕西农村广播", kRegional, 1602, 0},
    {"苏州生活广播", kRegional, 2801, 0},
    {"广东南方生活广播", kRegional, 468, 0},
    {"青岛音乐体育广播", kRegional, 1677, 0},
    {"广东珠江之声", kRegional, 470, 0},
    {"乌鲁木齐维吾尔语广播", kRegional, 1923, 0},
    {"湖北之声", kRegional, 1303, 0},
    {"广东珠江经济电台", kRegional, 1259, 0},
    {"广西北部湾之声", kRegional, 1757, 0},
    {"海峡之声", kRegional, 1744, 0},
    {"海南旅游广播", kRegional, 1862, 0},
    {"大连体育广播", kRegional, 1085, 0},
    {"青海交通音乐", kRegional, 5009, 0},
};
inline constexpr std::size_t kCount = sizeof(kChannels) / sizeof(kChannels[0]);
static_assert(kCount <= UINT8_MAX);  // Lineup::extra

// What the listener picks from: built-in channels first, then the online
// directory's station names containing the keyword. Either may be absent.
struct Category { const char *name, *group, *keyword; };
inline constexpr Category kCategories[] = {
    {PASSPORT_TR("新闻", "新聞"), kNews, "新闻"},
    {PASSPORT_TR("音乐", "音樂"), kMusic, "音乐"},
    {PASSPORT_TR("交通", "交通"), kTraffic, "交通"},
    {PASSPORT_TR("文艺", "文藝"), kArts, "文艺"},
    {PASSPORT_TR("财经", "財經"), kFinance, "经济"},
    {PASSPORT_TR("地方特色", "地方特色"), kRegional, nullptr},
    {PASSPORT_TR("故事", "故事"), nullptr, "故事"},
    {PASSPORT_TR("戏曲", "戲曲"), nullptr, "戏曲"},
    {PASSPORT_TR("生活", "生活"), nullptr, "生活"},
    {PASSPORT_TR("体育", "體育"), nullptr, "体育"},
    {PASSPORT_TR("综合", "綜合"), nullptr, "综合"},
};
inline constexpr std::size_t kCategoryCount = sizeof(kCategories) / sizeof(kCategories[0]);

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
    for (const auto *group : {kNews, kMusic, kTraffic, kArts, kFinance, kRegional})
        if (!std::strcmp(text, group)) return true;
    return false;
}

// Accessed under the station mutex. Local indices stay unchanged for voice
// selection. The extra channels cost one byte each and no extra HTTP request.
struct Lineup {
    uint8_t extra[kCount];
    std::size_t local_count;
    std::size_t base_count;
    std::unique_ptr<RadioDirectoryPage> online;

    // `selected` is base_count when the remembered station is in neither list.
    // Its address beats its name: different cities reuse the same names.
    std::size_t build(const RadioStation *local, std::size_t count,
                      const RadioStation *remembered, std::size_t &selected) {
        local_count = count;
        online.reset();
        selected = SIZE_MAX;
        int best = 0;
        const auto match = [&](const char *name, const char *url, unsigned id, std::size_t index) {
            if (!remembered) return;
            const bool address = remembered->url[0] &&
                (id ? id == channel_id(remembered->url) : !std::strcmp(url, remembered->url));
            const int score = address ? 2 : remembered->name[0] && !std::strcmp(name, remembered->name);
            if (score > best) { best = score; selected = index; }
        };
        for (std::size_t i = 0; i < count; ++i) match(local[i].name, local[i].url, channel_id(local[i].url), i);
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
            match(channel.name, "", channel.id, j);
        }
        base_count = total;
#else
        base_count = count;
#endif
        if (selected == SIZE_MAX) selected = base_count;
        return base_count;
    }

    std::size_t featured_index(const RadioStation *local, std::size_t channel) const {
        if (channel >= kCount) return base_count;
        for (std::size_t i = local_count; i < base_count; ++i)
            if (extra[i - local_count] == channel) return i;
        for (std::size_t i = 0; i < local_count; ++i)
            if (channel_id(local[i].url) == kChannels[channel].id ||
                !std::strcmp(local[i].name, kChannels[channel].name)) return i;
        return base_count;
    }

    void read(const RadioStation *local, std::size_t index, RadioStation &out) const {
        if (online) out = online->rows[index];
        else if (index < local_count) out = local[index];
        else kChannels[extra[index - local_count]].load(out);
    }
};
}  // namespace radio_national
