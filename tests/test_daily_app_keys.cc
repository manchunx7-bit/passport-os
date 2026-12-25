/* Offline device-app key tests. Run from the repository root in Bash.

   To prepare LVGL once, use the project's installed ESP-IDF component.
   Skip this block when L, V and A already name the host configuration directory,
   matching LVGL directory and archive.

   V="$PWD/managed_components/lvgl__lvgl"
   L=$(mktemp -d)
   sed -e '/^#if 0 .*Set this to "1"/s/^#if 0/#if 1/' \
       -e '/#define LV_MEM_SIZE /s/64 \* 1024U/1024 * 1024U/' \
       -e 's/^#define LV_FONT_MONTSERRAT_20 0/#define LV_FONT_MONTSERRAT_20 1/' \
       "$V/lv_conf_template.h" > "$L/lv_conf.h"
   cmake -S "$V" -B "$L/build" -G Ninja -DLV_BUILD_CONF_DIR="$L" \
       -DCONFIG_LV_BUILD_DEMOS=OFF -DCONFIG_LV_BUILD_EXAMPLES=OFF -DCONFIG_LV_USE_THORVG_INTERNAL=OFF
   cmake --build "$L/build" --target lvgl --parallel 6
   A="$L/build/lib/liblvgl.a"

   D=$(mktemp -d)
   flags=(-ffunction-sections -fdata-sections -DLV_CONF_INCLUDE_SIMPLE -I"$L" -I"$V"
          -Itests/reminder_mocks -Imain -Imain/ui -Imain/fonts)
   for f in main/fonts/{buddy_font_16,ui_digits_32,ui_soft_channel}.c main/ui/{ui_pixel,ui_soft,ui_soft_fill}.c \
            main/apps/podcast/tape_art.c; do
       cc -O1 "${flags[@]}" -c "$f" -o "$D/$(basename "$f").o"
   done
   c++ -std=c++20 -g -fsanitize=address,undefined "${flags[@]}" -Icomponents/bsp/include \
       -Itests/pomodoro_mocks tests/test_daily_app_keys.cc "$D"/*.c.o \
       "$A" -Wl,--gc-sections -lm -o "$D/app-keys"
   "$D/app-keys"
*/
#include "platform.h"  // in-memory NVS and monotonic clock from reminder_mocks
#include "wifi_manager.h"
#include <cstdlib>
#include <cstdio>
#include <new>
#include <string_view>

static bool fail_next_array;
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
    if (fail_next_array) { fail_next_array = false; return nullptr; }
    try { return ::operator new[](size); }
    catch (const std::bad_alloc &) { return nullptr; }
}

// Drive queued catalog tasks by hand so a failed request, Back, and completion
// can be interleaved without sleeping or touching the network.
constexpr int NVS_READONLY = 1, pdPASS = 1;
static void (*worker)(void *);
static void *worker_arg;
static int xTaskCreate(void (*run)(void *), const char *, int, void *arg, int, void *) {
    assert(!worker);
    worker = run;
    worker_arg = arg;
    return pdPASS;
}
static void vTaskDelete(void *) {}

#include "apps/reminders/reminder_core.cc"
#include "apps/reminders/reminder_service.cc"
uint8_t settings_get_alert_volume(bool reminder){assert(reminder);return 30;}
#include "apps/lists/list_service.cc"
#include "apps/reminders/app_reminders.cc"
#include "apps/lists/app_lists.cc"
#include "apps/podcast/app_podcast.cc"
#include "apps/audiobook/app_audiobook.cc"

static passport_app_id_t foreground = APP_ID_LAUNCHER;
static unsigned switches, lock_depth;
static bool catalog_ok = true, page_ok = true, playing;
static unsigned discoveries, plays;
static uint32_t requested_album;
static std::vector<unsigned> requested_pages;
static std::string played_url;
static uint8_t volume = 50;
static lv_obj_t *idle_screen;
static uint32_t flushed_px;

bool bsp_lvgl_lock(int) { ++lock_depth; return true; }
void bsp_lvgl_unlock() { assert(lock_depth); --lock_depth; }
int bsp_battery_soc() { return 80; }
int time_sync_tz_offset_sec() { return 0; }
passport_app_id_t app_registry_get_active() { return foreground; }
bool app_registry_screen_is_on() { return true; }
bool app_registry_wake_for_notice() { return true; }
void app_registry_keep_awake() {}
void app_registry_switch_to(passport_app_id_t id) { ++switches; foreground = id; }
void power_off(const char *) { std::abort(); }
voice_intent::Request voice_intent::take(passport_app_id_t) { return {}; }

bool podcast::discover(Discovery, const char *, const std::atomic<bool> &cancel, ProgramList &out) {
    ++discoveries;
    if (cancel || !catalog_ok) return false;
    out.count = 2;
    for (unsigned i = 0; i < out.count; ++i) {
        out.items[i].id = 10 + i;
        out.items[i].tracks = 6;
        std::snprintf(out.items[i].title, sizeof(out.items[i].title), "频道%u", i + 1);
    }
    return true;
}
bool podcast::fetch_page(uint32_t album, unsigned page, const std::atomic<bool> &cancel, Page &out) {
    requested_album = album;
    requested_pages.push_back(page);
    if (cancel || !page_ok) return false;
    assert((album == 10 || album == 11) && (page == 1 || page == 2));
    out.total = 6;
    out.count = kPageSize;
    for (unsigned i = 0; i < kPageSize; ++i) {
        auto &ep = out.episodes[i];
        ep.id = (page - 1) * kPageSize + i + 1;
        ep.duration = 60;
        std::snprintf(ep.title, sizeof(ep.title), "第%u集", ep.id);
        ep.url = std::make_unique<char[]>(16);
        std::snprintf(ep.url.get(), 16, "track-%u", ep.id);
    }
    return true;
}
const char *podcast::recommended_theme_name() { return "推荐"; }
unsigned podcast::match_book(const ProgramList &p, const char *) { return p.count; }
unsigned podcast::match_program(const ProgramList &p, const char *) { return p.count; }
bool radio_player_init(bool) { return true; }
bool radio_player_deinit(uint32_t) { playing = false; return true; }
void radio_player_set_network(bool) {}
bool radio_player_wait_idle(uint32_t) { return !playing; }
bool radio_player_is_playing() { return playing; }
void radio_player_set_playing(bool on) { playing = on; }
void radio_player_set_volume(uint8_t level) { volume = level; }
uint8_t radio_player_volume() { return volume; }
EpisodePlayback radio_player_episode() {
    return {playing ? RadioPlaybackState::Playing : RadioPlaybackState::Stopped, 0, 0};
}
void radio_player_episode_levels(uint8_t out[kEpisodeMeterBars]) { std::fill_n(out, kEpisodeMeterBars, 0); }
bool radio_player_play_episode(const char *url, uint32_t) {
    assert(!playing);
    played_url = url;
    ++plays;
    playing = true;
    return true;
}

static void tick(unsigned ms = 1100) {
    monotonic_us += int64_t(ms) * 1000;
    lv_tick_inc(ms);
    lv_timer_handler();  // invokes the timer registered by the actual app's start hook
}
// The once-a-second check must not repaint a page on which nothing changed.
static void stays_still() {
    tick();
    tick();
    flushed_px = 0;
    for (int i = 0; i < 3; ++i) tick();
    if (flushed_px) std::printf("idle page repainted %u px\n", unsigned(flushed_px));
    assert(!flushed_px);
}
static void finish_request() {
    assert(worker);
    auto run = worker;
    worker = nullptr;
    run(worker_arg);
    tick();
}
static void press(const passport_app_t &app, uint8_t key, app_btn_event_t event = BTN_EVT_CLICK) {
    app.on_key(key, event, 0);
    assert(!lock_depth);
}
static void stop(const passport_app_t &app) {
    if (app.prepare_stop) assert(app.prepare_stop());
    lv_screen_load(idle_screen);
    app.stop();
    assert(!worker && !lock_depth);
}
static lv_obj_t *find_label(lv_obj_t *obj, std::string_view text) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return nullptr;
    if (lv_obj_check_type(obj, &lv_label_class) && text == lv_label_get_text(obj)) return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        if (auto *found = find_label(lv_obj_get_child(obj, i), text)) return found;
    }
    return nullptr;
}
static void see(const char *text) {
    auto *screen = lv_screen_active();
    lv_obj_update_layout(screen);
    auto *label = find_label(screen, text);
    if (!label) std::fprintf(stderr, "Missing visible label: %s\n", text);
    assert(label);
    const auto *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    assert(passport::ssid_display(text, font) == text);  // every glyph exists in the displayed font
    lv_point_t size;
    lv_text_get_size(&size, text, font, lv_obj_get_style_text_letter_space(label, LV_PART_MAIN), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    assert(size.x <= lv_obj_get_content_width(label));
}

static void test_reminders() {
    const auto &app = g_reminders_app;
    disk.clear();
    reminders::initialize();
    fail_next_array = true;  // reminder rows have a nothrow allocation; an empty database is a different screen
    app.start();
    see("请退出后重试");
    press(app, BSP_BTN_OK);
    assert(!fail_next_array && !switches && !app.on_back());
    stop(app);
    app.start();
    see("确定打开小智");
    press(app, BSP_BTN_DOWN);
    assert(!switches);
    press(app, BSP_BTN_OK);
    assert(switches == 1 && foreground == APP_ID_XIAOZHI);
    uint32_t id;
    const char *err = nullptr;
    const auto due = time(nullptr) + 600;
    assert(reminders::create("喝水", due, &id, &err));
    tick();
    press(app, BSP_BTN_OK);
    see("确定标记完成 · 下键删除");
    press(app, BSP_BTN_DOWN);
    press(app, BSP_BTN_UP);
    see("确定标记完成 · 下键删除");
    press(app, BSP_BTN_OK);
    auto revision = reminders::revision();
    press(app, BSP_BTN_OK);
    see("确定返回列表 · 下键删除");
    fail_write = true;
    press(app, BSP_BTN_OK);
    see("全部提醒");
    assert(reminders::revision() == revision);
    press(app, BSP_BTN_OK);
    press(app, BSP_BTN_DOWN);
    see("确定删除 · 上键取消");
    press(app, BSP_BTN_OK);
    see("保存失败，请重试");
    see("确定删除 · 上键取消");
    press(app, BSP_BTN_UP);
    see("确定返回列表 · 下键删除");
    assert(!find_label(lv_screen_active(), "保存失败，请重试"));
    fail_write = false;
    press(app, BSP_BTN_DOWN);
    assert(app.on_back());
    press(app, BSP_BTN_OK);
    see("确定返回列表 · 下键删除");
    press(app, BSP_BTN_DOWN);
    press(app, BSP_BTN_OK);
    see("还没有提醒");
    assert(!app.on_back());

    reminders::RepeatRule rule{};
    assert(reminders::make_rule(127, due, 0, &rule));
    assert(reminders::create_repeating("散步", due, rule, &id, &err));
    tick();
    see("散步");
    stays_still();
    press(app, BSP_BTN_OK);
    see("确定完成本次 · 下键删除");
    stays_still();
    // Another client advances the occurrence before the next screen refresh.
    assert(reminders::change(id, false, 0, &err));
    revision = reminders::revision();
    press(app, BSP_BTN_OK);
    assert(reminders::revision() == revision);
    press(app, BSP_BTN_DOWN);
    see("删除整个重复提醒？");
    assert(reminders::change(id, false, 0, &err));
    tick();
    see("确定完成本次 · 下键删除");
    press(app, BSP_BTN_OK);
    reminders::Record r{};
    assert(reminders::get(id, &r) && r.status == reminders::Status::Pending && r.due == due + 3*86400);
    stop(app);
    std::puts("PASS reminders: done/return, delete/cancel/retry, stale recurring occurrence");
}

static void test_lists() {
    const auto &app = g_lists_app;
    disk.clear();
    lists::initialize();
    uint32_t home, work;
    const char *err = nullptr;
    const char *items[] = {"牛奶", "米"};
    assert(lists::create("买菜", items, 2, &home, &err));
    assert(lists::create("工作", items, 2, &work, &err));
    app.start();
    stays_still();
    press(app, BSP_BTN_DOWN);
    press(app, BSP_BTN_OK);
    stays_still();
    press(app, BSP_BTN_DOWN);
    press(app, BSP_BTN_OK);
    see("米");
    stays_still();
    press(app, BSP_BTN_OK);  // mark, then reopen to undo on the same row
    press(app, BSP_BTN_OK);
    see("确定改为待完成 · 下键删除");
    press(app, BSP_BTN_OK);
    assert(app.on_back());
    see("2 / 2");              // returning to catalog keeps '工作'
    press(app, BSP_BTN_OK);
    see("工作");
    press(app, BSP_BTN_OK);
    press(app, BSP_BTN_DOWN);
    see("确定删除 · 上键取消");
    press(app, BSP_BTN_UP);
    see("确定标记完成 · 下键删除");
    press(app, BSP_BTN_DOWN);
    lists::List list{};
    assert(lists::read(work, &list, &err));
    assert(lists::modify(work, list.revision, lists::Action::Delete, 0, nullptr, -1, nullptr, 0, &err));
    tick();  // the open list disappears during delete confirmation
    press(app, BSP_BTN_OK);
    press(app, BSP_BTN_OK);
    see("确定标记完成 · 下键删除");
    press(app, BSP_BTN_OK);
    assert(lists::read(home, &list, &err) && list.count == 2 && list.items[0].done);
    press(app, BSP_BTN_OK);
    press(app, BSP_BTN_DOWN);
    assert(app.on_back());
    press(app, BSP_BTN_OK);
    see("确定改为待完成 · 下键删除");
    press(app, BSP_BTN_DOWN);
    press(app, BSP_BTN_OK);
    assert(lists::read(home, &list, &err) && list.count == 1 && !std::strcmp(list.items[0].text, "米"));
    assert(app.on_back() && !app.on_back());
    stop(app);
    std::puts("PASS lists: toggle/undo, return focus, cancel, external delete and target identity");
}

static void test_media(const passport_app_t &app) {
    const bool book = app.id == APP_ID_AUDIOBOOK;
    disk.clear();
    discoveries = plays = 0;
    requested_pages.clear();
    app.start();
    catalog_ok = false;
    press(app, BSP_BTN_OK);
    finish_request();
    see(book ? "书目获取失败，按确定重试" : "节目获取失败，按确定重试");
    catalog_ok = true;
    press(app, BSP_BTN_OK);
    finish_request();
    stays_still();              // a list that keeps repainting holds the lock and drops keys
    press(app, BSP_BTN_DOWN);  // second album stays selected on refresh failure
    catalog_ok = false;
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    finish_request();
    see("刷新失败 · 长按上键重试");
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    finish_request();
    assert(discoveries == 4 && requested_pages.empty());
    press(app, BSP_BTN_OK);
    page_ok = false;
    finish_request();
    assert(requested_album == 11);
    see(book ? "章节获取失败，按确定重试" : "列表获取失败，按确定重试");
    page_ok = true;
    press(app, BSP_BTN_OK);
    finish_request();
    stays_still();
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    assert(!worker);            // no page before page 1
    press(app, BSP_BTN_DOWN);   // second track
    page_ok = false;
    press(app, BSP_BTN_DOWN, BTN_EVT_LONG);
    press(app, BSP_BTN_OK);     // queued request consumes no playback action
    finish_request();
    see("翻页失败 · 长按下键重试");
    assert(!plays && requested_pages.back() == 2);
    page_ok = true;
    press(app, BSP_BTN_DOWN, BTN_EVT_LONG);
    finish_request();
    see("第4集");
    press(app, BSP_BTN_DOWN, BTN_EVT_LONG);
    assert(!worker);            // last page
    page_ok = false;
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    finish_request();
    see("翻页失败 · 长按上键重试");
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    finish_request();
    assert((requested_pages == std::vector<unsigned>{1, 1, 2, 2, 1, 1}));
    press(app, BSP_BTN_DOWN);   // navigating deliberately dismisses the old error
    assert(!find_label(lv_screen_active(), "翻页失败 · 长按上键重试"));
    press(app, BSP_BTN_OK);
    assert(playing && played_url == "track-5" && plays == 1);
    press(app, BSP_BTN_UP);
    assert(volume == 55);
    press(app, BSP_BTN_DOWN);
    assert(volume == 50);
    press(app, BSP_BTN_OK);
    assert(!playing && plays == 1);
    press(app, BSP_BTN_OK);
    assert(playing && plays == 2 && played_url == "track-5");
    assert(app.on_back());      // asynchronous player teardown; OK cannot restart it
    press(app, BSP_BTN_OK);
    tick();
    assert(!playing && plays == 2);
    see("第5集");
    page_ok = true;
    press(app, BSP_BTN_UP, BTN_EVT_LONG);
    assert(worker && app.on_back());
    finish_request();           // late completion after Back must leave us on album list
    assert(plays == 2);
    see("频道2");
    assert(app.on_back() && !app.on_back());
    stop(app);
    std::printf("PASS %s: empty/cached retry, both page edges, play/pause/resume, volume, Back during fetch\n", app.en_name);
}

int main(int argc, char **argv) {
    lv_init();
    auto *display = lv_display_create(240, 320);
    static uint16_t draw_buffer[240 * 16];
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, draw_buffer, nullptr, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *a, uint8_t *) {
        flushed_px += lv_area_get_size(a);
        lv_display_flush_ready(d);
    });
    idle_screen = lv_screen_active();
    const std::string_view only = argc > 1 ? argv[1] : "";
    if (argc > 2 || !(only.empty() || only == "reminders" || only == "lists" ||
                      only == "podcast" || only == "audiobook")) {
        std::fputs("Expected reminders, lists, podcast or audiobook\n", stderr);
        lv_deinit();
        return 2;
    }
    if (only.empty() || only == "reminders") test_reminders();
    if (only.empty() || only == "lists") test_lists();
    if (only.empty() || only == "podcast") {
        for (auto theme : {UI_THEME_CLASSIC, UI_THEME_DAY, UI_THEME_NIGHT}) {
            ui_theme_set(theme);
            test_media(g_podcast_app);
        }
        ui_theme_set(UI_THEME_CLASSIC);
    }
    if (only.empty() || only == "audiobook") test_media(g_audiobook_app);
    lv_deinit();
    return 0;
}
