#include "apps/netease/qq_direct.h"
#include <cassert>
#include <string>
using namespace qq_direct;
static void test_login() {
    using namespace qq_scan;
    assert(status("ptuiCB('66','0','','0','...')") == 66);
    assert(status("ptuiCB('67','0',") == 67);
    assert(status("ptuiCB('65','0',") == 65);
    assert(status("ptuiCB('68','0',") == 68);
    assert(status("ptuiCB('0','0',") == 0);
    char link[1280];
    std::string prefix = "https://ssl.ptlogin2.graph.qq.com/check_sig?";
    std::string target = prefix + "uin=123&service=ptqrlogin&ptsigx=" + std::string(520,'X') +
                         "&s_url=https%3A%2F%2Fgraph.qq.com%2Foauth2.0%2Flogin_jump";
    std::string cb = "ptuiCB('0','0','" + target + "','0','test');";
    assert(confirmation(cb.c_str(), link) && link == target);
    char small[512];
    assert(!confirmation(cb.c_str(), small));
    assert(!confirmation("ptuiCB('0','0','https://ssl.ptlogin2.graph.qq.com.invalid/check_sig?uin=1','')",link));
    assert(!confirmation("ptuiCB('0','0','https://ssl.ptlogin2.graph.qq.com/check_sig?uin=x\r\nHost: a','')",link));
    assert(!confirmation("ptuiCB('66','0','https://ssl.ptlogin2.graph.qq.com/check_sig?uin=x','')",link));
    assert(status("ptuiCB('','0',") < 0 && status("ptuiCB('0x','0',") < 0);
    assert(hash33("abc") == 108966 && hash33("abc", 5381) == 193485963);
    Headers h;
    assert(h.cookie("qrsig=A-*b_; Secure; HttpOnly", true) && !strcmp(h.sig, "A-*b_"));
    assert(!h.cookie("qrsig=x\r\ny", true));
    assert(!h.cookie(("qrsig=" + std::string(200, 'a')).c_str(), true));
    assert(h.cookie("p_uin=o123; domain=graph.qq.com", false));
    assert(h.cookie("unused=value, value; HttpOnly", false));
    assert(h.cookie(("extra=" + std::string(900,'x')).c_str(), false));
    assert(h.cookie("p_skey=; Max-Age=0", false));
    assert(h.cookie("p_skey=xyz; Domain=.graph.qq.com; HttpOnly", false) && !strcmp(h.skey, "xyz"));
    assert(!strcmp(h.cookies, "p_uin=o123; p_skey=xyz"));
    assert(h.cookie("extra=1; Domain=.qq.com; Path=/; Secure", false));
    assert(h.cookie("extra=2; Domain=QQ.COM; Path=/oauth2.0", false));
    assert(h.cookie("unrelated=1; Domain=qq.com.evil", false));
    assert(h.cookie("unrelated=1; Domain=qq.com; Path=/other", false));
    assert(!strcmp(h.cookies, "p_uin=o123; p_skey=xyz; extra=2"));
    assert(h.cookie("extra=; Domain=.qq.com; Max-Age=0", false));
    assert(!strcmp(h.cookies, "p_uin=o123; p_skey=xyz"));
    assert(h.cookie("p_skey=; Domain=.qq.com; Max-Age=0", false));
    assert(h.cookie("p_uin=; Domain=.qq.com; Max-Age=0", false));
    assert(h.cookie("p_skey=other; Domain=qq.com", false));
    assert(!strcmp(h.cookies, "p_uin=o123; p_skey=xyz") && !strcmp(h.skey, "xyz"));
    assert(h.cookie("p_skey=new; DOMAIN = .Graph.QQ.com  ; Path = / ; Secure", false));
    assert(!strcmp(h.cookies, "p_uin=o123; p_skey=new") && !strcmp(h.skey, "new"));
    assert(h.cookie("p_skey=; Domain=graph.qq.com; Path=/", false));
    assert(!h.skey[0] && !strcmp(h.cookies, "p_uin=o123"));
    strcpy(h.state, "random");
    assert(!h.redirect("https://example.com/?state=random&code=ok"));
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?state=bad&code=ok"));
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?state=random&code=bad%0A"));
    assert(h.redirect("https://y.qq.com/portal/wx_redirect.html?login_type=1&surl=https://y.qq.com/&code=test&state=random#"));
    assert(!strcmp(h.code, "test"));
    assert(h.redirect("https://y.qq.com/portal/wx_redirect.html?login_type=1#code=abc%5F123&state=%72andom"));
    assert(!strcmp(h.code, "abc_123"));
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?code=abc&state=random&code=abc"));
    assert(!h.code[0]);
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?code=%&state=random"));
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?code=good&state=bad"));
    assert(h.callback == Headers::Callback::Mismatch && !h.code[0]);
    assert(!h.redirect("https://graph.qq.com/oauth2.0/show?state=random"));
    assert(h.callback == Headers::Callback::Login);
    assert(!h.redirect("https://y.qq.com/portal/wx_redirect.html?error=denied&state=random"));
    assert(h.callback == Headers::Callback::Error);
    char uid[21], sig[193];
    const char *query = "pttype=1&uin=123456&ptsigx=test123&ptlang=2052";
    assert(param(query, "uin", uid, true) && !strcmp(uid, "123456"));
    assert(param(query, "ptsigx", sig) && !strcmp(sig, "test123"));
    assert(!param("uin=2b", "uin", uid, true));
    assert(!param("notuin=123", "uin", uid, true));
    uint8_t png[58]{};
    memcpy(png, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16);
    png[19] = png[23] = 37;
    png[24] = png[36] = 1;
    memcpy(png + 37, "IDAT", 4);
    memcpy(png + 50, "IEND", 4);
    Image image{};
    auto inflate = [](const uint8_t *, size_t len, uint8_t *rows, size_t size) {
        assert(size == 222 && len == 1);
        for (int i = 0; i < 37; ++i) memset(rows + 6*i + 1, 255, 5);
        rows[2 * 6 + 1] = 0xdf;
        return true;
    };
    assert(decode(png, sizeof png, image, inflate) && image.side == 37 && image.dark(2, 2));
    uint8_t canvas[136 * 20];
    image.paint(canvas, 20, 136);
    for (int y = 0; y < 136; ++y)
        for (int x = 0; x < 160; ++x)
            assert(bool(canvas[y * 20 + x/8] & (128 >> (x%8))) == (x>=18 && x<21 && y>=18 && y<21));
    for (size_t n = 0; n < sizeof png; ++n) assert(!decode(png, n, image, inflate));
    png[36] = 255;
    assert(!decode(png, sizeof png, image, inflate));
    png[19] = png[23] = 46;
    png[36] = 1;
    assert(!decode(png, sizeof png, image, inflate));
}
static bool parse(Response &r, const std::string &data) {
    netease::JsonScanner s(Response::field,&r);
    for (char c : data) if (!s.feed(&c,1)) return false;
    return s.complete();
}
int main() {
    test_login();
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
