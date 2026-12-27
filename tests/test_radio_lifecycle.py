"""Run production Radio init/stop and catalog admission with worker failure fixtures."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
player = (ROOT / 'main/apps/radio/radio_player.cc').read_text()
player = (player[player.index('char *episode_url()'):player.index('\n}', player.index('char *episode_url()')) + 2] +
          player[player.index('RadioStation station_snapshot('):player.index('// Copies the station name the listener last chose.')] +
          player[player.index('void save_station('):player.index('bool request_still_current(')] +
          player[player.index('std::size_t radio_player_local_count('):player.index('void radio_player_select_relative(')] +
          player[player.index('bool radio_player_init('):player.index('EpisodePlayback radio_player_episode()')])
app = (ROOT / 'main/apps/radio/app_radio.cc').read_text()
catalog = app[app.index('bool catalog_cancelled()'):app.index('void start_catalog()')]
prelude = r'''
#include <cassert>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <string>
#include "bsp_audio_workspace.h"
#include "voice_intent.h"
#include "apps/radio/radio_player.h"
#include "apps/radio/radio_national.h"
#include "apps/radio/radio_recent.h"
#include "apps/radio/radio_library.h"
#include <map>
#include <new>
#include <vector>
#include "app_locale.h"
#undef ESP_LOGI
#undef ESP_LOGW
#undef ESP_LOGE
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_OK 0
#define ESP_AUDIO_ERR_OK 0
#define portMAX_DELAY 0
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
using TaskHandle_t=void*;
using StackType_t=uint32_t;
static std::atomic<TaskHandle_t> s_player_task;
static std::atomic<bool> s_shutdown_requested,s_network_connected,s_wanted_playing,s_stream_active;
static std::atomic<unsigned> s_generation,s_heard_generation,s_station_count,s_station_index;
static void *s_station_mutex,*s_player_stopped;
static bool s_decoders_registered, s_finite_stream;
static std::atomic<RadioPlaybackState> s_episode_state;
static std::atomic<uint32_t> s_episode_offset, s_episode_total;
static void report_playback(RadioPlaybackState state, const char *) { s_episode_state = state; }
static RadioStation *s_stations;
static constexpr std::size_t kMaxStations=10,kStreamStackBytes=7168;
static radio_national::Lineup s_lineup{};
static int s_stream_tcb,token;
static const RadioStation kRadioPresets[2]={{"test","test","https://example.invalid",0},{"second","second","https://example.invalid/2",0}};
static unsigned step,fail_at,sync_live,decoder_live,audio_live;
static bool stopped=true;
static bool failing(){return ++step==fail_at;}
static void *xSemaphoreCreateMutex(){if(failing())return nullptr;sync_live++;return &token;}
static void *xSemaphoreCreateBinary(){return xSemaphoreCreateMutex();}
static void vSemaphoreDelete(void*p){assert(p && sync_live);sync_live--;}
static int xSemaphoreTake(void*,unsigned){return stopped;}
static void xSemaphoreGive(void*){}
static void player_task(void*){}
static void *xTaskCreateStatic(void(*)(void*),const char*,unsigned,void*,unsigned,StackType_t*,int*){return failing()?nullptr:&token;}
static void vTaskDelete(void*){}
static int bsp_audio_init_playback(){if(failing())return -1;audio_live=1;return 0;}
static void bsp_audio_deinit(){audio_live=0;}
static void bsp_audio_set_volume(int){}
static int esp_audio_dec_register_default(){if(failing())return -1;decoder_live++;return 0;}
static int esp_audio_simple_dec_register_default(){return esp_audio_dec_register_default();}
static void esp_audio_dec_unregister_default(){assert(decoder_live);decoder_live--;}
static void esp_audio_simple_dec_unregister_default(){esp_audio_dec_unregister_default();}
static const char *remembered_name;
// One NVS namespace.
using nvs_handle_t=int; using esp_err_t=int; enum {NVS_READONLY,NVS_READWRITE};
static std::map<std::string,std::vector<uint8_t>> nvs;
static int nvs_writes;
static int nvs_open(const char*space,int,nvs_handle_t*){assert(!std::strcmp(space,"radio"));return ESP_OK;}
static void nvs_close(nvs_handle_t){}
static void nvs_commit(nvs_handle_t){}
static int nvs_set_blob(nvs_handle_t,const char*key,const void*data,size_t size){auto p=static_cast<const uint8_t*>(data);nvs[key].assign(p,p+size);nvs_writes++;return ESP_OK;}
static int nvs_get_blob(nvs_handle_t,const char*key,void*out,size_t*size){auto at=nvs.find(key);if(at==nvs.end()||at->second.size()>*size)return -1;std::memcpy(out,at->second.data(),*size=at->second.size());return ESP_OK;}
static bool load_station_name(char *name,std::size_t cap){if(!remembered_name)return false;snprintf(name,cap,"%s",remembered_name);return true;}
std::size_t radio_player_station_count(){return s_station_count;}
RadioStation station_snapshot(std::size_t);
RadioStation radio_player_station(std::size_t i){return station_snapshot(i);}
uint8_t radio_player_volume(){return 80;}
static void radio_ui_set_station(unsigned,unsigned,RadioStation){}
static void radio_ui_set_volume(unsigned){}
struct home_profile_t {char city[48],region[48],radio_city[48],country_code[4];};
static std::atomic<bool> s_catalog_cancel,s_radio_active,s_ui_alive,s_catalog_running,s_catalog_installed;
static void *s_catalog_commit=&token;
static bool idle=true,playing,fail_catalog_alloc,cancel_during_wait;
static unsigned queries,installs,allocations;
static void *catalog_calloc(size_t n,size_t s){allocations++;assert(idle);return fail_catalog_alloc?nullptr:std::calloc(n,s);}
void radio_player_set_playing(bool value){playing=value;}
bool radio_player_is_playing(){return playing;}
bool radio_player_wait_idle(uint32_t){if(cancel_during_wait)s_catalog_cancel=true;return idle;}
static void home_profile_get(home_profile_t*p){*p={};}
static std::atomic<voice_intent::Request *> s_voice{nullptr};
static RadioLocation asked;
static std::string voice_filter;
static int chosen=-1;
std::size_t radio_catalog_discover_location(const RadioLocation &preferred,RadioStation*out,std::size_t,RadioLocation*,RadioCatalogCancelled,const char*filter){
 queries++;asked=preferred;voice_filter=filter?filter:"<browse>";out[0]={"北京新闻广播","","",0};out[1]={"北京交通广播","","",0};return 2;}
bool radio_catalog_station_matches(const char*name,const char*query){return name&&query&&std::strstr(name,query);}
std::size_t radio_catalog_search_station(const char*,RadioStation*,std::size_t,RadioLocation*,RadioCatalogCancelled){return 0;}
void radio_player_set_station(size_t index){chosen=static_cast<int>(index);}
static void radio_ui_set_location(const char*){}
static void radio_ui_set_playback(RadioPlaybackState,const char*){}
static radio_library::Menu s_library;
static std::atomic<bool> s_page_cancel,s_play_pending;
namespace phone_relay{static bool active(){return false;}}
static void radio_ui_show_library(const radio_library::View&){}
static int xTaskCreate(void(*)(void*),const char*,unsigned,void*,unsigned,void*){return 0;}
static constexpr int pdPASS=1;
bool radio_catalog_page(const RadioQuery&,RadioDirectoryPage&,RadioCatalogCancelled){return false;}
std::size_t radio_filter_count(RadioFilter){return 34;}
const char*radio_filter_name(RadioFilter,std::size_t){return "";}
std::size_t radio_region_index(const char*,const char*){return 18;}
std::size_t radio_player_station_index(){return s_station_index;}
static unsigned replaced;
bool radio_player_replace_stations(const RadioStation*,size_t){replaced++;return true;}
bool radio_player_replace_stations_resuming(const RadioStation*,size_t){installs++;return true;}
'''
checks = r'''
int main(){
 using namespace audio_workspace;
 assert(acquire(Owner::Muse));assert(!radio_player_init());assert(release(Owner::Muse));
 step=fail_at=0;assert(radio_player_init());unsigned steps=step;
 assert(s_stations==(RadioStation*)radio::stations() && sizeof(RadioStation)*kMaxStations==4180);
 assert(!strcmp(s_stations[0].name,"test"));stopped=false;
 assert(!radio_player_deinit(20) && owner==Owner::Radio && s_stations && audio_live);
 assert(!acquire(Owner::Muse) && !radio_player_init());stopped=true;
 assert(radio_player_deinit(20) && owner==Owner::None && !s_stations && !sync_live && !decoder_live);
 assert(radio_player_deinit(0));
 for(unsigned f=1;f<=steps;f++){
  memset(storage,0x5a,kBytes);step=0;fail_at=f;assert(!radio_player_init());
  assert(owner==Owner::None && !s_stations && !sync_live && !decoder_live && !audio_live);
  for(unsigned i=0;i<radio::kCompressedBytes;i++)assert(aux()[i]==0x5a);
  for(auto p=radio::stations()+4180;p<storage+kBytes;p++)assert(*p==0x5a);
  step=fail_at=0;assert(radio_player_init());assert(radio_player_deinit(10));
 }
 step=fail_at=0;assert(radio_player_init(true));assert(s_finite_stream);
 std::string long_url(kEpisodeUrlBytes - 1, 's');
 long_url.replace(0, 8, "https://");
 const std::string expected = long_url;
 assert(!radio_player_play_episode((long_url + "x").c_str(), 0));
 assert(radio_player_play_episode(long_url.c_str(), 20000));
 long_url[14] = 'x';
 assert(expected == episode_url() && s_station_count == 1 && s_station_index == 0);
 assert(s_episode_offset == 20000 && s_episode_state == RadioPlaybackState::Connecting);
 assert(!radio_player_play_episode(long_url.c_str(), 0) && expected == episode_url());
 assert(*radio::stations() == 0 && radio::stations()[4180] == 0x5a);
 assert(!radio_player_init());assert(radio_player_deinit(0));
 assert(radio_player_init());assert(!s_finite_stream);assert(radio_player_deinit(0));
 // The saved index belongs to the city catalog; presets resume by name only.
 remembered_name="second";assert(radio_player_init()&&s_station_index==1);assert(radio_player_deinit(0));
 remembered_name="城市台";assert(radio_player_init()&&s_station_index==0);assert(radio_player_deinit(0));
 // The last national station is beyond all RAM slots. Replacing the local
 // list keeps it selected; a CDN alias stays at its original city index.
 remembered_name="青海交通音乐";
 assert(radio_player_init());
 assert(s_station_count==2+radio_national::kCount && s_station_index==s_station_count-1);
 assert(!strcmp(station_snapshot(s_station_index).name, remembered_name));
 RadioStation rows[8]={{"本地台","","http://local.test",0},
                       {"北京新闻FM94.5","","https://lhttp-hw.qtfm.cn/live/339/64k.mp3?via=city",945}};
 RadioStation wanted{};std::strcpy(wanted.name,remembered_name);
 assert(install_stations(rows,8,&wanted,nullptr));
 assert(s_station_count==8+radio_national::kCount-1 && s_station_index==s_station_count-1);
 assert(!strcmp(station_snapshot(s_station_index).name, remembered_name));
 assert(!strcmp(station_snapshot(s_station_count).name, "本地台"));
 assert(!strcmp(station_snapshot(8).name,"上海新闻广播"));
 std::strcpy(wanted.name,"北京新闻广播");assert(install_stations(rows,8,&wanted,nullptr) && s_station_index==1);
 // The address outranks a name another station shares.
 std::strcpy(wanted.name,"本地台");std::strcpy(wanted.url,"http://lhttp.qingting.fm/live/339/64k.mp3");
 assert(install_stations(rows,8,&wanted,nullptr) && s_station_index==1);
 assert(!strcmp(station_snapshot(1).name,"北京新闻FM94.5"));
 auto page=std::make_unique<RadioDirectoryPage>();
 page->count=2;
 page->rows[0]={"线上甲","","http://one",0};page->rows[1]={"线上乙","","http://two",0};
 playing=true;
 assert(!radio_player_choose(RadioBank::Online,1,page) && page);
 playing=false;
 assert(!radio_player_choose(RadioBank::Online,2,page) && page);
 assert(radio_player_choose(RadioBank::Online,1,page) && !page && s_station_count==2);
 assert(!strcmp(station_snapshot(1).name,"线上乙") && !strcmp(station_snapshot(2).name,"线上甲"));
 assert(radio_player_local_count()==8 && !strcmp(radio_player_local_station(0).name,"本地台"));
 assert(radio_player_choose(RadioBank::Featured,0,page) && chosen==1 && !s_lineup.online);
 assert(!strcmp(station_snapshot(s_station_index).name,"北京新闻FM94.5"));
 assert(radio_player_choose(RadioBank::Local,0,page) && chosen==0 && s_station_count==107);
 chosen=-1;
 // A station found online resumes with its address, after a restart and after
 // the city search replaces the list, with the recent stations around it.
 const RadioStation online={"县城之声","在线电台","http://lhttp.qtfm.cn/live/5022079/64k.mp3",979},
                    earlier={"昨天的台","在线电台","http://earlier.test/live",0};
 RadioDirectoryPage history{};radio_recent::insert_first(history,online);radio_recent::insert_first(history,earlier);
 uint8_t blob[radio_recent::kBytes];nvs_set_blob(0,"recent",blob,radio_recent::pack(history,blob,sizeof(blob)));
 save_station(online);
 assert(radio_player_deinit(0));
 assert(radio_player_init() && s_lineup.online && s_station_count==4 && s_station_index==0);
 assert(!strcmp(station_snapshot(0).name,"县城之声") && radio_recent::same(station_snapshot(0),online));
 assert(!strcmp(station_snapshot(1).name,"昨天的台") && radio_player_local_count()==2);
 assert(!strcmp(station_snapshot(2).name,"test") && !strcmp(station_snapshot(3).name,"second"));  // local stations fill the list
 RadioStation saved;assert(load_station(saved) && radio_recent::same(saved,online) && saved.frequency_decihz==979);
 assert(install_stations(rows,8,&saved,nullptr) && !strcmp(station_snapshot(s_station_index).name,"县城之声") && radio_player_local_count()==8 && s_station_count==5);  // blank fixture rows collapse into one
 // Only a station heard long enough joins the list, and only once per listen.
 nvs_writes=0;s_generation=7;s_heard_generation=6;radio_player_remember_heard();assert(!nvs_writes);
 s_station_index=1;s_heard_generation=7;radio_player_remember_heard();radio_player_remember_heard();
 assert(nvs_writes==0 && !s_heard_generation);  // already the latest
 s_station_index=0;s_heard_generation=7;radio_player_remember_heard();radio_player_remember_heard();
 assert(nvs_writes==1 && !strcmp(radio_player_recent()->rows[0].name,"县城之声") && radio_player_recent()->count==2);
 // A damaged record falls back to the name older firmware saved.
 nvs["last"].resize(5);remembered_name="second";
 assert(radio_player_deinit(0) && radio_player_init() && !s_lineup.online && s_station_index==1);
 nvs.clear();
 assert(radio_player_deinit(0));
 remembered_name=nullptr;
 s_radio_active=s_ui_alive=s_catalog_running=s_play_pending=true;idle=false;
 catalog_worker(nullptr);assert(!queries && !allocations && playing && !s_catalog_running);
 s_catalog_running=s_play_pending=true;idle=true;cancel_during_wait=true;
 catalog_worker(nullptr);assert(!queries && !allocations && !playing && !s_catalog_running);
 s_catalog_cancel=false;cancel_during_wait=false;s_catalog_running=s_play_pending=true;fail_catalog_alloc=true;
 catalog_worker(nullptr);assert(!queries && playing && !s_catalog_running && !s_catalog_installed);
 fail_catalog_alloc=false;s_catalog_running=s_play_pending=true;catalog_worker(nullptr);
 assert(queries==1 && installs==1 && playing && !s_catalog_running && s_catalog_installed && chosen==-1);
 assert(s_library.home_region==18);
 // A voice request replaces the profile city once and picks the named station.
 s_catalog_installed=false;
 auto *voice=new voice_intent::Request{};std::strcpy(voice->name,"北京");std::strcpy(voice->detail,"交通");
 s_voice=voice;s_catalog_running=true;catalog_worker(nullptr);
 assert(!strcmp(asked.city,"北京") && !strcmp(asked.country_code,"CN") && chosen==1 && !s_voice && voice_filter=="交通");
 voice=new voice_intent::Request{};std::strcpy(voice->name,"广东");s_voice=voice;s_catalog_running=true;s_catalog_installed=false;
 catalog_worker(nullptr);assert(!strcmp(asked.city,"广东") && chosen==0 && !s_voice && replaced==2);
 // A station picked by hand during the search keeps playing.
 voice=new voice_intent::Request{};std::strcpy(voice->name,"广东");s_voice=voice;s_catalog_running=s_catalog_installed=true;chosen=-1;
 catalog_worker(nullptr);assert(chosen==-1 && !s_voice && replaced==2);
 // Paused on the station page: the list arrives, the sound does not.
 s_library.open(2);s_catalog_running=true;s_catalog_installed=false;s_play_pending=false;playing=false;
 catalog_worker(nullptr);assert(s_catalog_installed && !playing);s_library={};
 chosen=-1;s_catalog_running=true;catalog_worker(nullptr);assert(!asked.city[0] && chosen==-1);
 puts("Radio shared stations: ownership, init failure, stop timeout, reuse; catalog timeout/cancel/OOM admission, once per session, voice city/station: PASS");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'radio.cpp'
    path.write_text(prelude + player + catalog.replace('std::calloc(', 'catalog_calloc(') + checks)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I', str(ROOT / 'tests/registry_mocks'),
                    '-I', str(ROOT / 'components/bsp/include'), '-I', str(ROOT / 'main'),
                    str(path), '-o', str(path.with_suffix(''))], check=True)
    subprocess.run([str(path.with_suffix(''))], check=True)
