"""Exercise production device control, routing and settings storage with fault injection."""
from pathlib import Path
import subprocess, tempfile
root=Path(__file__).resolve().parents[1]
settings=(root/'main/launcher/settings.cc').read_text()
def function(signature):
    start=settings.index(signature)
    opening=settings.index('{',start);depth=1;end=opening+1
    while depth:
        if settings[end]=='{':depth+=1
        if settings[end]=='}':depth-=1
        end+=1
    return settings[start:end]
prefix=r'''
#include "platform.h"
#include <atomic>
#include "launcher/settings.h"
#include "launcher/app_registry.h"
#include "launcher/battery_guard.h"
static const char *kNvsNamespace="system_prefs";
static std::atomic<uint8_t> s_alert_volumes[2]{90,90};
static uint8_t s_volume=80,s_brightness=80;
static uint16_t s_timeout=60;
static std::atomic<int64_t> s_outdoor_until_us{0};
static constexpr int64_t kVolumeSaveDelayUs=1500*1000;
static std::atomic<int64_t> s_volume_dirty_us{0};
static std::atomic<uint8_t> s_outdoor_restore{80};
static int master_brightness=80;
static int mock_soc=80;
extern "C" int bsp_battery_soc(void){return mock_soc;}
uint8_t bsp_display_get_master_brightness(){return static_cast<uint8_t>(master_brightness);}
static constexpr int NVS_READONLY=1;
#include "ui/ui_palette.h"
static ui_theme_t s_theme=UI_THEME_CLASSIC;
static ui_theme_t applied_theme=UI_THEME_CLASSIC;
static constexpr uint16_t kTimeouts[]={0,15,30,60,120,300};
static std::atomic<bool> s_voice_tap{false};
static bool mock_key_sound=true;
extern "C" {
bool ui_sfx_enabled(void){return mock_key_sound;}
void ui_sfx_set_enabled(bool enabled){mock_key_sound=enabled;}
void ui_theme_set(ui_theme_t t){applied_theme=t;}
ui_theme_t ui_theme_get(void){return applied_theme;}
const char *ui_theme_name(ui_theme_t t){
    static const char *const names[]={"经典绿","旅行仪器","像素白","霓虹黑","曜石工坊","日光","静夜"};
    return t<UI_THEME_COUNT?names[t]:"经典绿";
}
}
static void bsp_display_set_master_brightness(uint8_t value){master_brightness=value;}
static void bsp_audio_set_master_volume(uint8_t value){master_volume=value;}
extern "C" void app_registry_set_screen_timeout(uint16_t){}
static int nvs_set_u8(int h,const char*k,uint8_t v){return nvs_set_blob(h,k,&v,sizeof(v));}
static int nvs_set_u16(int h,const char*k,uint16_t v){return nvs_set_blob(h,k,&v,sizeof(v));}
static int nvs_get_u8(int h,const char*k,uint8_t*v){size_t n=sizeof(*v);return nvs_get_blob(h,k,v,&n);}
static int nvs_get_u16(int h,const char*k,uint16_t*v){size_t n=sizeof(*v);return nvs_get_blob(h,k,v,&n);}
template <typename T,size_t N> T validated(const T(&values)[N],T value,T fallback){
    for(auto v:values)if(v==value)return value;return fallback;
}
'''
signatures=['void apply_settings()', 'void settings_bootstrap(void)',
            'bool save_percent(', 'bool save_u16(',
            'uint8_t settings_get_volume(', 'uint8_t settings_get_brightness(',
            'uint16_t settings_get_timeout(', 'ui_theme_t settings_get_theme(', 'bool settings_get_key_sound(',
            'uint8_t settings_get_alert_volume(', 'bool settings_save_alert_volume(', 'bool settings_save_volume(', 'bool settings_save_brightness(',
            'bool settings_save_theme(', 'bool settings_save_timeout(', 'bool settings_save_key_sound(',
            'bool settings_save_voice_tap(', 'bool settings_get_voice_tap(',
            'void settings_flush_pending(', 'void settings_set_volume(', 'void settings_tick(']
code=prefix+'\n'.join(function(s) for s in signatures)+'\n'+(root/'tests/test_device_control.cc').read_text()
with tempfile.TemporaryDirectory(prefix='passport-control-') as temporary:
    source=Path(temporary)/'test.cc';target=Path(temporary)/'test'
    # The includes in the test are relative to tests/ in the real source tree.
    code=code.replace('#include "../main/', '#include "'+str(root/'main')+'/')
    source.write_text(code)
    timer_object=Path(temporary)/'pomodoro-core.o'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-g','-fsanitize=address,undefined',
                    '-Imain','-c','main/apps/pomodoro/pomodoro_core.c','-o',str(timer_object)],cwd=root,check=True)
    # Keep vendored cJSON as C: newer Apple SDKs reject compiling it as C++.
    cjson_object=Path(temporary)/'cjson.o'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations',
                    '-g','-fsanitize=address,undefined',
                    '-Itests/vendor/cjson','-c','tests/vendor/cjson/cJSON.c','-o',str(cjson_object)],cwd=root,check=True)
    subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-Wno-misleading-indentation',
                    '-g','-fsanitize=address,undefined','-Itests/reminder_mocks','-Itests/vendor/cjson',
                    '-Imain','-Icomponents/bsp/include',str(source),str(cjson_object),
                    str(timer_object),'-o',str(target)],cwd=root,check=True)
    subprocess.run([str(target)],cwd=root,check=True)
