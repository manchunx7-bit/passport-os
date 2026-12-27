#include "apps/radio/radio_hls.h"
#include <cassert>
#include <string>
#include <vector>
#include <cstdio>
using namespace radio_hls;
void feed(Playlist &p, const std::string &s, const char *base = "https://radio.test/live/index.m3u8?token=x") {
    size_t pos = 0;
    while (pos < s.size()) {
        auto end = s.find('\n', pos);
        if (end == std::string::npos) end = s.size();
        std::string line = s.substr(pos, end - pos);
        p.line(line.data(), base); pos = end + 1;
    }
}
int main() {
    Playlist p; p.reset(0, true);
    feed(p, "#EXTM3U\r\n#EXT-X-TARGETDURATION:10\n#EXT-X-MEDIA-SEQUENCE:100\n#EXTINF:10,\nseg.aac?x=1\n#EXTINF:10,\n/next.ts\n");
    assert(p.complete() && p.count == 2 && p.target == 10);
    assert(p.segments[0].sequence == 100);
    assert(!std::strcmp(p.segments[0].url, "https://radio.test/live/seg.aac?x=1"));
    assert(!std::strcmp(p.segments[1].url, "https://radio.test/next.ts"));
    std::string window = "#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:100\n";
    for (int i = 0; i < 20; ++i) window += "#EXTINF:6,\n" + std::to_string(i) + ".ts\n";
    p.reset(0, true); feed(p, window);
    assert(p.complete() && p.count == 6 && p.segments[0].sequence == 114);
    feed(p, "#EXT-X-ENDLIST\n"); assert(!p.complete()); // never silently truncate VOD
    p.reset(103, false); feed(p, window);
    assert(p.count == 6 && p.segments[0].sequence == 103 && p.segments[5].sequence == 108);
    p.reset(120, false); feed(p, window); assert(p.complete() && !p.count);
    p.reset(0, true);
    feed(p, "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=32000,CODECS=\"avc1.42,mp4a.40.2\"\nvideo.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS=\"mp4a.40.2\"\nhigh.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.2\"\n//cdn.test/low.m3u8\n");
    assert(p.complete() && !std::strcmp(p.variant, "https://cdn.test/low.m3u8"));
    for (const auto &tag : {"#EXT-X-KEY:METHOD=AES-128,URI=\"key\"", "#EXT-X-MAP:URI=\"init.mp4\"", "#EXT-X-BYTERANGE:100@0", "#EXT-X-GAP", "#EXT-X-MEDIA-SEQUENCE:-1", "#EXT-X-TARGETDURATION:0"}) {
        p.reset(0, true); feed(p, std::string("#EXTM3U\n") + tag + "\n#EXTINF:6,\na.ts\n"); assert(!p.complete());
    }
    p.reset(0, true); feed(p, "<html>error</html>"); assert(!p.complete());
    p.reset(0, true); feed(p, "#EXTM3U\n#EXTINF:6,\n"); assert(!p.complete());
    p.reset(0, true); feed(p, "#EXTM3U\n#EXTINF:6,\n" + std::string(900, 'x') + "\n"); assert(!p.complete());
    p.reset(0, true); feed(p, "#EXTM3U\n#EXT-X-KEY:METHOD=NONE\n#EXT-X-DISCONTINUITY\n#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n#EXT-X-ENDLIST\n");
    assert(p.complete() && p.ended && p.segments[0].discontinuity && !p.segments[1].discontinuity);
    const char *cnr = "#EXTM3U\n#EXT-X-STREAM-INF:PROGRAM-ID=1, BANDWIDTH=226000\nmedia.m3u8\n";
    p.reset(0,true); feed(p,cnr); assert(!p.complete());
    p.reset(0,true); feed(p,cnr,"http://satellitepull.cnr.cn/live/wxzgzs/playlist.m3u8"); assert(p.complete());
    char url[100];
    assert(resolve("http://radio.test", "a.ts", url, sizeof(url)) && !strcmp(url, "http://radio.test/a.ts"));
    assert(!resolve("http://radio.test/a", "ftp://invalid/b", url, sizeof(url)));
    // QingTing direct MP3 -> HLS rewrite, and its real playlist shape (scheme-relative segments, titles).
    char q[96];
    assert(qingting_hls("http://lhttp.qtfm.cn/live/1262/64k.mp3", q, sizeof q) &&
           !std::strcmp(q, "http://ls.qingting.fm/live/1262.m3u8?bitrate=64"));
    assert(qingting_hls("https://lhttp.qingting.fm/live/20500149/64k.mp3", q, sizeof q) &&
           !std::strcmp(q, "http://ls.qingting.fm/live/20500149.m3u8?bitrate=64"));
    assert(!qingting_hls("http://lhttp.qtfm.cn/live/1262/24k.mp3", q, sizeof q));
    assert(!qingting_hls("http://lhttp.qtfm.cn/live/x1/64k.mp3", q, sizeof q));
    assert(!qingting_hls("http://lhttp.qtfm.cn.evil.test/live/1/64k.mp3", q, sizeof q));
    assert(!qingting_hls("http://satellitepull.cnr.cn/live/wxzgzs/playlist.m3u8", q, sizeof q));
    assert(!qingting_hls("http://lhttp.qtfm.cn/live/1262/64k.mp3", q, 20));
    assert(qingting_hls("http://lhttp.qtfm.cn/live/5022079/64k.mp3", q, sizeof q, true) &&
           !std::strcmp(q, "http://ls.qingting.fm/live/5022079/64k.m3u8"));
    // AAC list, then the TS list, then the MP3; a reconnect starts where the channel was found.
    {
        const std::string aac = "http://ls.qingting.fm/live/7.m3u8?bitrate=64", ts = "http://ls.qingting.fm/live/7/64k.m3u8",
                          mp3 = "http://lhttp.qtfm.cn/live/7/64k.mp3", other = "http://lhttp.qtfm.cn/live/8/64k.mp3";
        std::vector<std::string> tried;
        std::string works = ts;
        bool missing = true;
        QingtingRoute route;
        const auto open = [&](const char *address) { tried.push_back(address); return address == works; };
        const auto gone = [&] { return missing; };
        assert(open_station(mp3.c_str(), route, open, gone) && (tried == std::vector<std::string>{aac, ts}));
        tried.clear();
        assert(open_station(mp3.c_str(), route, open, gone) && (tried == std::vector<std::string>{ts}));
        tried.clear();
        works = mp3;
        assert(open_station(mp3.c_str(), route, open, gone) && (tried == std::vector<std::string>{ts, mp3}));
        tried.clear();
        works = "http://ls.qingting.fm/live/8.m3u8?bitrate=64";
        assert(open_station(other.c_str(), route, open, gone) && tried.size() == 1);
        tried.clear();
        works.clear();
        missing = false;  // a timeout says nothing about the address
        route = {};
        assert(!open_station(mp3.c_str(), route, open, gone) && (tried == std::vector<std::string>{aac}) && !route.step);
        tried.clear();
        assert(!open_station("http://radio.test/a", route, open, gone) && tried.size() == 1);
    }
    p.reset(0, true);
    feed(p, "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-ALLOW-CACHE:YES\n#EXT-X-MEDIA-SEQUENCE:11357129\n#EXT-X-TARGETDURATION:8\n"
            "#EXTINF:7.04, no desc\n//ls-hw-ot.qtfm.cn/live/1262/64k/20261207/20/1610-107-1588238.aac\n"
            "#EXTINF:7.04, no desc\n//ls-hw-ot.qtfm.cn/live/1262/64k/20261207/20/1617-226-1588239.aac\n",
         "http://ls.qingting.fm/live/1262.m3u8?bitrate=64");
    assert(p.complete() && p.count == 2 && p.target == 8 && p.segments[0].sequence == 11357129);
    assert(!std::strcmp(p.segments[0].url, "http://ls-hw-ot.qtfm.cn/live/1262/64k/20261207/20/1610-107-1588238.aac"));
    puts("HLS playlist: live windows, sequence, variants, relative URLs, bounded inputs, unsupported formats PASS");
}
