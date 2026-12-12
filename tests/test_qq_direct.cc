#include "apps/netease/qq_direct.h"
#include <cassert>
#include <string>
using namespace qq_direct;
static bool parse(Response &r, const std::string &data) {
    netease::JsonScanner s(Response::field,&r);
    for (char c : data) if (!s.feed(&c,1)) return false;
    return s.complete();
}
int main() {
    Page p{};
    Response r;
    r.page=&p;
    assert(parse(r,R"({"req_0":{"code":0,"data":{"data":{"totalNum":32},"songInfoList":[{"mid":"ab12","id":123,"title":"a","interval":88,"singer":[{"name":"b"}]}]}}})"));
    assert(p.count==1 && r.total==32 && !strcmp(p.items[0].id,"ab12") && !strcmp(p.items[0].artist,"b"));
    p={}; r.kind=Kind::Playlists;r.skip=1;
    assert(parse(r,R"({"req_0":{"code":0,"data":{"v_playlist":[{"tid":1,"title":"old"},{"tid":12345678901234567,"title":"abc"}]}}})"));
    assert(p.count==1 && !strcmp(p.items[0].id,"12345678901234567"));
    p={};r.kind=Kind::Featured;
    assert(parse(r,R"({"req_0":{"data":{"List":[{"Playlist":{"basic":{"tid":123,"title":"ok"}}}],"HasMore":true}}})"));
    assert(p.count==1 && p.more);
    p={};r.kind=Kind::NewSongs;
    std::string data=R"({"req_0":{"data":{"songlist":[)";
    for(int i=0;i<11;i++) data+=(i?",":"")+std::string(R"({"mid":"ABC","title":"test"})");
    assert(parse(r,data+"]}}}") && p.count==10 && p.more);
    Response url;
    std::string path="M500xyz.mp3?key="+std::string(350,'a');
    assert(parse(url,R"({"req_0":{"code":0,"data":{"midurlinfo":[{"result":0,"purl":")"+path+R"("}]}}})"));
    char out[1024];
    assert(url.playback_url(out,sizeof out) && out=="https://aqqmusic.tc.qq.com/"+path);
    assert(!url.playback_url(out,32));
    for(auto bad:{"https://example.org", "//example.org", "bad\r\n", "a b"}) {
        strcpy(url.path,bad); assert(!url.playback_url(out,sizeof out));
    }
    Response malformed;
    assert(!parse(malformed,"{\"req_0\":"));
    assert(!identifier("x1",12,true) && !identifier("bad&id",32));
    // GetPlayLyricInfo: base64 LRC, long enough to arrive as several ValuePart chunks.
    std::string lrc="[ti:t]\n[00:01.00]第一句\n";
    for(int i=2;i<60;i++) lrc+="[00:"+std::string(i<10?"0":"")+std::to_string(i)+".50]line "+std::to_string(i)+"\n";
    lrc+="[01:00.00]last";
    std::string plain;  // the same LRC as a JSON string
    for(char c:lrc) plain+=c=='\n'?std::string("\\n"):std::string(1,c);
    static const char b64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string enc;
    for(size_t i=0;i<lrc.size();i+=3){
        unsigned v=(unsigned char)lrc[i]<<16|(i+1<lrc.size()?(unsigned char)lrc[i+1]<<8:0)|(i+2<lrc.size()?(unsigned char)lrc[i+2]:0);
        enc+=b64[v>>18&63];enc+=b64[v>>12&63];
        enc+=i+1<lrc.size()?b64[v>>6&63]:'=';enc+=i+2<lrc.size()?b64[v&63]:'=';
    }
    alignas(4) static uint8_t pool[4096];
    netease::Lyrics lyrics(pool,sizeof pool);
    char line[netease::Lyrics::kLineBytes+1];
    for(const std::string &value:{enc,plain}){
        Response lr; lr.lyrics=&lyrics; lyrics.clear();
        assert(parse(lr,R"({"req_0":{"code":0,"data":{"track_info":{"file":{"media_mid":"m1"}}}},)"
                        R"("req_1":{"code":0,"data":{"songID":1,"lyric":")"+value+R"(","trans":""}}})"));
        lyrics.finish();
        assert(lr.code==0 && lr.lyric_code==0 && !strcmp(lr.media,"m1") && lyrics.count()==60);
        lyrics.text(0,line,sizeof line); assert(!strcmp(line,"第一句"));
        lyrics.text(size_t(lyrics.line_at(60500)),line,sizeof line); assert(!strcmp(line,"last"));
    }
    puts("QQ direct: streaming, paging, IDs, CDN URL, base64 lyric checks PASS");
}
