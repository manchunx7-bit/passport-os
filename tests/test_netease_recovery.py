"""Exercise signed URL refresh, bounded retry, and byte-accurate music resume."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
app = (root / 'main/apps/netease/app_netease.cc').read_text()
api = (root / 'main/apps/netease/netease_api.cc').read_text()
player = (root / 'main/apps/netease/netease_player.cc').read_text()


def fn(source, name):
    start = source.index(name)
    end = source.index('\n}', start) + 2
    return source[start:end] + '\n'


cpp = r'''
#include "apps/netease/netease_player.h"
#include "apps/netease/netease_api.h"
#include "apps/netease/netease_url_cache.h"
#include "app_locale.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace netease;
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(x) (x)
constexpr int pdTRUE=1;
enum class Cmd {Play,Next,Prev,Toggle,LoadPage};
struct Command{ Cmd cmd; uint16_t arg; };
enum class Page {Player};
struct Model{ int now_index; Page page_id; bool session, paused; PlayerTasks tasks; };
struct Guard {};
Model &model() {
    static Model m{};
    return m;
}
enum class Scenario { ExpiredUrl, NoProgress, SpeakerError };
Scenario scenario = Scenario::ExpiredUrl;
int refreshes = 0, pauses = 0;
bool stop = false;
std::vector<uint32_t> offsets;
std::vector<int> delays;
std::atomic<bool> s_sleep_due{}, s_interrupt{};
int s_queue=0; UrlCache *s_urls=nullptr; char* s_cookie=nullptr;
constexpr size_t kUrlBytes=512;
constexpr unsigned kMaxConsecutiveFailures=3;
constexpr int64_t kUrlLifetimeUs=15ll*60*1000000;
bool shutting_down(){return stop;}
bool interrupted(){return stop;}
int64_t esp_timer_get_time(){return 100ll;}
int xQueueReceive(int,Command*,int){return 0;}
void fetch_page(uint16_t){}
uint16_t step_index(uint16_t idx,int delta){assert(scenario!=Scenario::SpeakerError);return idx+delta;}
void dispatch(const Command&){}
void set_note(const char*){}
const char* network_text(Result){return "";}
bool service_reminder_audio(){return true;}
namespace reminders{bool sound_pending(){return false;}}
struct WifiManager {
    static WifiManager GetInstance() { return {}; }
    bool IsConnected() { return true; }
};
bool nap(int ms, bool) {
    delays.push_back(ms);
    return true;
}
bool wait_paused(Command &c) {
    ++pauses;
    c = {Cmd::Toggle, 0};
    return scenario != Scenario::NoProgress && pauses == 1;
}
Result netease::song_urls(const char*,const uint64_t*,size_t,SongUrl*out,Cancelled){
    if (++refreshes == 1) return Result::Network;
    std::strcpy(out->url, "http://cdn/recovered");
    return Result::Ok;
}
PlayOutcome netease::play(const PlayRequest &r,PlayerTasks&){
    offsets.push_back(r.offset);
    assert(*r.url && offsets.size() < 10);
    if (scenario == Scenario::SpeakerError) {
        if (offsets.size() == 1) return {PlayEnd::PlaybackError,3072,81261,true};
        assert(r.offset == 3072 && pauses == 1);
        stop = true;
        return {PlayEnd::Interrupted,r.offset,81261,false};
    }
    if (scenario == Scenario::ExpiredUrl) {
        if (offsets.size() == 1) return {PlayEnd::NetworkLost,16000,100000,true};
        assert(r.offset == 16000);
        if (!std::strcmp(r.url, "http://cdn/stale")) return {PlayEnd::Expired,r.offset,100000,false};
        assert(!std::strcmp(r.url, "http://cdn/recovered"));
        stop = true;
        return {PlayEnd::Interrupted,r.offset,100000,false};
    }
    return {PlayEnd::NetworkLost,16000,100000,true};
}
'''
cpp += 'namespace netease {\n' + fn(api, 'Result song_url(') + '}\n'
cpp += app[app.index('struct Track {'):app.index('// Song detail, lyrics')]
cpp += r'''
Result prepare(uint16_t, Track &track) {
    track.id = 1;
    std::strcpy(track.url, "http://cdn/stale");
    return Result::Ok;
}
'''
cpp += fn(app, 'bool wait_wifi_back() {')
cpp += fn(app, 'void play_from(uint16_t index) {')
cpp += r'''
int main() {
    play_from(0);
    // A transient refresh failure uses the bounded network retries, not a pause.
    assert(refreshes == 2 && pauses == 0 && offsets.size() == 3);
    assert((delays==std::vector<int>{1500,3000}));
    offsets.clear();
    delays.clear();
    pauses = 0;
    stop = false;
    scenario = Scenario::NoProgress;
    play_from(0);
    assert(offsets.size()==4 && pauses==1);
    assert((delays==std::vector<int>{1500,3000,4500}));
    assert((offsets==std::vector<uint32_t>{0,16000,16000,16000}));
    offsets.clear(); pauses = 0; stop = false;
    scenario = Scenario::SpeakerError;
    play_from(0);
    assert((offsets==std::vector<uint32_t>{0,3072}) && pauses==1);
    puts("NetEase speaker failure holds the same song; manual retry resumes at the last output bookmark");
    puts("NetEase production retry: transient signed URL refresh recovered at 16000; fixed cutoff bounded to 3 retries");
}
'''
transport = r'''
#include "apps/netease/netease_player.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
using namespace netease;
#define ESP_LOGW(...) ((void)0)
namespace audio_workspace { static uint8_t storage[1024]; }
constexpr size_t kMusicStackBytes = 0, kInputSize = 1024;
std::atomic<bool> s_buffering{};
bool running() { return false; }
struct Source {
    int status_code;
    size_t limit;
    size_t position = 0;
    int status() const { return status_code; }
    bool oom() const { return false; }
    uint32_t episode_total() const { return 40586; }
    bool open_episode(const char *, uint32_t offset) {
        position = status_code == 206 ? offset : 0;
        return true;
    }
    int read(uint8_t*, size_t length) {
        size_t count = std::min(limit - position, length);
        position += count;
        return count ? int(count) : -1;
    }
    bool resume_episode(uint32_t offset, uint8_t*, size_t) {
        if (offset > limit) { position = limit; return false; }
        position = offset;
        return true;
    }
};
PlayOutcome resume(Source &source, const PlayRequest &req) {
    PlayOutcome out{PlayEnd::Failed, req.offset, req.total_bytes, false};
'''
transport += player[player.index('    const auto source_error'):player.index('    const uint32_t start_ms')]
transport += r'''
    return {PlayEnd::Finished, offset, out.total_bytes, false};
}
int main() {
    PlayRequest request{"http://cdn/song.mp3", 16384, 0, 0, running};
    for (int status : {200, 206}) {
        Source source{status, 40586};
        auto out = resume(source, request);
        assert(out.end == PlayEnd::Finished && source.position == 16384 && out.total_bytes == 40586);
    }
    Source cut{200, 16000};
    auto out = resume(cut, request);
    assert(out.end == PlayEnd::NetworkLost && out.position == 16384 && cut.position == 16000);
    puts("NetEase decoder starts at bookmarked byte on full or ranged replies; repeat truncation retains it");
}
'''
decode = r'''
#include "apps/netease/netease_player.h"
#include "apps/radio/mp3_trailer.h"
#include "speaker_dsp.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace netease;
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
constexpr int ESP_OK=0, ESP_AUDIO_ERR_OK=0, ESP_AUDIO_ERR_MEM_LACK=-1, ESP_AUDIO_SIMPLE_DEC_RECOVERY_NONE=0;
using esp_audio_err_t = int;
struct esp_audio_simple_dec_raw_t { uint8_t* buffer; uint32_t len; bool eos; uint32_t consumed; int recovery; };
struct esp_audio_simple_dec_out_t { uint8_t* buffer; size_t len, needed_size, decoded_size; };
struct esp_audio_simple_dec_info_t { uint8_t channel; uint32_t sample_rate; uint8_t bits_per_sample; };
enum class Fault { None, IdleOnce, NeedsMore, Stuck, Speaker, Silent, FormatWrite, Trailer, BadTail };
Fault fault;
int writes, calls;
bool screen_on;
bool app_registry_screen_is_on(){return screen_on;}
int64_t now_us=1;
int64_t esp_timer_get_time(){return now_us;}
int esp_audio_simple_dec_process(int, esp_audio_simple_dec_raw_t* raw, esp_audio_simple_dec_out_t* frame) {
    ++calls;
    if ((fault==Fault::Trailer || fault==Fault::BadTail) && raw->len==128) return ESP_OK;
    if (fault==Fault::Silent) { now_us+=6000000;raw->consumed=raw->len;return ESP_OK; }
    if ((calls==1 && fault==Fault::IdleOnce) || fault==Fault::Stuck ||
        (fault==Fault::NeedsMore && raw->len<8)) return ESP_OK;
    assert(raw->buffer[0]==41 && raw->len>0);
    raw->consumed=raw->len;
    frame->decoded_size=4;
    return ESP_OK;
}
int esp_audio_simple_dec_get_info(int,esp_audio_simple_dec_info_t* info){*info={1,16000,16};return ESP_OK;}
int bsp_audio_set_format(unsigned,unsigned,unsigned){return fault==Fault::FormatWrite ? -1 : ESP_OK;}
void bsp_audio_set_volume(int){}
unsigned bsp_audio_get_master_volume(){return 80;}
int bsp_audio_write(const void*,size_t){++writes;return fault==Fault::Speaker ? -1 : ESP_OK;}
size_t downmix_to_mono(uint8_t*,size_t bytes,unsigned){return bytes;}
std::atomic<uint8_t> s_levels[kMeterBars]{};
std::atomic<uint32_t> s_elapsed_ms{};
bool running(){return false;}
void run(Fault which) {
    constexpr size_t kInputSize=256, kOutputSize=8;
    constexpr unsigned kMaxIdleDecodeCalls=8;
    uint8_t input[kInputSize]={41}, output[kOutputSize]{};
    const PlayRequest req{"song",1000,0,0,running};
    const uint32_t offset=req.offset, start_ms=0;
    PlayOutcome out{PlayEnd::Failed,offset,0,false};
    bool failed=false, playback_error=false, no_memory=false, format_ready=false;
    size_t pending=0;
    uint64_t samples=0;
    uint32_t rate=0, fed=0, meter_at=UINT32_MAX;
    uint8_t channels=0;
    const bool mp3=true;
    int decoder=0;
    int64_t decoding_since=0;
    SpeakerDsp dsp;
    fault=which;writes=calls=0;
    for(int part=0;part<2;++part) {
        screen_on = part != 0;
        if (screen_on) assert(meter_at == UINT32_MAX);
        size_t received=which==Fault::Stuck ? kInputSize : 4;
        if (part==1 && (which==Fault::Trailer || which==Fault::BadTail)) {
            received=128;
            memcpy(input,which==Fault::Trailer ? "TAG" : "bad",3);
        }
        const bool finished=true,last=part==1;
        const size_t available=last?received:received+4;
        fed+=received;
'''
decode += player[player.index('        esp_audio_simple_dec_raw_t raw{input'):player.index('    clear_levels();\n    const bool interrupted')]
decode += r'''
    assert(!failed && !no_memory);
    if (which==Fault::BadTail || which==Fault::Trailer) {
        assert(playback_error==(which==Fault::BadTail) && out.played && out.position==offset+4);
        return;
    }
    if(which==Fault::Stuck || which==Fault::Speaker || which==Fault::Silent || which==Fault::FormatWrite) {
        assert(playback_error && !out.played && out.position==offset);
        assert(writes==(which==Fault::Speaker ? 1 : 0));
        return;
    }
    assert(!playback_error && !pending && out.position==offset+8 && samples>0);
    assert(writes==(which==Fault::NeedsMore ? 1 : 2));
    assert(meter_at != UINT32_MAX);
}
'''
radio = (root / 'main/apps/radio/radio_player.cc').read_text()
decode += r'''
bool episode_tail(const uint8_t* tail, size_t len, bool complete, bool played_audio, bool decode_failed) {
    bool reached_end=false;
    const bool end_of_input=true;
    constexpr int ESP_AUDIO_SIMPLE_DEC_TYPE_MP3=1, dec_type=ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    struct { const uint8_t* buffer; size_t len; bool eos; } raw{tail,len,complete};
    do {
''' + radio[radio.index('            if (raw.len > 0 && end_of_input) {'):radio.index('            } else if (raw.len > 0) {')] + r'''
            }
    } while(false);
    return reached_end && !decode_failed;
}
int main(){
    for(auto fault:{Fault::None,Fault::IdleOnce,Fault::NeedsMore,Fault::Stuck,Fault::Speaker,Fault::Silent,Fault::FormatWrite,Fault::Trailer,Fault::BadTail})run(fault);
    // One APEv2 item, with an optional matching header and an optional ID3v1 footer.
    const std::vector<uint8_t> item{1,0,0,0, 0,0,0,0, 'T','i','t','l','e',0,'x'};
    std::vector<uint8_t> ape=item;
    ape.resize(item.size()+32);
    uint8_t* footer=ape.data()+item.size();
    memcpy(footer,"APETAGEX",8);footer[8]=0xd0;footer[9]=7;footer[12]=ape.size();footer[16]=1;
    assert(mp3_trailer::complete(ape.data(),ape.size()));
    footer[23]=0x80;
    std::vector<uint8_t> header(footer,footer+32);
    header[23]=0xa0;
    ape.insert(ape.begin(),header.begin(),header.end());
    const size_t body=ape.size();
    ape.resize(body+128);memcpy(ape.data()+body,"TAG",3);
    assert(mp3_trailer::complete(ape.data(),ape.size()));
    assert(episode_tail(ape.data(),ape.size(),true,true,false));
    assert(!episode_tail(ape.data(),ape.size(),false,true,false));
    assert(!episode_tail(ape.data(),ape.size(),true,false,false));
    assert(!episode_tail(ape.data(),ape.size(),true,true,true));
    assert(!mp3_trailer::complete(ape.data(),ape.size()-1));
    ape[32]=200; // claimed item value crosses the footer
    assert(!mp3_trailer::complete(ape.data(),ape.size()));
    puts("NetEase decoder: same input retried, partial frame retained, stalled decoder and failed speaker hold bookmark");
}
'''
prefill = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(x) (x)
int64_t now_us=0;
int64_t esp_timer_get_time(){return now_us;}
void vTaskDelay(int ms){now_us+=ms*1000;}
bool wait(int bytes_per_second) {
    const bool finished=false, buffering=true;
    const unsigned resume_at=8192;
    const int64_t buffer_started=now_us, buffer_wait_us=20000000;
    int64_t decoding_since=1;
    bool buffer_timed_out=false;
    while(true) {
        unsigned available=(now_us-buffer_started)*bytes_per_second/1000000;
'''
prefill += player[player.index('        if (buffering && available < resume_at'):player.index('        if (buffering) s_buffering.store')]
prefill += r'''
        assert(decoding_since == 0);
        return true;
    }
    assert(buffer_timed_out && decoding_since == 0 && now_us-buffer_started==20000000);
    return false;
}
int main(){
    assert(wait(1024));
    assert(wait(512));  // 16 s slow rebuffer (< 20 s buffer_wait_us) must clear decoding_since instead of firing 12 s watchdog
    assert(!wait(43));
    assert(wait(4096));
    puts("NetEase initial/refill wait stops after 20 s of trickle; healthy data still reaches the 8 KiB reserve");
}
'''
with tempfile.TemporaryDirectory(prefix='netease-recovery-') as tmp:
    for name, program in [('control', cpp), ('transport', transport), ('decode', decode), ('prefill', prefill)]:
        src = Path(tmp) / (name + '.cc')
        binary = Path(tmp) / name
        src.write_text(program)
        subprocess.run(['c++', '-std=c++17', '-fsanitize=address,undefined', '-g',
                        '-I' + str(root / 'main'), str(src), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
