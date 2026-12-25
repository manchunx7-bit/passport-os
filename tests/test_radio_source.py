"""Exercise production HTTP/HLS transport against deterministic network fixtures."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = {
    'esp_http_client.h': r'''
#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int;
constexpr int ESP_OK=0,HTTP_EVENT_ON_HEADER=1,ESP_ERR_HTTP_EAGAIN=0x7007;
struct Http;
using esp_http_client_handle_t=Http*;
struct esp_http_client_event_t {int event_id;void* user_data;char* header_key;char* header_value;};
struct esp_http_client_config_t {const char* url;int timeout_ms,buffer_size,buffer_size_tx;const char* user_agent;int(*crt_bundle_attach)(void*);int(*event_handler)(esp_http_client_event_t*);void* user_data;bool keep_alive_enable;};
Http* esp_http_client_init(const esp_http_client_config_t*);
int esp_http_client_open(Http*,int);
int esp_http_client_fetch_headers(Http*);
int esp_http_client_get_status_code(Http*);
int esp_http_client_set_redirection(Http*);
void esp_http_client_set_header(Http*,const char*,const char*);
void esp_http_client_close(Http*);
void esp_http_client_cleanup(Http*);
int esp_http_client_get_url(Http*,char*,size_t);
int esp_http_client_read(Http*,char*,size_t);
bool esp_http_client_is_complete_data_received(Http*);
int esp_http_client_set_timeout_ms(Http*,int);
''',
    'simple_dec/esp_audio_simple_dec.h': '#pragma once\nenum esp_audio_simple_dec_type_t {ESP_AUDIO_SIMPLE_DEC_TYPE_MP3,ESP_AUDIO_SIMPLE_DEC_TYPE_AAC,ESP_AUDIO_SIMPLE_DEC_TYPE_TS};\n',
    'esp_crt_bundle.h': '#pragma once\ninline int esp_crt_bundle_attach(void*) {return 0;}\n',
    'esp_log.h': '#pragma once\n#include <cstdio>\n#define ESP_LOGW(tag,...) do {(void)tag; printf(__VA_ARGS__); puts("");} while(0)\n#define ESP_LOGI ESP_LOGW\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
    'freertos/FreeRTOS.h': '#pragma once\n#define pdMS_TO_TICKS(x) (x)\n',
    'freertos/task.h': '#pragma once\nvoid vTaskDelay(unsigned);\n',
}
TEST = r'''
#include "apps/radio/radio_source.h"
#include "apps/podcast/podcast_catalog.h"
#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <algorithm>
struct Response {
    std::string body, mime = "application/vnd.apple.mpegurl", redirect;
    int status = 200;
    bool truncated = false, slice_range = false, fail_open = false;
    unsigned stall_once_after = 0;
    size_t early_eof_at = SIZE_MAX, read_error_at = SIZE_MAX;
    std::string content_range;
    bool sparse_prefix = false;
};
struct Http {esp_http_client_config_t cfg;std::string url, range;Response response;size_t offset=0;size_t delivered=0;};
static std::map<std::string,std::vector<Response>> responses;
static std::map<std::string,unsigned> requests;
static unsigned live=0,peak=0,waits=0;
static int64_t clock_us=0;
static bool cancelled=false,cancel_wait=false,cancel_on_stall=false;
static unsigned stall_slices=0,slice_ms=0;
static std::string received_range;
Http* esp_http_client_init(const esp_http_client_config_t*c){auto*p=new Http; p->cfg=*c;p->url=c->url;++live;peak=std::max(peak,live);return p;}
int esp_http_client_open(Http*p,int){auto i=responses.find(p->url);if(i==responses.end())return -1;auto n=requests[p->url]++;p->response=i->second[std::min<size_t>(n,i->second.size()-1)];if(p->response.fail_open)return -1;p->offset=0;p->delivered=0;if(p->range.rfind("bytes=",0)==0 && p->response.slice_range){size_t start=std::strtoul(p->range.c_str()+6,nullptr,10);p->offset=std::min(start,p->response.body.size());p->response.status=206;}return 0;}
int esp_http_client_fetch_headers(Http* p) {
    const size_t length = p->response.body.size() - p->offset;
    auto header = [&](std::string key, std::string value) {
        esp_http_client_event_t event{HTTP_EVENT_ON_HEADER, p->cfg.user_data, key.data(), value.data()};
        if (p->cfg.event_handler) p->cfg.event_handler(&event);
    };
    header("Content-Type", p->response.mime);
    header("Content-Length", std::to_string(length));
    if (!p->response.content_range.empty()) {
        header("Content-Range", p->response.content_range);
    } else if (p->response.slice_range && p->response.status == 206 && length > 0) {
        const auto total = p->response.body.size();
        header("Content-Range", "bytes " + std::to_string(p->offset) + "-" +
            std::to_string(total - 1) + "/" + std::to_string(total));
    }
    return int(length);
}
int esp_http_client_get_status_code(Http*p){return p->response.status;}
int esp_http_client_set_redirection(Http*p){p->url=p->response.redirect;return 0;}
void esp_http_client_set_header(Http*p,const char* key,const char* value){if(!strcmp(key,"Range")){received_range=value;p->range=value;}}
void esp_http_client_close(Http*){}
void esp_http_client_cleanup(Http*p){assert(live);--live;delete p;}
int esp_http_client_get_url(Http*p,char*out,size_t size){if(p->url.size()>=size)return -1;strcpy(out,p->url.substr(0,p->url.find('?')).c_str());return 0;}
int esp_http_client_set_timeout_ms(Http*,int ms){slice_ms=ms;return 0;}
int esp_http_client_read(Http* p, char* out, size_t size) {
    const auto& response = p->response;
    if (response.stall_once_after && p->delivered >= response.stall_once_after) {
        clock_us += int64_t(slice_ms) * 1000;
        return -ESP_ERR_HTTP_EAGAIN;
    }
    if (stall_slices && p->offset) {
        --stall_slices;
        clock_us += int64_t(slice_ms) * 1000;
        if (cancel_on_stall) cancelled = true;
        return -ESP_ERR_HTTP_EAGAIN;
    }
    if (p->offset >= response.read_error_at) return -1;
    const size_t end = std::min({response.body.size(), response.early_eof_at, response.read_error_at});
    if (p->offset >= end) return 0;
    const size_t n = std::min({size, end - p->offset, response.sparse_prefix ? size_t(1) : size_t(73)});
    if (response.sparse_prefix) clock_us += 3000000;
    memcpy(out, response.body.data() + p->offset, n);
    p->offset += n;
    p->delivered += n;
    return int(n);
}
bool esp_http_client_is_complete_data_received(Http*p){return p->offset==p->response.body.size()&&!p->response.truncated;}
int64_t esp_timer_get_time(){return clock_us;}
void vTaskDelay(unsigned ms){clock_us+=ms*1000;++waits;if(cancel_wait)cancelled=true;}
bool stop(void*){return cancelled;}
std::string adts(char payload){std::string s(1000,payload);s[0]=char(0xff);s[1]=char(0xf1);return s;}
void reset(){assert(!live);received_range.clear();responses.clear();requests.clear();clock_us=0;waits=0;cancelled=cancel_wait=cancel_on_stall=false;stall_slices=slice_ms=0;}
std::string drain(RadioSource&s){std::string out;uint8_t data[127];for(unsigned i=0;i<1000;++i){int n=s.read(data,sizeof(data));if(n<=0)return out;out.append((char*)data,n);}assert(false);return {};}
void test_episode_recovery() {
    const char* url = "http://r/episode.mp3";
    std::string audio(3603, ' ');
    for (size_t i = 0; i < audio.size(); ++i) audio[i] = char('!' + i % 89);
    audio.replace(0, 3, "ID3");
    Response normal{audio, "audio/mpeg"};
    normal.slice_range = true;
    Response truncated = normal;
    truncated.early_eof_at = 856;
    Response reset_socket = normal;
    reset_socket.read_error_at = 1501;
    Response stalled = normal;
    stalled.stall_once_after = 820;

    reset();
    responses[url] = {normal};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        assert(drain(source) == audio && source.complete() && requests[url] == 1);
    }
    for (const Response& interruption : {truncated, reset_socket, stalled}) {
        reset();
        responses[url] = {interruption, normal};
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        assert(drain(source) == audio && source.complete() && requests[url] == 2);
    }
    reset();
    Response unavailable = normal;
    unavailable.fail_open = true;
    responses[url] = {truncated, unavailable, normal};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        assert(drain(source) == audio && source.complete() && requests[url] == 3);
    }

    // A bookmark can land in MP3 frame payload. All subsequent Range offsets
    // must still be absolute, including bytes already fetched for sniffing.
    reset();
    Response bookmark = truncated;
    bookmark.mime = "application/octet-stream";
    responses[url] = {bookmark, reset_socket, normal};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url, 173) && source.type() == ESP_AUDIO_SIMPLE_DEC_TYPE_MP3);
        assert(drain(source) == audio.substr(173) && source.complete());
        assert(requests[url] == 3 && received_range == "bytes=1501-");
    }

    Response ignored = normal;
    ignored.slice_range = false;
    Response wrong_start = normal;
    wrong_start.content_range = "bytes 857-3602/3603";
    Response changed_file = normal;
    changed_file.body.push_back('x');
    for (const Response& invalid : {ignored, wrong_start, changed_file}) {
        reset();
        responses[url] = {truncated, invalid};
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        assert(drain(source) == audio.substr(0, 856) && !source.complete());
        assert(requests[url] >= 2 && requests[url] < 10);
    }

    // A new decoder must see exactly the requested byte even on a full 200.
    reset();
    responses[url] = {ignored};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url, 856) && source.status() == 200);
        uint8_t scratch[53];
        assert(source.resume_episode(856, scratch, sizeof(scratch)));
        assert(drain(source) == audio.substr(856) && source.complete() && requests[url] == 1);
    }
    for (bool cancel : {false, true}) {
        reset();
        responses[url] = {ignored};
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url, 856));
        cancelled = cancel;
        uint8_t scratch[53];
        assert(!source.resume_episode(cancel ? 856 : 8000, scratch, sizeof(scratch)));
    }
    reset();
    responses[url] = {normal};
    {
        RadioSource source(stop, nullptr);
        uint8_t scratch[53];
        assert(source.open_episode(url, 856) && source.resume_episode(856, scratch, sizeof(scratch)));
        assert(drain(source) == audio.substr(856));
    }
    reset();
    responses[url] = {truncated};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        assert(drain(source) == audio.substr(0, 856) && !source.complete());
        assert(requests[url] == 3);
    }
    // Three drops in one long episode, each after >64 KiB of healthy delivery:
    // the budget refills, so the episode completes (the old lifetime cap of
    // two reconnects ended it at the third drop).
    reset();
    {
        std::string longer(240000, ' ');
        for (size_t i = 0; i < longer.size(); ++i) longer[i] = char('!' + i % 89);
        longer.replace(0, 3, "ID3");
        Response part{longer, "audio/mpeg"};
        part.slice_range = true;
        Response a = part, b = part, c = part;
        a.early_eof_at = 66000; b.early_eof_at = 132000; c.early_eof_at = 198000;
        responses[url] = {a, b, c, part};
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        std::string out; uint8_t data[127];
        for (unsigned i = 0; i < 10000; ++i) {int n = source.read(data, sizeof(data)); if (n <= 0) break; out.append((char*)data, n);}
        assert(out == longer && source.complete() && requests[url] == 4);
    }
    reset();
    responses[url] = {normal};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url));
        stall_slices = 1;
        cancel_on_stall = true;
        const std::string received = drain(source);
        assert(!received.empty() && received.size() < audio.size() && cancelled);
        assert(!source.complete() && requests[url] == 1);
    }
    puts("Finite MP3 transport: full response, stalls, EOF, socket resets, bookmarks, rejected ranges, retry limit and cancellation PASS");
}
Response partial(const std::string& body, size_t first, size_t last, const char* mime) {
    Response result{body.substr(first, last - first + 1), mime};
    result.status = 206;
    result.content_range = "bytes " + std::to_string(first) + "-" + std::to_string(last) +
        "/" + std::to_string(body.size());
    return result;
}
void test_range_continuation() {
    const char* url = "http://r/ranges.mp3";
    const char* list = "http://r/ranges.m3u8";
    const char* seg = "http://r/s.aac";
    const Response playlist{"#EXTM3U\n#EXTINF:4,\ns.aac\n#EXT-X-ENDLIST\n"};
    std::string audio(4500, 'x');
    for (size_t i = 0; i < audio.size(); ++i) audio[i] = char('!' + i % 89);
    audio.replace(0, 3, "ID3");
    reset();
    size_t bookmark = 173;
    for (size_t first = bookmark; first < audio.size(); first += 400) {
        responses[url].push_back(partial(audio, first, std::min(first + 399, audio.size() - 1),
                                         "application/octet-stream"));
    }
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url, bookmark) && source.status() == 206);
        assert(source.episode_total() == audio.size() && drain(source) == audio.substr(bookmark));
        assert(source.complete() && requests[url] == responses[url].size());
    }
    // The sniff can restart from zero if its first few bytes have never
    // reached the decoder and this server only serves the full object.
    reset();
    Response start{audio, "audio/mpeg"};
    start.read_error_at = 2;
    responses[url] = {start, {audio, "audio/mpeg"}};
    {
        RadioSource source(stop, nullptr);
        assert(source.open_episode(url) && source.status() == 200 && drain(source) == audio);
        assert(source.complete() && requests[url] == 2);
    }

    audio[0] = char(0xff); audio[1] = char(0xf1);
    Response first{audio, "audio/aac"};
    first.early_eof_at = 856;
    Response transient{audio, "audio/aac"};
    transient.fail_open = true;
    reset();
    responses[list] = {playlist};
    responses[seg] = {first, transient};
    for (size_t i = 856; i < audio.size(); i += 700) {
        responses[seg].push_back(partial(audio, i, std::min(i + 699, audio.size() - 1), "audio/aac"));
    }
    {
        RadioSource source(stop, nullptr);
        assert(source.open(list) && drain(source) == audio && source.complete());
        assert(requests[seg] == responses[seg].size());
    }
    for (const Response& invalid : {partial(audio, 0, audio.size() - 1, "audio/aac"),
                                    partial(audio + "x", 856, audio.size(), "audio/aac")}) {
        reset();
        responses[list] = {playlist};
        responses[seg] = {first, invalid};
        RadioSource source(stop, nullptr);
        assert(source.open(list) && drain(source) == audio.substr(0, 856) && !source.complete());
        assert(requests[seg] == 2);
    }
    reset();
    responses[list] = {playlist};
    responses[seg] = {partial(audio, 1, audio.size() - 1, "audio/aac")};
    {
        RadioSource source(stop, nullptr);
        assert(!source.open(list));
    }
    reset();
    responses[list] = {playlist};
    responses[seg] = {first, transient};
    {
        RadioSource source(stop, nullptr);
        assert(source.open(list) && drain(source) == audio.substr(0, 856) && !source.complete());
        assert(requests[seg] == 3);
    }
    reset();
    responses[list] = {playlist};
    responses[seg] = {first};
    {
        RadioSource source(stop, nullptr);
        assert(source.open(list));
        stall_slices = 1;
        cancel_on_stall = true;
        const auto received = drain(source);
        assert(cancelled && !source.complete() && received == audio.substr(0, received.size()));
        assert(received.size() < audio.size() && requests[seg] == 1);
    }
    puts("Media ranges: capped 206 chains, offsets, resource sizes, retry budget and prefix recovery PASS");
}
int main(){
 test_episode_recovery();
 test_range_continuation();
 reset();
 {
    Response sparse{"ID3sample","audio/mpeg"}; sparse.sparse_prefix=true;
    responses["http://r/sparse.mp3"]={sparse};
    RadioSource s(stop,nullptr);
    assert(!s.open_episode("http://r/sparse.mp3") && clock_us==6000000);
 }
 // A stale live manifest polls twice per target duration and a reconnect
 // skips the last complete segment, even when the CDN rotates its token.
 reset();
 {
    const char *url = "http://r/stale.m3u8";
    const std::string head = "#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:10\n#EXT-X-TARGETDURATION:3\n";
    const std::string a = head + "#EXTINF:3,\na.aac?token=A\n";
    const std::string rotated = head + "#EXTINF:3,\na.aac?token=B\n";
    responses[url] = {{a}};
    responses["http://r/a.aac?token=A"] = {{adts('a'), "audio/aac"}};
    RadioSource::LiveCursor cursor{};
    {
        RadioSource s(stop,nullptr); s.set_live_cursor(&cursor);
        assert(s.open(url) && drain(s)==adts('a') && !s.complete());
        assert(clock_us==12000000 && requests[url]<=10 && cursor.next==11);
    }
    requests[url]=0;
    responses[url]={{rotated},{rotated+"#EXTINF:3,\nb.aac\n#EXT-X-ENDLIST\n"}};
    responses["http://r/b.aac"] = {{adts('b'), "audio/aac"}};
    {
        RadioSource s(stop,nullptr); s.set_live_cursor(&cursor);
        assert(s.open(url) && drain(s)==adts('b') && s.complete());
        assert(requests["http://r/a.aac?token=B"]==0);
    }
    responses[url]={{rotated}};
    cancel_wait=true;
    {
        RadioSource s(stop,nullptr); s.set_live_cursor(&cursor);
        const auto previous=clock_us;
        assert(!s.open(url) && cancelled && clock_us-previous==100000);
    }
    puts("Stale live HLS: bounded polling, no duplicate after reconnect, fresh segment plays PASS");
 }
 reset();responses["http://r/mp3"]={{std::string("\xff\xfb")+std::string(2000,'m'),"audio/mpeg"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/mp3")&&s.type()==ESP_AUDIO_SIMPLE_DEC_TYPE_MP3);assert(drain(s)==responses["http://r/mp3"][0].body&&s.complete());}
 // Live MP3 stall: short read slices keep waiting, a station change leaves within one slice,
 // and only a full stall budget of silence is reported as a broken stream.
 reset();responses["http://r/live.mp3"]={{std::string("ÿû")+std::string(3000,'m'),"audio/mpeg"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/live.mp3"));uint8_t d[127];
  std::string body;while(body.size()<600){int n=s.read(d,sizeof d);assert(n>0);body.append((char*)d,n);}
  assert(slice_ms==RadioSource::kReadSliceMs);   // body reads past the sniffed prefix use short slices
  stall_slices=5;int n=s.read(d,sizeof d);assert(n>0&&stall_slices==0);   // 2.5 s gap then data: no error
  stall_slices=100;const int64_t t0=clock_us;n=s.read(d,sizeof d);
  assert(n==-ESP_ERR_HTTP_EAGAIN&&clock_us-t0>=int64_t(RadioSource::kStallLimitMs)*1000&&clock_us-t0<=int64_t(RadioSource::kStallLimitMs+RadioSource::kReadSliceMs)*1000);}
 reset();responses["http://r/live.mp3"]={{std::string("ÿû")+std::string(3000,'m'),"audio/mpeg"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/live.mp3"));uint8_t d[127];std::string body;
  while(body.size()<700){int n=s.read(d,sizeof d);assert(n>0);body.append((char*)d,n);}
  stall_slices=100;cancel_on_stall=true;const int64_t t0=clock_us;
  assert(s.read(d,sizeof d)<0&&clock_us-t0==int64_t(RadioSource::kReadSliceMs)*1000);}   // station change: out after one slice
 reset();responses["http://r/wrong.mp3"]={{adts('a'),"audio/aacp"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/wrong.mp3")&&s.type()==ESP_AUDIO_SIMPLE_DEC_TYPE_AAC);assert(drain(s)==adts('a'));}
 reset();
 responses["http://r/start.m3u8"]={{"","", "https://cdn.test/live/master.m3u8",302}};
 responses["https://cdn.test/live/master.m3u8"]={{"#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.2\"\nmedia.m3u8\n"}};
 responses["https://cdn.test/live/media.m3u8"]={{"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:10\n#EXTINF:6,\na.aac\n#EXTINF:6,\nb.aac\n#EXT-X-ENDLIST\n"}};
 responses["https://cdn.test/live/a.aac"]={{adts('a'),"audio/aac"}};responses["https://cdn.test/live/b.aac"]={{adts('b'),"audio/aac"}};
 alignas(16) unsigned char workspace[RadioSource::kHlsWorkspaceBytes+32];memset(workspace,0x5a,sizeof(workspace));
 {RadioSource s(stop,nullptr,workspace+16,RadioSource::kHlsWorkspaceBytes);assert(s.open("http://r/start.m3u8"));assert(drain(s)==adts('a')+adts('b')&&s.complete());assert(waits==0);}
 for(unsigned i=0;i<16;++i){assert(workspace[i]==0x5a);assert(workspace[sizeof(workspace)-1-i]==0x5a);}
 assert(peak==1);
 reset();
 const char* cnr="http://satellitepull.cnr.cn/live/wxzgzs/playlist.m3u8";
 responses[cnr]={{"#EXTM3U\n#EXT-X-STREAM-INF:PROGRAM-ID=1, BANDWIDTH=226000\nhttp://r/live.m3u8?session=123\n"}};
 responses["http://r/live.m3u8?session=123"]={
 {"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:20\n#EXTINF:6,\na.ts\n"},
 {"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:20\n#EXTINF:6,\na.ts\n#EXTINF:6,\nb.ts\n#EXT-X-ENDLIST\n"}};
 std::string ts(1000,'t');ts[0]=ts[188]=ts[376]=0x47;
 responses["http://r/a.ts"]={{ts,"video/mp2t"}};responses["http://r/b.ts"]={{ts,"video/mp2t"}};
 {RadioSource s(stop,nullptr);assert(s.open(cnr)&&s.type()==ESP_AUDIO_SIMPLE_DEC_TYPE_TS);assert(drain(s)==ts+ts);assert(requests["http://r/a.ts"]==1&&requests["http://r/b.ts"]==1&&waits==0);}
 reset();responses["http://r/live.m3u8"]={{"#EXTM3U\n#EXTINF:6,\na.aac\n"}};responses["http://r/a.aac"]={{adts('a'),"audio/aac"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/live.m3u8"));cancel_wait=true;assert(drain(s)==adts('a'));assert(cancelled&&waits==1);}
 reset();responses["http://r/disc.m3u8"]={{"#EXTM3U\n#EXTINF:6,\na.aac\n#EXT-X-DISCONTINUITY\n#EXTINF:6,\nb.aac\n#EXT-X-ENDLIST\n"}};responses["http://r/a.aac"]={{adts('a'),"audio/aac"}};
 {RadioSource s(stop,nullptr);assert(s.open("http://r/disc.m3u8"));assert(drain(s)==adts('a'));assert(!requests["http://r/b.aac"]);}
 for(const auto& body:{std::string("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key\"\n#EXTINF:6,\na.ts\n"),std::string("#EXTM3U\n")+std::string(2000,'x'),std::string("<html>error</html>")}){
 reset();responses["http://r/bad.m3u8"]={{body}};{RadioSource s(stop,nullptr);assert(!s.open("http://r/bad.m3u8"));}}
 reset();responses["http://r/trunc.m3u8"]={{"#EXTM3U\n#EXTINF:6,\na.ts\n","application/vnd.apple.mpegurl","",200,true}};
 {RadioSource s(stop,nullptr);assert(!s.open("http://r/trunc.m3u8"));}
 reset();
 responses["https://r/episode.mp3"]={{std::string(1800,'m'),"audio/mpeg","",206,false}};
 {RadioSource s(stop,nullptr);assert(s.open("https://r/episode.mp3",1234)&&s.status()==206);
  assert(received_range=="bytes=1234-"&&drain(s).size()==1800&&s.complete());}
 reset();
 responses["https://r/episode.mp3"]={{std::string(1800,'m'),"audio/mpeg","",200,true}};
 {RadioSource s(stop,nullptr);assert(s.open("https://r/episode.mp3",1234)&&s.status()==200);
  assert(drain(s).size()==1800&&!s.complete());}
 // 1. HLS segment mid-stream stall resumes via Range: bytes=<offset>- (206) without byte loss (including segment 0 after prefix sniff).
 reset();
 {
  std::string seg0=adts('a'), seg1=adts('b');
  for(size_t i=2;i<seg0.size();++i) seg0[i]=char('a'+(i%23));
  for(size_t i=2;i<seg1.size();++i) seg1[i]=char('A'+(i%23));
  responses["http://r/stall.m3u8"]={{"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:1\n#EXTINF:6,\ns0.aac\n#EXTINF:6,\ns1.aac\n#EXT-X-ENDLIST\n"}};
  responses["http://r/s0.aac"]={
   {seg0,"audio/aac","",200,false,false,false,120},
   {seg0,"audio/aac","",200,false,true,false,0}
  };
  responses["http://r/s1.aac"]={
   {seg1,"audio/aac","",200,false,false,false,200},
   {seg1,"audio/aac","",200,false,true,false,0}
  };
  RadioSource s(stop,nullptr);
  assert(s.open("http://r/stall.m3u8")&&s.type()==ESP_AUDIO_SIMPLE_DEC_TYPE_AAC);
  assert(drain(s)==seg0+seg1 && s.complete());
  assert(requests["http://r/s0.aac"]==2 && requests["http://r/s1.aac"]==2);
 }
 // 2. HLS segment premature EOF (truncated=true) seamlessly resumes via Range 206.
 reset();
 {
  std::string seg0=adts('x');
  for(size_t i=2;i<seg0.size();++i) seg0[i]=char('0'+(i%10));
  responses["http://r/truncseg.m3u8"]={{"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:1\n#EXTINF:6,\na.aac\n#EXT-X-ENDLIST\n"}};
  responses["http://r/a.aac"]={
   {seg0,"audio/aac","",200,false,false,false,0,700},
   {seg0,"audio/aac","",200,false,true,false,0}
  };
  RadioSource s(stop,nullptr);
  assert(s.open("http://r/truncseg.m3u8")&&drain(s)==seg0&&s.complete());
  assert(requests["http://r/a.aac"]==2);
 }
 // 3. HLS Range resume returning HTTP 200 instead of 206 is rejected (never replays from byte 0).
 reset();
 {
  std::string seg0=adts('r');
  responses["http://r/no206.m3u8"]={{"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:1\n#EXTINF:6,\na.aac\n#EXT-X-ENDLIST\n"}};
  responses["http://r/a.aac"]={
   {seg0,"audio/aac","",200,false,false,false,650},
   {seg0,"audio/aac","",200,false,false,false,0}
  };
  RadioSource s(stop,nullptr);
  assert(s.open("http://r/no206.m3u8"));
  std::string out=drain(s);
  assert(out.size()<seg0.size() && !s.complete() && requests["http://r/a.aac"]==2);
 }
 // 4. Transient HLS playlist reload failure and next-segment open failure each recover via 1 retry.
 reset();
 {
  std::string seg0=adts('m'), seg1=adts('n');
  responses["http://r/retry.m3u8"]={
   {"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:1\n#EXTINF:6,\ns0.aac\n"},
   {"","", "",503},
   {"#EXTM3U\n#EXT-X-MEDIA-SEQUENCE:1\n#EXTINF:6,\ns0.aac\n#EXTINF:6,\ns1.aac\n#EXT-X-ENDLIST\n"}
  };
  responses["http://r/s0.aac"]={{seg0,"audio/aac"}};
  responses["http://r/s1.aac"]={{"","audio/aac","",200,false,false,true,0},{seg1,"audio/aac"}};
  RadioSource s(stop,nullptr);
  assert(s.open("http://r/retry.m3u8")&&drain(s)==seg0+seg1&&s.complete());
  assert(requests["http://r/retry.m3u8"]==3 && requests["http://r/s1.aac"]==2);
 }
 // 5. Re-opening the same RadioSource after HLS 404 (fallback to MP3) cleanly resets workspace Hls.
 reset();
 {
  std::string mp3=std::string("\xff\xfb")+std::string(1600,'z');
  responses["http://r/missing.m3u8"]={{"","", "",404}};
  responses["http://r/fallback.mp3"]={{mp3,"audio/mpeg"}};
  alignas(16) unsigned char ws[RadioSource::kHlsWorkspaceBytes];
  RadioSource s(stop,nullptr,ws,sizeof(ws));
  assert(!s.open("http://r/missing.m3u8")&&s.status()==404);
  assert(s.open("http://r/fallback.mp3")&&!s.hls()&&s.type()==ESP_AUDIO_SIMPLE_DEC_TYPE_MP3);
  assert(drain(s)==mp3&&s.complete());
 }
 reset();
 const std::string api="http://mobile.ximalaya.com/mobile/others/ca/album/track/51076156/true/2/3";
 const std::string list=R"json({"album":{"intro":"\"isRecordDesc\":false","tracks":1084,"isRecordDesc":true,"list":[]},"tracks":{"list":[
 {"trackId":42,"title":"Episode \"42\" with {braces}","duration":120,"isPaid":false,"createdAt":1766448000123,
  "playUrl64":"http://bad.example/x.mp3","playUrl32":"http://a.xmcdn.com/a.mp3"},
 {"trackId":43,"title":"Paid","isPaid":true,"playUrl64":"http://a.xmcdn.com/b.mp3"},
 {"trackId":44,"title":"Two encodes","playUrl64":"https://a.xmcdn.com/hq.mp3","playUrl32":"http://a.xmcdn.com/lq.mp3"}],"totalCount":50}})json";
 responses[api]={{list,"application/json"}};
 std::atomic<bool> abort=false;
 podcast::Page page{};
 assert(podcast::fetch_page(51076156,2,abort,page));
 assert(page.count==3&&page.total==50&&page.episodes[0].duration==120);
 assert(page.episodes[0].created==1766448000u&&page.episodes[1].created==0);
 assert(page.order==podcast::PageOrder::NewestFirst);  // not the text quoted in the intro
 assert(!strcmp(page.episodes[0].title,"Episode \"42\" with {braces}"));
 assert(!page.episodes[0].url && page.episodes[0].playable());
 assert(!strcmp(page.episodes[0].backup_url.get(),"http://a.xmcdn.com/a.mp3"));
 assert(page.episodes[1].paid&&!page.episodes[1].url&&!page.episodes[1].backup_url);
 assert(!strcmp(page.episodes[2].url.get(),"http://a.xmcdn.com/hq.mp3"));
 assert(!strcmp(page.episodes[2].backup_url.get(),"http://a.xmcdn.com/lq.mp3"));
 abort=true;assert(!podcast::fetch_page(51076156,2,abort,page)&&requests[api]==1);
 abort=false;responses[api][0].truncated=true;
 assert(!podcast::fetch_page(51076156,2,abort,page));
 char url[48]{};
 assert(!podcast::audio_url("http://a.xmcdn.com@evil.invalid/a.mp3",url,sizeof(url)));
 assert(!podcast::audio_url("http://notxmcdn.com/a.mp3",url,sizeof(url)));
 assert(!podcast::audio_url("http://a.xmcdn.com/a.mp3",url,8));
 assert(podcast::audio_url("https://a.xmcdn.com/s.mp3",url,sizeof(url))&&!strcmp(url,"http://a.xmcdn.com/s.mp3"));
 char exact[25]{};
 assert(!podcast::audio_url("http://a.xmcdn.com/a.mp3",exact,24));
 assert(podcast::audio_url("http://a.xmcdn.com/a.mp3",exact,25)&&!strcmp(exact,"http://a.xmcdn.com/a.mp3"));
 std::string signed_url = "http://a.xmcdn.com/test.mp3?token=";
 signed_url.resize(2047, 'x');
 std::string oversized = signed_url + 'y';
 responses[api] = {{"{\"tracks\" \n :\t { \"list\" : [{\"trackId\":1,\"title\":\"signed\",\"playUrl64\":\"" +
                   signed_url + "\",\"playUrl32\":\"" + oversized + "\"}],\"totalCount\":1}}", "application/json"}};
 assert(podcast::fetch_page(51076156,2,abort,page) && page.count == 1 && page.order == podcast::PageOrder::Unknown);
 assert(page.episodes[0].url && page.episodes[0].url.get() == signed_url && !page.episodes[0].backup_url);
 responses[api] = {{R"json({"album":{"isRecordDesc" : false},"tracks":{"list":[{"trackId":1,"title":"a"}],"totalCount":1}})json", "application/json"}};
 assert(podcast::fetch_page(51076156,2,abort,page) && page.order == podcast::PageOrder::OldestFirst);
 const std::string search="http://search.ximalaya.com/front/v1?kw=%E6%92%AD%E5%AE%A2&core=album&page=1&rows=8";
 const std::string programs=R"json({"response":{"docs":[
 {"id":1,"title":"Studio FM Extra","play":1,"tracks":3},
 {"id":2,"title":"Studio FM","play":9,"tracks":3},
 {"id":2,"title":"Duplicate","play":10,"tracks":3},
 {"id":3,"title":"Paid","is_paid":true,"play":200,"tracks":3},
 {"id":4,"title":"Draft","isDraft":true,"tracks":3},
 {"id":5,"title":"Empty","tracks":0}]}})json";
 responses[search]={{programs,"application/json"}};
 podcast::ProgramList results{};
 assert(podcast::discover(podcast::Discovery::Search,"播客",abort,results));
 assert(results.count==2&&results.items[0].id==1&&results.items[1].id==2);
 assert(results.found==0);
 // numFound follows the docs; one inside them must not be mistaken for the count.
 const std::string counted="http://search.ximalaya.com/front/v1?kw=counted&core=album&page=1&rows=8";
 responses[counted]={{R"json({"response":{"docs":[{"id":6,"title":"\"numFound\":7","numFound":8,"tracks":2}],"numFound":31,"start":0}})json","application/json"}};
 podcast::ProgramList counted_results{};
 assert(podcast::discover(podcast::Discovery::Search,"counted",abort,counted_results)&&
        counted_results.count==1&&counted_results.found==31);
 assert(results.items[0].tracks==3&&results.items[1].tracks==3);
 assert(podcast::match_program(results,"studio fm")==1);
 assert(podcast::match_program(results,"no match")==results.count);
 assert(podcast::match_program(results,"Studio")==results.count);
 assert(podcast::match_book(results,"Studio")==1);
 assert(podcast::match_book(results,"studio fm")==1);
 assert(podcast::match_book(results,"no match")==results.count);
 // Daily offset start pages: unsynced/Search stay on page 1; valid dates rotate 1..12 per channel.
 {
  const std::time_t sample=1765116000;
  assert(podcast::daily_start_page(podcast::Discovery::Search,sample)==1);
  assert(podcast::daily_start_page(podcast::Discovery::Hot,0)==1);
  const unsigned p_day0=podcast::daily_start_page(podcast::Discovery::Hot,sample);
  const unsigned p_day1=podcast::daily_start_page(podcast::Discovery::Hot,sample+86400);
  const unsigned p_day12=podcast::daily_start_page(podcast::Discovery::Hot,sample+12*86400);
  const unsigned p_book=podcast::daily_start_page(podcast::Discovery::BookHot,sample);
  assert(p_day0>=1 && p_day0<=12 && p_day1>=1 && p_day1<=12 && p_day0!=p_day1 && p_day12==p_day0);
  assert(p_book!=p_day0);
 }
 const std::time_t test_now=std::time(nullptr);
 auto set_page=[](std::string u,unsigned p){u.replace(u.find("page=1"),6,"page="+std::to_string(p));return u;};
 const unsigned hot_p1=podcast::daily_start_page(podcast::Discovery::Hot,test_now);
 const unsigned hot_p2=1u+(hot_p1%12u);
 const unsigned hot_p3=1u+(hot_p2%12u);
 responses[set_page(search,hot_p1)]={{programs,"application/json"}};
 assert(podcast::discover(podcast::Discovery::Hot,nullptr,abort,results)&&results.items[0].id==2);
 responses[set_page(search,hot_p2)]={{R"({"response":{"docs":[{"id":7,"title":"Next","tracks":2}]}})","application/json"}};
 assert(podcast::discover(podcast::Discovery::Hot,nullptr,abort,results)&&results.count==1&&results.items[0].id==7);
 // Empty later page falls back to page 1.
 responses[set_page(search,hot_p3)]={{R"({"response":{"docs":[]}})","application/json"}};
 responses[search]={{programs,"application/json"}};
 assert(podcast::discover(podcast::Discovery::Hot,nullptr,abort,results)&&results.count==2&&results.items[0].id==2);
 assert(podcast::discover(podcast::Discovery::Search,"播客",abort,results)&&results.items[0].id==1);
 const std::string encoded="http://search.ximalaya.com/front/v1?kw=A%26%20B&core=album&page=1&rows=8";
 responses[encoded]={{programs,"application/json"}};
 assert(podcast::discover(podcast::Discovery::Search,"A& B",abort,results)&&requests[encoded]==1);
 const char *theme = podcast::recommended_theme_name();
 assert(theme && *theme);
 for (const auto &[src, kw] : std::vector<std::pair<podcast::Discovery, std::string>>{
         {podcast::Discovery::Business, "%E5%95%86%E4%B8%9A%20%E8%B4%A2%E7%BB%8F"},
         {podcast::Discovery::Story, "%E6%95%85%E4%BA%8B%20%E4%BA%BA%E6%96%87"},
         {podcast::Discovery::Crosstalk, "%E7%9B%B8%E5%A3%B0%20%E8%AF%84%E4%B9%A6"},
         {podcast::Discovery::BookHot, "%E6%9C%89%E5%A3%B0%E4%B9%A6"},
         {podcast::Discovery::BookMystery, "%E6%82%AC%E7%96%91%20%E6%9C%89%E5%A3%B0%E4%B9%A6"},
         {podcast::Discovery::BookHistory, "%E5%8E%86%E5%8F%B2%20%E8%AF%84%E4%B9%A6"}}) {
     const unsigned p = podcast::daily_start_page(src, test_now);
     const std::string ch_url = "http://search.ximalaya.com/front/v1?kw=" + kw + "&core=album&page=" + std::to_string(p) + "&rows=8";
     responses[ch_url] = {{programs, "application/json"}};
     assert(podcast::discover(src, nullptr, abort, results) && results.count == 2 && results.items[0].id == 2);
 }
 const unsigned classics_p = podcast::daily_start_page(podcast::Discovery::BookClassics, test_now);
 const std::string classics_url = "http://search.ximalaya.com/front/v1?kw=%E4%B8%96%E7%95%8C%E5%90%8D%E8%91%97&core=album&page=" + std::to_string(classics_p) + "&rows=8";
 const std::string scifi_url = "http://search.ximalaya.com/front/v1?kw=%E7%A7%91%E5%B9%BB%20%E6%9C%89%E5%A3%B0%E4%B9%A6&core=album&page=" + std::to_string(classics_p) + "&rows=8";
 const std::string scifi_programs = R"json({"response":{"docs":[
 {"id":2,"title":"Duplicate Classic","play":999,"tracks":50},
 {"id":9,"title":"Three Body","play":50,"tracks":120}]}})json";
 responses[classics_url] = {{programs, "application/json"}};
 responses[scifi_url] = {{scifi_programs, "application/json"}};
 assert(podcast::discover(podcast::Discovery::BookClassics, nullptr, abort, results) &&
        results.count == 3 && results.items[0].id == 2 && results.items[1].id == 1 && results.items[2].id == 9);
 abort=true;assert(!podcast::discover(podcast::Discovery::Hot,nullptr,abort,results));
 puts("Podcast production source: fragmented catalog, pagination, filtered discovery, channels, escaped search, title matching, popularity order, paid entries, HTTP URL normalization/validation, cancellation, Range and EOF PASS");
 assert(live==0);puts("Production HLS transport: redirects, segments, no replay, refresh, cancellation, cleanup, invalid bodies PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='radio-source-') as temp:
    tmp = Path(temp)
    for name, source in HEADERS.items():
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(source)
    (tmp / 'test.cc').write_text(TEST)
    cjson = tmp / 'cjson.o'
    subprocess.run(['cc', '-std=c11', '-Wno-deprecated-declarations',
                    '-c', str(ROOT/'tests/vendor/cjson/cJSON.c'), '-o', str(cjson)], check=True)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-Wno-missing-field-initializers', '-fsanitize=address,undefined',
                    '-I'+str(tmp), '-I'+str(ROOT/'main'), '-I'+str(ROOT/'tests/vendor/cjson'), str(tmp/'test.cc'),
                    str(ROOT/'main/apps/radio/radio_source.cc'), str(ROOT/'main/apps/podcast/podcast_catalog.cc'),
                    str(cjson), '-o', str(tmp/'test')], check=True)
    subprocess.run([str(tmp/'test')], check=True)
