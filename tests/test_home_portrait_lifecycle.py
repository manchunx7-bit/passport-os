"""Exercise production portrait allocation, rendering fallback, refresh and release."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'main/apps/home/app_home.cc').read_text()
read = source[source.index('esp_err_t read_portrait'):source.index('// 显示用 A8')]
apply = source[source.index('void apply_avatar'):source.index('// ---- 天气像素图标:')]
expand = source[source.index('void expand_portrait'):source.index('void apply_avatar')]
cleanup = source[source.index('    if (s_portrait_pixels != nullptr)', source.index('void home_stop()')):
                 source.index('    ESP_LOGI(kTag, "Home app stopped', source.index('void home_stop()'))]
prelude = r'''
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <set>
#include "apps/home/home_portrait.h"
#define LV_COLOR_FORMAT_A8 1
#define LV_COLOR_FORMAT_I4 2
#define LV_COLOR_FORMAT_RGB565 3
#define LV_OBJ_FLAG_HIDDEN 1
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NOT_FOUND -2
#define ESP_ERR_NO_MEM -3
#define ESP_LOGW(...) ((void)0)
#define kPortraitBg 0x16171au
using esp_err_t=int;
static uint8_t *s_portrait_packed,*s_portrait_pixels;
static struct {struct {int cf,stride;}header;size_t data_size;const void *data;}s_portrait_dsc;
static bool s_portrait_rgb565;
static int image,placeholder;
static void *s_avatar_img=&image,*s_portrait_ph=&placeholder;
static const void *displayed;
static bool hidden=true,fail_read;
static int allocations,fail_at,version=1;
static std::set<void*>live;
static void *allocate(size_t n){if(++allocations==fail_at)return nullptr;void*p=malloc(n);assert(p);live.insert(p);return p;}
static void release(void*p){if(p){assert(p!=displayed);assert(live.erase(p)==1);free(p);}}
static int home_profile_read_avatar_rgb565(uint8_t*p,size_t n,uint32_t bg){assert(n==HOME_PORTRAIT_RGB565_BYTES&&bg==kPortraitBg);if(fail_read)return ESP_FAIL;memset(p,0x3c,n);return ESP_OK;}
static int home_profile_read_avatar(uint8_t*p,size_t n){assert(n==HOME_AVATAR_MAX_BYTES);if(fail_read)return ESP_FAIL;memset(p,0,n);p[4]=version;return ESP_OK;}
static void lv_image_set_src(void*,const void*p){displayed=p;}
static void lv_image_cache_drop(const void*){}
static void lv_obj_set_style_image_recolor(void*,int,int){}
static int lv_color_hex(int v){return v;}
static void lv_obj_clear_flag(void*p,int){if(p==s_avatar_img)hidden=false;}
static void lv_obj_add_flag(void*p,int){if(p==s_avatar_img)hidden=true;}
using lv_color32_t=uint32_t;
constexpr int LV_OPA_COVER=255;
static uint32_t lv_color_to_32(uint32_t color,uint8_t opacity){return color|(uint32_t(opacity)<<24);}
uint32_t ui_theme_portrait_color(uint8_t tone){return tone;}
uint32_t ui_theme_portrait_subject_color(uint8_t tone){return tone;}
#define malloc allocate
#define free release
'''
checks = r'''
int main(){
 size_t file_size=HOME_AVATAR_BYTES;
 assert(read_portrait(0)==ESP_FAIL && !allocations);apply_avatar(false);assert(hidden);
 fail_at=1;assert(read_portrait(file_size)==ESP_ERR_NO_MEM);apply_avatar(false);assert(hidden&&!displayed);
 fail_at=0;assert(read_portrait(file_size)==ESP_OK);fail_at=allocations+1;
 apply_avatar(true);assert(hidden&&!displayed&&live.size()==1);
 fail_at=0;apply_avatar(true);assert(!hidden&&s_portrait_dsc.data==s_portrait_pixels&&live.size()==2);
 int before=allocations;assert(read_portrait(file_size)==ESP_OK);apply_avatar(true);assert(allocations==before);
 version=0;assert(read_portrait(file_size)==ESP_OK);apply_avatar(true);assert(!hidden&&s_portrait_dsc.data_size==HOME_PORTRAIT_PIXELS&&live.size()==2);
 fail_read=true;apply_avatar(read_portrait(file_size)==ESP_OK);assert(hidden&&!displayed);
 cleanup();assert(!s_portrait_pixels&&!s_portrait_packed&&!s_portrait_dsc.data&&live.empty());
 cleanup();fail_read=false;version=1;assert(read_portrait(file_size)==ESP_OK);apply_avatar(true);
 lv_image_set_src(s_avatar_img,nullptr);cleanup();assert(live.empty());
 // PT37 RGB565 streaming path: single buffer, OOM/read failure, switch PT36<->PT37, clean release.
 file_size=HOME_AVATAR_RGB565_BYTES;fail_at=allocations+1;assert(read_portrait(file_size)==ESP_ERR_NO_MEM);assert(!s_portrait_pixels&&live.empty());
 fail_at=0;fail_read=true;assert(read_portrait(file_size)==ESP_FAIL);assert(!s_portrait_pixels&&live.empty());
 fail_read=false;assert(read_portrait(file_size)==ESP_OK);apply_avatar(true);
 assert(!hidden&&s_portrait_dsc.header.cf==LV_COLOR_FORMAT_RGB565&&s_portrait_dsc.data_size==HOME_PORTRAIT_RGB565_BYTES&&!s_portrait_packed&&live.size()==1);
 file_size=HOME_AVATAR_COLOR_BYTES;lv_image_set_src(s_avatar_img,nullptr);assert(read_portrait(file_size)==ESP_OK);
 home_portrait_init_color_header(s_portrait_packed,0,80);
 for(size_t i=0;i<HOME_PORTRAIT_PIXELS/2;i++)s_portrait_packed[HOME_AVATAR_INDEX_OFFSET+i]=(uint8_t)(i*53+7);
 apply_avatar(true);
 const uint32_t *palette=reinterpret_cast<const uint32_t*>(s_portrait_pixels);
 assert(palette[0]==0);
 for(size_t i=1;i<16;i++)assert(palette[i]==0xff000000u);
 for(size_t i=0;i<HOME_PORTRAIT_PIXELS;i++){
    const uint8_t packed=s_portrait_pixels[64+i/2];
    assert(((packed>>(i%2?0:4))&15)==home_portrait_color_index(s_portrait_packed,i));
 }
 assert(!hidden&&s_portrait_dsc.header.cf==LV_COLOR_FORMAT_I4&&s_portrait_dsc.data_size==HOME_PORTRAIT_I4_BYTES&&live.size()==2);
 file_size=HOME_AVATAR_RGB565_BYTES;lv_image_set_src(s_avatar_img,nullptr);assert(read_portrait(file_size)==ESP_OK);apply_avatar(true);
 assert(!hidden&&s_portrait_dsc.header.cf==LV_COLOR_FORMAT_RGB565&&!s_portrait_packed&&live.size()==1);
 lv_image_set_src(s_avatar_img,nullptr);cleanup();assert(!s_portrait_pixels&&!s_portrait_packed&&!s_portrait_dsc.data&&!s_portrait_rgb565&&live.empty());
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'home.cpp'
    path.write_text(prelude + read + expand + apply + '\nstatic void cleanup(){\n' + cleanup + '}\n' + checks)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I'+str(ROOT/'main'), str(path), '-o', str(path.with_suffix(''))], check=True)
    subprocess.run([str(path.with_suffix(''))], check=True)
print('Home portrait: absent/OOM/read failure, refresh/reformat, release and re-entry: PASS')
