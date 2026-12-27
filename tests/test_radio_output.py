"""Run the radio decoder loop with controlled PCM and speaker outcomes."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
player = (root / 'main/apps/radio/radio_player.cc').read_text()
start = player.index('            while (raw.len > 0 && request_still_current')
end = player.index('            if (raw.len > 0 && end_of_input)', start)
eof = player.index('            if (finished && !available && !pending_input)')
eof_end = player.index('            // Live HLS', eof)

fixture = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#define ESP_LOGW(...)
#define ESP_LOGE(...)
#define ESP_LOGI(...)
#define pdMS_TO_TICKS(x) (x)
void vTaskDelay(unsigned) {}
using esp_audio_err_t = int;
using esp_err_t = int;
constexpr int ESP_OK=0, ESP_AUDIO_ERR_OK=0, ESP_AUDIO_ERR_MEM_LACK=-1, ESP_AUDIO_ERR_BUFF_NOT_ENOUGH=-2;
constexpr unsigned kMaxIdleDecodeCalls=8, kOutputSize=4608, kInputSize=4096;
struct Raw { uint8_t *buffer; uint32_t len, consumed; };
struct esp_audio_simple_dec_out_t { uint8_t *buffer; uint32_t len, needed_size, decoded_size; };
struct esp_audio_simple_dec_info_t { uint8_t channel=1, bits_per_sample=16; uint32_t sample_rate=44100; };
enum class Case { Healthy, LostPcm, SpeakerFailure, NeverPcm, SilentTail, TransientWrite };
Case mode;
constexpr bool s_finite_stream=true;
std::atomic<uint32_t> s_episode_offset{0};
unsigned block, writes, successes, meters;
bool app_registry_screen_is_on() { return block % 2 == 0; }
int64_t now;
std::atomic<uint32_t> s_heard_generation{0};
constexpr int64_t kHeardUs = 5000000;
bool request_still_current(int, int) { return true; }
int esp_audio_simple_dec_process(int, Raw *r, esp_audio_simple_dec_out_t *f) {
    r->consumed=std::min<uint32_t>(r->len, 1024);
    const bool silent = mode==Case::NeverPcm || ((mode==Case::LostPcm || mode==Case::SilentTail) && block>=2);
    f->decoded_size = silent ? 0 : 2048;
    return 0;
}
int esp_audio_simple_dec_get_info(int, esp_audio_simple_dec_info_t*) { return 0; }
int bsp_audio_set_format(uint32_t,uint8_t,uint8_t) { return 0; }
void bsp_audio_set_volume(int) {}
int bsp_audio_get_master_volume() { return 90; }
size_t downmix_to_mono(uint8_t*,size_t n,uint8_t) { return n; }
int bsp_audio_write(uint8_t*,size_t) {
    ++writes;
    if ((mode==Case::SpeakerFailure && block>=2) || (mode==Case::TransientWrite && writes==4)) return -1;
    ++successes;
    return 0;
}
void calculate_levels(uint8_t*,size_t,int) { assert(app_registry_screen_is_on()); ++meters; }
int64_t esp_timer_get_time() { return now; }
enum class RadioPlaybackState { Playing };
void report_playback(RadioPlaybackState,const char*) {}
void test(Case type) {
    mode=type;
    now=0;
    writes=successes=meters=s_episode_offset=s_heard_generation=0;
    int generation=3, station=0, decoder=0;
    bool decode_failed=false, out_of_memory=false, format_ready=false, showing_playing=false, played_audio=false;
    uint8_t source_channels=0, output[kOutputSize], input[kInputSize];
    uint32_t sample_rate=0, stream_offset=0;
    int64_t decoding_since=0, last_meter_us=0, playing_since=0;
    struct Dsp { void configure(uint32_t,int){} void process(int16_t*,size_t){} } dsp;
    const unsigned blocks = mode==Case::SilentTail ? 4 : 600;
    for (block=0; block<blocks && !decode_failed; ++block) {
        Raw raw{input, sizeof(input), 0};
        stream_offset+=raw.len;
        unsigned idle_calls=0;
        now+=500000;
''' + player[start:end] + r'''
    }
    bool reached_end=false;
    if (!decode_failed) {
        constexpr bool finished=true;
        constexpr size_t available=0, pending_input=0;
        struct { struct {bool complete(){return true;}} source; } reader;
        do {
''' + player[eof:eof_end] + r'''
        } while(false);
    }
    if (mode==Case::Healthy || mode==Case::TransientWrite) {
        assert(reached_end && successes==2400 && s_episode_offset==2457600);
        assert(writes==successes + (mode==Case::TransientWrite));
        assert(meters > 0 && meters <= 300);
        assert(s_heard_generation==3);  // long enough for the recent list
    } else if (mode==Case::SilentTail) {
        assert(!reached_end && s_episode_offset==8192 && !s_heard_generation);
    } else {
        assert(decode_failed && now<=14000000);
        assert(s_episode_offset==(mode==Case::NeverPcm ? 0u : 8192u));
        if (mode==Case::SpeakerFailure) assert(writes==11 && successes==8);
    }
}
int main() {
    for (auto c : {Case::Healthy,Case::LostPcm,Case::SpeakerFailure,Case::NeverPcm,Case::SilentTail,Case::TransientWrite})
        test(c);
    puts("Radio production output: healthy frames, stuck decoder, failed/recovered speaker and EOF bookmark PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='radio-output-') as tmp:
    src = Path(tmp)/'probe.cc'
    exe = Path(tmp)/'probe'
    src.write_text(fixture)
    subprocess.run(['c++','-std=c++17','-fsanitize=address,undefined',str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
