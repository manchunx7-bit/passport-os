#pragma once
#include "radio_player.h"
#include "app_locale.h"

inline constexpr RadioStation kChinaVoice{"中国之声", PASSPORT_TR("央广 · 新闻综合", "央廣 · 新聞綜合"), "http://satellitepull.cnr.cn/live/wxzgzs/playlist.m3u8", 0};

// Shared presets: one catalog failure must not leave the radio with one station.
inline constexpr RadioStation kRadioPresets[] = {
#ifdef PASSPORT_RADIO_HLS_TEST
    {"经济之声", PASSPORT_TR("HLS测试 · TS/AAC", "HLS測試 · TS/AAC"), "http://ngcdn002.cnr.cn/live/jjzs/index.m3u8", 0},
    {"华语金曲", PASSPORT_TR("HLS测试 · AAC分片", "HLS測試 · AAC分片"), "http://ls.qingting.fm/live/3412131.m3u8?bitrate=64", 0},
    {"凤凰资讯", PASSPORT_TR("HLS测试 · TS/AAC", "HLS測試 · TS/AAC"), "http://playtv-live.ifeng.com/live/06OLEEWQKN4_audio.m3u8", 0},
    {"SomaFM", PASSPORT_TR("美国 · MP3测试", "美國 · MP3測試"), "https://ice6.somafm.com/groovesalad-128-mp3", 0},
    {"MANGORADIO", PASSPORT_TR("德国 · MP3测试", "德國 · MP3測試"), "https://mangoradio.stream.laut.fm/mangoradio", 0},
    kChinaVoice,
#else
    kChinaVoice,
    {"怀旧音乐", PASSPORT_TR("推荐电台 · 经典老歌", "推薦電台 · 經典老歌"), "http://lhttp.qingting.fm/live/4804/64k.mp3", 0},
    {"清晨音乐", PASSPORT_TR("推荐电台 · 轻松旋律", "推薦電台 · 輕鬆旋律"), "http://lhttp.qingting.fm/live/4915/64k.mp3", 0},
    {"两广之声", PASSPORT_TR("推荐电台 · 粤语音乐", "推薦電台 · 粵語音樂"), "http://lhttp.qingting.fm/live/20500149/64k.mp3", 0},
    {"羊城交通", PASSPORT_TR("推荐电台 · 城市资讯", "推薦電台 · 城市資訊"), "http://lhttp.qingting.fm/live/1262/64k.mp3", 0},
    {"第一财经", PASSPORT_TR("推荐电台 · 财经资讯", "推薦電台 · 財經資訊"), "http://lhttp.qingting.fm/live/276/64k.mp3", 0},
#endif
};
