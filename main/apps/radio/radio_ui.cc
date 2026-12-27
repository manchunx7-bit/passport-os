#include "radio_ui.h"
#include "radio_national.h"
#include "radio_library.h"
#include "radio_presets.h"

#include "radio_display_settings.h"
#include "radio_sleep_timer.h"
#include "phone_relay/phone_relay.h"
#include "bsp_battery.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "app_fonts.h"
#include "ui_pixel.h"
#include "ui/pixel_scene.h"
#include "ui/ui_soft_scene.h"
#include "ui/ssid_text.h"
#include "apps/home/home_clock.h"
#include "launcher/app_registry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include "app_locale.h"

namespace {

// 2026-09-13 深夜:应用户要求换回"夜间座舱"深色主题(天空蓝+纸面板观感杂乱)。
// 全部颜色走下面常量,换主题只动这里;琥珀强调是收音机的"电台橙"。
#define kBackground (UI_BG)   // 深夜蓝黑底
#define kPanel (UI_SURFACE)        // 面板
#define kPanelSoft (UI_SURFACE_ALT)    // 次级面板(电平条/音量条底)
#define kGrid (UI_BORDER)         // 刻度/描边
#define kText (UI_TEXT)         // 主文字(冷白)
#define kMuted (UI_TEXT_DIM)        // 次级文字
#define kAmber (UI_AMBER)        // 琥珀强调(指针/频率/CH 号)
#define kAmberSoft (UI_SURFACE_ALT)    // 亮琥珀(选中)
#define kGreen (UI_GRASS)
#define kRed (UI_RED)

// Dial geometry. The scale spans 88-108 MHz, the band used by Chinese FM
// broadcasting, so a real frequency maps onto it directly.
constexpr int kDialBandLow = 870;    // Match catalog's 87.0-108.0 MHz band.
constexpr int kDialBandHigh = 1080;  // 108.0 MHz in tenths
constexpr int kDialTrackLeft = 16;
constexpr int kDialTrackRight = 198;
constexpr int kDialNeedleWidth = 3;
constexpr int kSoftNeedleHalf = 10;  // the soft needle carries a glow around its stem
constexpr int kDialNeedleHome = (kDialTrackLeft + kDialTrackRight) / 2;
constexpr std::size_t kMeterCount = 18;
constexpr std::size_t kWifiVisibleRows = 6;
constexpr std::size_t kWifiMaxKeys = 35;
constexpr uint16_t kVideoWidth = 240;
constexpr uint16_t kVideoHeight = 320;
constexpr uint16_t kJpegMcuHeight = 16;
constexpr uint8_t kMaxVideoScale = 2;
constexpr std::size_t kJpegWorkSize = 4096;

enum class Page {
    Main,
    Library,
    Settings,
    Config,
    WifiList,
    WifiKeyboard,
    WifiConnecting,
    EasterEgg,
    Phone,
};

lv_obj_t *s_screen;
lv_timer_t *s_ui_timer;
lv_obj_t *s_main_group;
lv_obj_t *s_station_number;
lv_obj_t *s_station_name;
lv_obj_t *s_station_description;
lv_obj_t *s_play_icon;
lv_obj_t *s_main_hint;
lv_obj_t *s_status;
lv_obj_t *s_location;
lv_obj_t *s_clock;
ui_pixel_battery_t s_battery = {nullptr, nullptr};
lv_obj_t *s_sleep_timer;
lv_obj_t *s_wifi_bars[3];
lv_obj_t *s_meter;
lv_obj_t *s_volume_value;
lv_obj_t *s_volume_bar;
lv_obj_t *s_settings_rows[8];
lv_obj_t *s_settings_labels[8];
lv_obj_t *s_pair_dot;
lv_obj_t *s_dial_needle;
lv_obj_t *s_dial_glow;
lv_obj_t *s_dial_readout;
// 日光 / 静夜 only; null on the pages of the other themes.
lv_obj_t *s_status_dot;
lv_obj_t *s_dial_tenths;
lv_obj_t *s_dial_net;
lv_obj_t *s_grille;
uint8_t s_grille_ring;
lv_obj_t *s_wifi_state;
lv_obj_t *s_wifi_list_hint;
lv_obj_t *s_wifi_row_box[kWifiVisibleRows];
lv_obj_t *s_wifi_row_ssid[kWifiVisibleRows];
lv_obj_t *s_wifi_row_bars[kWifiVisibleRows][3];
lv_obj_t *s_wifi_keyboard_network;
lv_obj_t *s_wifi_password_mask;
lv_obj_t *s_wifi_keyboard_status;
lv_obj_t *s_easter_message;
WifiKeyboardPage s_wifi_drawn_page;
std::size_t s_wifi_drawn_key = kWifiMaxKeys; // kWifiMaxKeys: nothing drawn yet
lv_obj_t *s_phone_status;
lv_obj_t *s_phone_station;
lv_obj_t *s_wifi_key_label[kWifiMaxKeys];
uint8_t *s_jpeg_work;
uint16_t *s_video_stripe;
bool s_video_color_pending;

struct DirectJpegContext {
    const uint8_t *data;
    std::size_t size;
    std::size_t position;
    uint16_t source_width;
    uint16_t source_height;
    uint8_t scale;
    bool failed;
};

Page s_page = Page::Main;
bool s_network_connected;
uint8_t s_volume = 55;
RadioSettingsPage s_settings_page = RadioSettingsPage::Menu;
std::size_t s_settings_selected;
std::size_t s_settings_row_count;
std::size_t s_station_index;
std::size_t s_station_count = 1;
char s_station_name_text[64] = "清晨音乐";
char s_station_description_text[96] = PASSPORT_TR("轻松音乐 · 网络直播", "輕鬆音樂 · 網路直播");
char s_network_detail[64] = PASSPORT_TR("等待网络", "等待網路");
char s_location_text[48] = "NATIONAL";
char s_playback_detail[64] = PASSPORT_TR("准备播放", "準備播放");
RadioPlaybackState s_playback_state = RadioPlaybackState::Stopped;
bool s_phone_wait_shown = false;
portMUX_TYPE s_meter_lock = portMUX_INITIALIZER_UNLOCKED;
uint8_t s_pending_levels[kMeterCount]{};
uint8_t s_drawn_levels[kMeterCount]{};
uint8_t s_animation;
uint32_t s_battery_ticks;
uint32_t s_clock_tick;
uint32_t s_last_sleep_seconds = UINT32_MAX;
uint32_t s_volume_until;
uint16_t s_station_frequency;
int32_t s_needle_x = kDialNeedleHome;

bool drain_video_color_transfers() {
    if (!bsp_display_io()) return true;
    const esp_err_t result =
        esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, nullptr, 0);
    if (result != ESP_OK) {
        ESP_LOGE("radio_ui", "Panel color drain failed: %s",
                 esp_err_to_name(result));
        return false;
    }
    return true;
}

std::size_t direct_jpeg_input(JDEC *decoder, uint8_t *buffer,
                              std::size_t requested) {
    auto *context = static_cast<DirectJpegContext *>(decoder->device);
    if (!context || context->position >= context->size) return 0;
    const std::size_t count =
        std::min(requested, context->size - context->position);
    if (buffer) std::memcpy(buffer, context->data + context->position, count);
    context->position += count;
    return count;
}

int direct_jpeg_output(JDEC *decoder, void *bitmap, JRECT *rectangle) {
    auto *context = static_cast<DirectJpegContext *>(decoder->device);
    if (!context || !bitmap || !rectangle || context->failed) return 0;

    const uint16_t block_width = rectangle->right - rectangle->left + 1;
    const uint16_t block_height = rectangle->bottom - rectangle->top + 1;
    if (rectangle->right >= context->source_width ||
        rectangle->bottom >= context->source_height) {
        context->failed = true;
        return 0;
    }

    if (rectangle->left == 0 && s_video_color_pending) {
        // The shared stripe is still owned by the previous color transfer.
        // A parameter command drains every queued color transaction before we
        // overwrite it with the next band.
        if (!drain_video_color_transfers()) {
            context->failed = true;
            return 0;
        }
        s_video_color_pending = false;
    }
    uint16_t *target = s_video_stripe;
    if (!target) {
        context->failed = true;
        return 0;
    }

    // TJPGD's JD_FORMAT=0 output is stored as B, G, R bytes (matching
    // LVGL's little-endian RGB888 layout), not conventional R, G, B.
    const auto *bgr = static_cast<const uint8_t *>(bitmap);
    for (uint16_t y = 0; y < block_height; ++y) {
        for (uint16_t x = 0; x < block_width; ++x) {
            const std::size_t input =
                (static_cast<std::size_t>(y) * block_width + x) * 3U;
            const uint16_t color =
                static_cast<uint16_t>(((bgr[input + 2] & 0xf8U) << 8U) |
                                      ((bgr[input + 1] & 0xfcU) << 3U) |
                                      (bgr[input] >> 3U));
            const uint16_t panel_color = __builtin_bswap16(color);
            const uint16_t output_x =
                static_cast<uint16_t>((rectangle->left + x) * context->scale);
            const uint16_t output_y = static_cast<uint16_t>(y * context->scale);
            for (uint8_t repeat_y = 0; repeat_y < context->scale; ++repeat_y) {
                uint16_t *row = target +
                    static_cast<std::size_t>(output_y + repeat_y) * kVideoWidth;
                for (uint8_t repeat_x = 0; repeat_x < context->scale; ++repeat_x) {
                    row[output_x + repeat_x] = panel_color;
                }
            }
        }
    }

    if (rectangle->right + 1U == context->source_width) {
        const uint16_t panel_top = rectangle->top * context->scale;
        const uint16_t panel_bottom =
            static_cast<uint16_t>((rectangle->bottom + 1U) * context->scale);
        if (esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, panel_top,
                                      kVideoWidth, panel_bottom, target) != ESP_OK) {
            context->failed = true;
            return 0;
        }
        s_video_color_pending = true;
    }
    return 1;
}

bool ensure_direct_video_buffers() {
    if (!s_jpeg_work) {
        s_jpeg_work = static_cast<uint8_t *>(std::malloc(kJpegWorkSize));
    }
    constexpr std::size_t kStripePixels =
        static_cast<std::size_t>(kVideoWidth) * kJpegMcuHeight * kMaxVideoScale;
    if (!s_video_stripe) {
        s_video_stripe = static_cast<uint16_t *>(
            std::malloc(kStripePixels * sizeof(uint16_t)));
    }
    return s_jpeg_work && s_video_stripe;
}

void release_direct_video_buffers() {
    // Color transfers are queued by the SPI panel driver. A parameter command
    // first drains every in-flight color transaction, so the buffers are no
    // longer owned by DMA when they are released below. ST7789 command 0x00 is
    // NOP and does not alter the visible frame.
    if (bsp_display_io()) {
        esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, nullptr, 0);
    }
    std::free(s_jpeg_work);
    s_jpeg_work = nullptr;
    std::free(s_video_stripe);
    s_video_stripe = nullptr;
    s_video_color_pending = false;
}

lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int width, int height,
                   uint32_t color, int radius = 0) {
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    const bool studio = ui_theme_is_studio();
    lv_obj_set_style_radius(object, studio ? (radius > 0 ? radius : (color == UI_SURFACE || color == UI_SURFACE_ALT ? 6 : 0)) : 0, 0);
    if (color == UI_SURFACE || color == UI_SURFACE_ALT) {
        lv_obj_set_style_border_width(object, ui_theme_is_classic() || studio ? 1 : 0, 0);
        lv_obj_set_style_border_color(object, lv_color_hex(UI_BORDER), 0);
    }
    return object;
}

lv_obj_t *make_label(lv_obj_t *parent, const char *text, int x, int y, int width,
                     uint32_t color, const lv_font_t *font = &buddy_font_16) {
    lv_obj_t *object = lv_label_create(parent);
    lv_label_set_text(object, text);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_width(object, width);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(object, LV_OPA_COVER, 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    return object;
}

void set_centered(lv_obj_t *object) {
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
}

static inline lv_obj_t *make_taskbar(lv_obj_t *parent) {
    (void)parent;
    return nullptr;
}

const char *playback_text() {
    switch (s_playback_state) {
        case RadioPlaybackState::Stopped: return PASSPORT_TR("已暂停", "已暫停");
        case RadioPlaybackState::Connecting: return PASSPORT_TR("正在连接电台", "正在連線電台");
        case RadioPlaybackState::Buffering: return PASSPORT_TR("正在缓冲", "正在緩衝");
        case RadioPlaybackState::Playing: return "正在播放";
        case RadioPlaybackState::Reconnecting: return PASSPORT_TR("信号中断，正在重连", "訊號中斷，正在重連");
        case RadioPlaybackState::Error: return PASSPORT_TR("暂时无法播放", "暫時無法播放");
        case RadioPlaybackState::Finished: return "已播完";
    }
    return PASSPORT_TR("准备播放", "準備播放");
}

void apply_network() {
    // 共享信号格:已连接满格亮绿,未连接全暗(与首页/Launcher 同语义)
    ui_pixel_wifi_bars_set(s_wifi_bars, s_network_connected ? 3 : 0,
                           !s_network_connected ? kMuted : ui_theme_is_soft() ? kText : kGreen);
}

// Maps a station onto the dial. A real frequency lands where it belongs on the
// scale. Most directory entries carry no frequency, so those stations are
// spread evenly across the band by their position in the list, which keeps the
// needle meaningful (it still says "which station") and always moving.
int dial_x_for_station() {
    const int span = kDialTrackRight - kDialTrackLeft;
    if (s_station_frequency >= kDialBandLow && s_station_frequency <= kDialBandHigh) {
        const int offset = (s_station_frequency - kDialBandLow) * span /
                           (kDialBandHigh - kDialBandLow);
        return kDialTrackLeft + offset;
    }
    // Inset the synthetic positions so the needle never pins to either end,
    // which would read as "stuck" rather than "tuned".
    const int count = static_cast<int>(std::max<std::size_t>(s_station_count, 1));
    const int index = static_cast<int>(std::min<std::size_t>(s_station_index,
                                                             s_station_count - 1));
    const int inset = span / 8;
    const int usable = span - inset * 2;
    const int offset = count > 1 ? inset + usable * index / (count - 1)
                                 : inset + usable / 2;
    return kDialTrackLeft + offset;
}

void place_needle(int32_t x) {
    s_needle_x = x;
    if (s_dial_needle) {
        if (s_grille) lv_obj_set_pos(s_dial_needle, static_cast<int>(x) - kSoftNeedleHalf, 14);
        else lv_obj_set_pos(s_dial_needle, static_cast<int>(x) - kDialNeedleWidth / 2, 18);
    }
    if (s_dial_glow) {
        lv_obj_set_pos(s_dial_glow, static_cast<int>(x) - 9, 33);
    }
}

void needle_anim_cb(void *, int32_t value) { place_needle(value); }

void draw_meter(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const bool studio = ui_theme_is_studio();
    ink.paint.radius = studio ? 2 : 0;
    for (std::size_t i = 0; i < kMeterCount; ++i) {
        const uint8_t level = s_drawn_levels[i];
        if (!level) continue;
        const int height = 2 + level * 19 / 100;
        const uint32_t color = studio ? ui_studio_meter_color(i, kMeterCount, level)
                                      : (level > 85 ? kRed : level > 62 ? kAmber : kGreen);
        ink.box(2 + static_cast<int>(i) * 12, 22 - height, 8, height, color);
    }
}

void draw_radio_dial(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    constexpr int count = (kDialBandHigh - kDialBandLow) / 5 + 1;
    for (int i = 0; i < count; ++i) {
        const int x = kDialTrackLeft + i * (kDialTrackRight - kDialTrackLeft) / (count - 1);
        const bool major = (kDialBandLow + i * 5) % 40 == 0;
        ink.box(x, major ? 25 : 30, major ? 2 : 1, major ? 11 : 6, kMuted);
    }
    ink.box(kDialTrackLeft, 36, kDialTrackRight - kDialTrackLeft + 1, 1, kGrid);
}

void draw_radio_body(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    // A compact physical receiver: station window, tuner and speaker grille.
    ink.box(12, 74, 216, 77, kPanel);
    ink.box(12, 74, 3, 12, kAmber);
    ink.box(225, 139, 3, 12, kAmber);
    for (int y = 211; y < 237; y += 6)
        for (int x = 164; x < 224; x += 6) ink.box(x, y, 2, 2, kMuted);
}

// ---- 日光 / 静夜: the same receiver, finer parts ----
void draw_soft_dial(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    constexpr int count = (kDialBandHigh - kDialBandLow) / 5 + 1;
    for (int i = 0; i < count; ++i) {
        const int x = kDialTrackLeft + i * (kDialTrackRight - kDialTrackLeft) / (count - 1);
        const bool major = (kDialBandLow + i * 5) % 40 == 0;
        soft_scene::shape(ink, x, major ? 25 : 30, major ? 2 : 1, major ? 13 : 8, UI_TEXT, 0,
                          major ? LV_OPA_80 : LV_OPA_40);
    }
}

void draw_soft_needle(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    const uint32_t warm = ui_soft_warm_color();
    soft_scene::shape(ink, 0, 6, 21, 21, warm, 10, 22);
    soft_scene::shape(ink, 4, 4, 13, 25, warm, 6, 38);
    soft_scene::shape(ink, 9, 4, 3, 24, warm, 1);
    soft_scene::shape(ink, 7, 2, 7, 7, warm, 3);
}

constexpr int kGrilleColumns = 9, kGrilleRows = 5, kGrilleRings = 5;

// Holes light up as a widening oval; `rings` is its half width in columns.
bool grille_lit(int column, int row, int rings) {
    const int dx = 2 * (column - kGrilleColumns / 2), dy = 2 * (row - kGrilleRows / 2);
    const int reach = 2 * rings - 1;
    return rings && dx * dx + dy * dy * 5 / 2 <= reach * reach;
}

void draw_soft_grille(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    for (int row = 0; row < kGrilleRows; ++row) {
        for (int column = 0; column < kGrilleColumns; ++column) {
            const bool lit = grille_lit(column, row, s_grille_ring);
            soft_scene::shape(ink, column * 7, row * 7, 3, 3, lit ? UI_ACCENT : UI_TEXT, 1,
                              lit ? LV_OPA_COVER : 72);
        }
    }
}

void draw_soft_meter(lv_event_t *event) {
    pixel_scene::Ink ink(event);
    soft_scene::meter(ink, 188, 18, s_drawn_levels, int(kMeterCount));
}

// The holes light up outwards with the loudness; repaint only when a ring changes.
void apply_grille() {
    if (!s_grille) return;
    unsigned sum = 0;
    for (const uint8_t level : s_drawn_levels) sum += level;
    const unsigned average = sum / kMeterCount;
    const uint8_t ring = average ? uint8_t(std::min<unsigned>(kGrilleRings, 1 + average / 16)) : 0;
    if (ring == s_grille_ring) return;
    s_grille_ring = ring;
    lv_obj_invalidate(s_grille);
}

void apply_soft_readout() {
    char text[8];
    const bool real = s_station_frequency >= kDialBandLow && s_station_frequency <= kDialBandHigh;
    if (real) std::snprintf(text, sizeof(text), "%u.", static_cast<unsigned>(s_station_frequency / 10U));
    else std::snprintf(text, sizeof(text), "%02u", static_cast<unsigned>((s_station_index + 1) % 1000));
    constexpr int kLeft = 25;
    const int number_x = real ? kLeft : kLeft + soft_scene::text_width("NET", &ui_soft_net) + 7;
    lv_obj_set_flag(s_dial_net, LV_OBJ_FLAG_HIDDEN, real);
    lv_obj_set_flag(s_dial_tenths, LV_OBJ_FLAG_HIDDEN, !real);
    lv_label_set_text(s_dial_readout, text);
    lv_obj_set_x(s_dial_readout, number_x);
    if (!real) return;
    lv_obj_set_x(s_dial_tenths, number_x + soft_scene::text_width(text, &ui_soft_freq));
    std::snprintf(text, sizeof(text), "%u", static_cast<unsigned>(s_station_frequency % 10U));
    lv_label_set_text(s_dial_tenths, text);
}

// One-line names sit in the middle of the station window with their description;
// two-line names use its full height.
void place_soft_station() {
    if (!s_grille || !s_station_name || !s_location) return;
    lv_point_t size;
    lv_text_get_size(&size, lv_label_get_text(s_station_name), &buddy_font_16, 0, 3,
                     lv_obj_get_style_width(s_station_name, LV_PART_MAIN), LV_TEXT_FLAG_NONE);
    const bool two = size.y > lv_font_get_line_height(&buddy_font_16) + 3;
    lv_obj_set_y(s_station_name, two ? 58 : 69);
    lv_obj_set_y(s_location, two ? 104 : 94);
}

void apply_soft_status() {
    if (!s_status_dot) return;
    const bool hidden = lv_obj_has_flag(s_status, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_flag(s_status_dot, LV_OBJ_FLAG_HIDDEN, hidden);
    if (hidden) return;
    lv_obj_set_x(s_status_dot, 226 - soft_scene::text_width(lv_label_get_text(s_status), &buddy_font_16) - 12);
    ui_pixel_bg_color(s_status_dot, lv_color_to_u32(lv_obj_get_style_text_color(s_status, LV_PART_MAIN)) & 0xFFFFFF);
}

void apply_dial(bool animate) {
    if (!s_dial_needle) return;
    const int target = dial_x_for_station();

    if (s_grille) {
        apply_soft_readout();
    } else if (s_dial_readout) {
        char text[16];
        if (s_station_frequency >= kDialBandLow && s_station_frequency <= kDialBandHigh) {
            std::snprintf(text, sizeof(text), "%u.%u",
                          static_cast<unsigned>(s_station_frequency / 10U),
                          static_cast<unsigned>(s_station_frequency % 10U));
        } else {
            // Network stations without a broadcast frequency show their index.
            std::snprintf(text, sizeof(text), "NET %02u", unsigned(s_station_index + 1));
        }
        lv_label_set_text(s_dial_readout, text);
    }

    lv_anim_delete(s_dial_needle, needle_anim_cb);
    if (!animate || s_needle_x == target) {
        place_needle(target);
        return;
    }

    // Sweep time scales with distance so a neighbouring station feels quick and
    // a jump across the band still reads as a deliberate tune.
    const int distance = std::abs(target - static_cast<int>(s_needle_x));
    const uint32_t duration =
        static_cast<uint32_t>(std::clamp(160 + distance * 3, 200, 620));

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_dial_needle);
    lv_anim_set_exec_cb(&animation, needle_anim_cb);
    lv_anim_set_values(&animation, s_needle_x, target);
    lv_anim_set_duration(&animation, duration);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_start(&animation);
}

static bool contains_ignore_case(const char *hay, const char *sub) {
    if (!hay || !sub || !sub[0]) return false;
    std::size_t hlen = std::strlen(hay), slen = std::strlen(sub);
    if (slen > hlen) return false;
    for (std::size_t i = 0; i <= hlen - slen; ++i) {
        if (strncasecmp(hay + i, sub, slen) == 0) return true;
    }
    return false;
}

void apply_location();

// Two-line station names: when the name overflows one line, break at a
// separator ("・", "·", space) so both lines fit, instead of letting the last
// one or two glyphs fall alone onto the second line. Falls back to wrapping.
void set_station_name_balanced(const char *text) {
    const lv_font_t *font = lv_obj_get_style_text_font(s_station_name, LV_PART_MAIN);
    const int32_t space = lv_obj_get_style_text_letter_space(s_station_name, LV_PART_MAIN);
    // Layout may not have run yet when a station is applied; the label has a
    // fixed style width and no horizontal padding.
    const int32_t width = lv_obj_get_style_width(s_station_name, LV_PART_MAIN);
    auto line_width = [&](const char *s) {
        lv_point_t size;
        lv_text_get_size(&size, s, font, space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        return size.x;
    };
    char best[sizeof(s_station_name_text) + 2] = "";
    if (width > 0 && line_width(text) > width) {
        // U+00B7, U+30FB, U+2022, then plain ASCII separators.
        static const char *const kSeparators[] = {"\xC2\xB7", "\xE3\x83\xBB", "\xE2\x80\xA2", " ", "|", "/"};
        int32_t best_width = LV_COORD_MAX;
        for (const char *sep : kSeparators) {
            const size_t sep_len = std::strlen(sep);
            for (const char *at = std::strstr(text, sep); at; at = std::strstr(at + sep_len, sep)) {
                const bool drop = *sep == ' ';
                char first[sizeof(best)];
                const size_t head = static_cast<size_t>(at - text) + (drop ? 0 : sep_len);
                if (head == 0 || head >= sizeof(first)) continue;
                std::memcpy(first, text, head);
                first[head] = '\0';
                const char *second = at + sep_len;
                if (!*second) continue;
                const int32_t w1 = line_width(first), w2 = line_width(second);
                const int32_t widest = w1 > w2 ? w1 : w2;
                if (w1 > width || w2 > width || widest >= best_width) continue;
                const size_t tail = std::strlen(second);
                if (head + 1 + tail >= sizeof(best)) continue;
                best_width = widest;
                std::memcpy(best, first, head);
                best[head] = '\n';
                std::memcpy(best + head + 1, second, tail + 1);
            }
        }
    }
    lv_label_set_text(s_station_name, best[0] ? best : text);
    place_soft_station();
}

void apply_station() {
    if (!s_station_name || !s_station_number || !s_station_description) return;
    char preset[20];
    std::snprintf(preset, sizeof(preset), "CH %02u / %02u",
                  static_cast<unsigned>(s_station_index + 1),
                  static_cast<unsigned>(s_station_count));
    lv_label_set_text(s_station_number, preset);
    set_station_name_balanced(s_station_name_text);
    ui_pixel_label_set_text(s_station_description, s_station_description_text);
    apply_location();
    apply_dial(true);
}

bool showing_playback_detail() {
    return s_network_connected && (s_playback_state == RadioPlaybackState::Error ||
                                   s_playback_state == RadioPlaybackState::Reconnecting);
}

// The location row doubles as the explanation while playback is failing or
// retrying, so "播放失败" never stands without a reason.
void apply_location() {
    if (s_location && s_phone_wait_shown) {
        ui_pixel_label_set_text(s_location, PASSPORT_TR("长按上键切回喇叭", "長按上鍵切回喇叭"));
        ui_pixel_text_color(s_location, UI_WARNING);
        return;
    }
    if (s_location && showing_playback_detail()) {
        ui_pixel_label_set_text(s_location, s_playback_detail);
        ui_pixel_text_color(s_location, s_playback_state == RadioPlaybackState::Error
                                            ? UI_DANGER : UI_WARNING);
        return;
    }
    if (s_location) {
        ui_pixel_text_color(s_location, UI_TEXT_DIM);
        char location[152];
        bool is_national = !std::strcmp(s_location_text, "NATIONAL") ||
                           !std::strcmp(s_station_description_text, PASSPORT_TR("在线电台", "線上電台")) ||
                           radio_national::featured_description(s_station_description_text);
        for (const auto &preset : kRadioPresets)
            if (!std::strcmp(s_station_description_text, preset.description)) is_national = true;
        const bool city_in_name = (!is_national && s_location_text[0] &&
            contains_ignore_case(s_station_name_text, s_location_text));
        if (!s_station_description_text[0] && !is_national) {
            std::snprintf(location, sizeof(location), "%s", s_location_text);
        } else if (is_national || city_in_name || !s_location_text[0]) {
            std::snprintf(location, sizeof(location), "%s", s_station_description_text);
        } else {
            std::snprintf(location, sizeof(location), "%s · %s", s_location_text, s_station_description_text);
        }
        ui_pixel_label_set_text(s_location, location);
    }
}

void apply_playback() {
    if (!s_status || !s_play_icon) return;
    s_phone_wait_shown = s_network_connected && radio_player_waiting_for_phone();
    const char *status=!s_network_connected?PASSPORT_TR("网络未连接", "網路未連線"):
        s_phone_wait_shown ? PASSPORT_TR("等待手机", "等待手機") :
        s_playback_state==RadioPlaybackState::Playing ? (phone_relay::active() ? PASSPORT_TR("手机播放", "手機播放") : "播放中") :
        s_playback_state==RadioPlaybackState::Connecting?PASSPORT_TR("连接中", "連線中"):s_playback_state==RadioPlaybackState::Buffering?PASSPORT_TR("缓冲中", "緩衝中"):
        s_playback_state==RadioPlaybackState::Reconnecting?PASSPORT_TR("重连中", "重連中"):s_playback_state==RadioPlaybackState::Error?PASSPORT_TR("播放失败", "播放失敗"):PASSPORT_TR("已暂停", "已暫停");
    ui_pixel_label_set_text(s_status,status);
    ui_pixel_text_color(s_status,
        s_playback_state==RadioPlaybackState::Error ? UI_DANGER
        : !s_network_connected || s_phone_wait_shown ? UI_WARNING
        : (ui_theme_is_studio() && s_playback_state==RadioPlaybackState::Playing) ? UI_SUCCESS
        : UI_TEXT_DIM);
    apply_soft_status();
    const bool playing = s_playback_state == RadioPlaybackState::Playing ||
                         s_playback_state == RadioPlaybackState::Buffering ||
                         s_playback_state == RadioPlaybackState::Connecting ||
                         s_playback_state == RadioPlaybackState::Reconnecting;
    // An error while playing is being retried or skipped; OK still pauses it.
    const bool pauses = playing || (s_playback_state == RadioPlaybackState::Error && radio_player_is_playing());
    if (s_main_hint) ui_pixel_label_set_text(s_main_hint, !s_network_connected ? PASSPORT_TR("先用手机完成配网", "先用手機完成配網")
        : pauses ? PASSPORT_TR("上下换台 · 确定暂停选台", "上下換台 · 確定暫停選台")
        : PASSPORT_TR("确定播放 · 上下选台", "確定播放 · 上下選台"));
    apply_location();
    ui_pixel_label_set_text(s_play_icon, playing ? "II" : ">");
    ui_pixel_text_color(s_play_icon,
        s_playback_state == RadioPlaybackState::Error ? kRed : kAmber);
}

void apply_volume() {
    if (!s_volume_value || !s_volume_bar) return;
    char text[16];
    std::snprintf(text, sizeof(text), "%u%%", s_volume);
    lv_label_set_text(s_volume_value, text);
    lv_bar_set_value(s_volume_bar, s_volume, LV_ANIM_ON);
}

void apply_sleep_timer() {
    if (!s_sleep_timer || !s_status) return;
    const uint32_t seconds=radio_sleep_timer_remaining_seconds(),now=lv_tick_get();
    const bool volume=s_volume_until && (int32_t)(s_volume_until-now)>0;
    const bool visible=s_network_connected&&!s_phone_wait_shown&&s_playback_state!=RadioPlaybackState::Error&&(volume||seconds>0);
    lv_obj_set_flag(s_sleep_timer,LV_OBJ_FLAG_HIDDEN,!visible);
    lv_obj_set_flag(s_status,LV_OBJ_FLAG_HIDDEN,visible);
    char value[32];
    if(volume)std::snprintf(value,sizeof(value),"音量 %u%%",s_volume);
    else std::snprintf(value,sizeof(value),PASSPORT_TR("定时 %02u:%02u", "定時 %02u:%02u"),(unsigned)(seconds/60),(unsigned)(seconds%60));
    ui_pixel_label_set_text(s_sleep_timer,value);
    apply_soft_status();
    s_last_sleep_seconds=seconds;
}

lv_obj_t *soft_part(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t draw) {
    lv_obj_t *part = lv_obj_create(parent);
    lv_obj_remove_style_all(part);
    lv_obj_remove_flag(part, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(part, x, y);
    lv_obj_set_size(part, w, h);
    if (draw) lv_obj_add_event_cb(part, draw, LV_EVENT_DRAW_MAIN, nullptr);
    return part;
}

// Same parts in the same order as the framed page below.
void build_soft_main() {
    s_main_group = soft_part(s_screen, 0, 0, 240, 320, nullptr);
    ui_soft_background(s_main_group);
    ui_pixel_wifi_bars_create(s_main_group, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    make_label(s_main_group, PASSPORT_TR("收音机", "收音機"), 42, 3, 106, UI_TEXT);
    s_battery = ui_pixel_battery_create(s_main_group, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);

    s_station_number = make_label(s_main_group, "", 14, 33, 104, UI_TEXT_DIM, &lv_font_montserrat_14);
    s_status = make_label(s_main_group, "", 114, 30, 112, UI_TEXT_DIM);
    lv_obj_set_height(s_status, 20);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_RIGHT, 0);
    s_status_dot = make_box(s_main_group, 160, 37, 6, 6, UI_TEXT_DIM, 3);
    s_sleep_timer = make_label(s_main_group, "", 114, 30, 112, UI_TEXT_DIM);
    lv_obj_set_style_text_align(s_sleep_timer, LV_TEXT_ALIGN_RIGHT, 0);

    ui_soft_outline(ui_soft_card(s_main_group, 12, 53, 216, 76, 14), false);
    make_box(s_main_group, 12, 76, 3, 30, ui_soft_warm_color(), 1);
    s_station_name = make_label(s_main_group, "", 26, 69, 192, kText);
    lv_obj_set_height(s_station_name, 44);
    lv_obj_set_style_text_line_space(s_station_name, 3, 0);
    s_station_description = make_label(s_main_group, "", 26, 104, 192, UI_TEXT_DIM);
    lv_obj_add_flag(s_station_description, LV_OBJ_FLAG_HIDDEN);
    s_location = make_label(s_main_group, "", 26, 94, 192, UI_TEXT_DIM);
    lv_obj_set_height(s_location, 22);

    ui_soft_outline(ui_soft_card(s_main_group, 12, 135, 216, 134, 14), false);
    lv_obj_t *dial = soft_part(s_main_group, 12, 139, 216, 46, draw_soft_dial);
    static const char *const kMarks[] = {"88", "92", "96", "100", "104", "108"};
    for (int i = 0; i < 6; ++i) {
        const int x = kDialTrackLeft + (880 + i * 40 - kDialBandLow) * (kDialTrackRight - kDialTrackLeft) /
                                           (kDialBandHigh - kDialBandLow);
        set_centered(make_label(dial, kMarks[i], x - 15, 2, 30, kMuted, &lv_font_montserrat_14));
    }
    s_grille = soft_part(s_main_group, 154, 193, 59, 31, draw_soft_grille);
    s_grille_ring = 0;
    s_dial_needle = soft_part(dial, kDialNeedleHome - kSoftNeedleHalf, 14, 21, 31, draw_soft_needle);

    constexpr int kBaseline = 226;
    const auto digits = [](const lv_font_t *font, uint32_t color) {
        lv_obj_t *label = make_label(s_main_group, "", 25,
                                     kBaseline - (font->line_height - font->base_line), 10, color, font);
        lv_obj_set_width(label, LV_SIZE_CONTENT);
        lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
        return label;
    };
    s_dial_readout = digits(&ui_soft_freq, kText);
    s_dial_tenths = digits(&ui_soft_freq, ui_soft_warm_color());
    s_dial_net = digits(&ui_soft_net, UI_TEXT_DIM);
    lv_label_set_text(s_dial_net, "NET");

    s_meter = soft_part(s_main_group, 26, 241, 188, 18, draw_soft_meter);
    s_main_hint = ui_soft_footer(s_main_group, "",
                                 PASSPORT_TR("播放时长按上下调音", "播放時長按上下調音"));
}

void forget_soft_parts() {
    s_status_dot = nullptr;
    s_dial_tenths = nullptr;
    s_dial_net = nullptr;
    s_grille = nullptr;
}

void build_main() {
    lv_obj_clean(s_screen);
    forget_soft_parts();
    s_page = Page::Main;
    s_phone_status = nullptr;
    s_phone_station = nullptr;
    s_station_number = nullptr;
    s_station_name = nullptr;
    s_station_description = nullptr;
    s_status = nullptr;
    s_play_icon = nullptr;
    s_main_hint = nullptr;
    s_location = nullptr;
    s_volume_value = nullptr;
    s_volume_bar = nullptr;
    s_pair_dot = nullptr;
    s_sleep_timer = nullptr;
    s_dial_needle = nullptr;
    s_dial_glow = nullptr;
    s_dial_readout = nullptr;
    s_needle_x = kDialNeedleHome;
    s_last_sleep_seconds = UINT32_MAX;

    if (ui_theme_is_soft()) {
        std::memset(s_drawn_levels, 0, sizeof(s_drawn_levels));
        build_soft_main();
        ui_pixel_battery_set(&s_battery, bsp_battery_soc());
        s_clock = nullptr;
        s_battery_ticks = 0;
        s_clock_tick = lv_tick_get() - 1000;
        s_play_icon = make_label(s_main_group, "", 0, 0, 1, kAmber);
        lv_obj_add_flag(s_play_icon, LV_OBJ_FLAG_HIDDEN);
        apply_network();
        apply_station();
        apply_playback();
        apply_sleep_timer();
        return;
    }
    s_main_group = make_box(s_screen, 0, 0, 240, 320, kBackground);
    lv_obj_add_event_cb(s_main_group, draw_radio_body, LV_EVENT_DRAW_MAIN, nullptr);

    ui_pixel_top_bar(s_main_group);
    ui_pixel_wifi_bars_create(s_main_group, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    make_label(s_main_group, PASSPORT_TR("收音机", "收音機"), 42, 3, 106, UI_TEXT, &buddy_font_16);
    s_clock = nullptr;
    s_battery = ui_pixel_battery_create(s_main_group, UI_STATUS_BATTERY_X, 6, UI_TEXT,
                                        &lv_font_montserrat_14);
    ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    s_battery_ticks = 0;
    s_clock_tick = lv_tick_get() - 1000;

    s_station_number=make_label(s_main_group,"",12,42,104,UI_TEXT_DIM,&lv_font_montserrat_14);
    s_status=make_label(s_main_group,"",116,42,112,UI_TEXT_DIM);
    lv_obj_set_height(s_status,20);lv_obj_set_style_text_align(s_status,LV_TEXT_ALIGN_RIGHT,0);
    s_sleep_timer=make_label(s_main_group,"",116,42,112,UI_TEXT_DIM);
    lv_obj_set_style_text_align(s_sleep_timer,LV_TEXT_ALIGN_RIGHT,0);
    // One font for every dynamic name: the old 26px subset and 16px fallback
    // made individual Han glyphs jump in size within the same title.
    s_station_name=make_label(s_main_group,"",22,82,196,kText,&buddy_font_16);
    lv_obj_set_height(s_station_name,44);lv_label_set_long_mode(s_station_name,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_line_space(s_station_name,3,0);
    s_station_description=make_label(s_main_group,"",12,126,216,UI_TEXT_DIM);
    lv_obj_add_flag(s_station_description,LV_OBJ_FLAG_HIDDEN);
    s_location=make_label(s_main_group,"",22,126,196,UI_TEXT_DIM);
    lv_obj_set_height(s_location,22);
    lv_obj_t *dial=make_box(s_main_group,12,156,216,42,kBackground);
    lv_obj_add_event_cb(dial, draw_radio_dial, LV_EVENT_DRAW_MAIN, nullptr);
    for(int mhz=88;mhz<=108;mhz+=4){
        const int x=kDialTrackLeft+(mhz*10-kDialBandLow)*(kDialTrackRight-kDialTrackLeft)/(kDialBandHigh-kDialBandLow);
        auto *number=make_label(dial,mhz==88?"88":mhz==92?"92":mhz==96?"96":mhz==100?"100":mhz==104?"104":"108",x-15,3,30,kMuted,&lv_font_montserrat_14);
        set_centered(number);
    }
    s_dial_glow=nullptr;
    s_dial_needle=make_box(dial,kDialNeedleHome-kDialNeedleWidth/2,18,kDialNeedleWidth,23,kAmber);
    s_dial_readout=make_label(s_main_group,"",12,203,146,kAmber,&ui_digits_32);
    lv_obj_set_height(s_dial_readout,40);
    s_meter = make_box(s_main_group, 12, 242, 216, 22, kBackground);
    std::memset(s_drawn_levels, 0, sizeof(s_drawn_levels));
    lv_obj_add_event_cb(s_meter, draw_meter, LV_EVENT_DRAW_MAIN, nullptr);
    s_play_icon=make_label(s_main_group,"",0,0,1,kAmber);lv_obj_add_flag(s_play_icon,LV_OBJ_FLAG_HIDDEN);
    s_main_hint=ui_pixel_footer(s_main_group,"",PASSPORT_TR("播放时长按上下调音", "播放時長按上下調音"),&buddy_font_16);

    apply_network();
    apply_station();
    apply_playback();
    apply_sleep_timer();
}

void build_config(const char *ssid, const char *url) {
    lv_obj_clean(s_screen);
    forget_soft_parts();
    s_page = Page::Config;
    s_station_number = nullptr;
    s_station_name = nullptr;
    s_station_description = nullptr;
    s_status = nullptr;
    s_play_icon = nullptr;
    s_main_hint = nullptr;
    s_location = nullptr;
    s_clock = nullptr;
    s_battery = {nullptr, nullptr};
    s_sleep_timer = nullptr;
    s_dial_needle = nullptr;
    s_dial_glow = nullptr;
    s_dial_readout = nullptr;
    for (auto &bar : s_wifi_bars) bar = nullptr;
    s_meter = nullptr;

    make_label(s_screen, PASSPORT_TR("联网收音机", "連網收音機"), 12, 12, 216, kText, &ui_font_20);
    lv_obj_t *tag = make_label(s_screen, PASSPORT_TR("首次配网", "首次配網"), 12, 45, 216, kAmber);
    set_centered(tag);
    s_pair_dot = make_box(s_screen, 112, 77, 16, 16, kRed, LV_RADIUS_CIRCLE);

    lv_obj_t *panel = make_box(s_screen, 18, 111, 204, 132, kPanel, 10);
    lv_obj_set_style_border_color(panel, lv_color_hex(kGrid), 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_t *hint = make_label(panel, PASSPORT_TR("手机连接热点", "手機連接熱點"), 0, 14, 204, kMuted);
    set_centered(hint);
    lv_obj_t *ssid_label = make_label(panel, ssid && ssid[0] ? ssid : "LEO Radio",
                                      8, 43, 188, kAmber);
    set_centered(ssid_label);
    hint = make_label(panel, PASSPORT_TR("连接后会自动打开配网页面", "連線後會自動開啟配網頁面"), 0, 77, 204, kText);
    set_centered(hint);
    lv_obj_t *address = make_label(panel, url && url[0] ? url : "192.168.4.1",
                                   0, 104, 204, kMuted,
                                   &lv_font_montserrat_14);
    set_centered(address);
    hint = make_label(s_screen, PASSPORT_TR("请选择 2.4G 无线网络", "請選擇 2.4G 無線網路"), 12, 259, 216, kText);
    make_taskbar(s_screen);
    set_centered(hint);
    hint = make_label(s_screen, PASSPORT_TR("配网完成后会自动开始播放", "配網完成後會自動開始播放"), 12, 291, 216, UI_TEXT);
    set_centered(hint);
}

const lv_font_t *ssid_font(const char *ssid) {
    (void)ssid;
    return &buddy_font_16;
}

void reset_transient_objects(Page page) {
    lv_obj_clean(s_screen);
    forget_soft_parts();
    s_page = page;
    s_station_number = nullptr;
    s_station_name = nullptr;
    s_station_description = nullptr;
    s_status = nullptr;
    s_play_icon = nullptr;
    s_main_hint = nullptr;
    s_location = nullptr;
    s_volume_value = nullptr;
    s_volume_bar = nullptr;
    s_clock = nullptr;
    s_battery = {nullptr, nullptr};
    s_sleep_timer = nullptr;
    s_pair_dot = nullptr;
    s_dial_needle = nullptr;
    s_dial_glow = nullptr;
    s_dial_readout = nullptr;
    s_wifi_state = nullptr;
    s_wifi_list_hint = nullptr;
    s_wifi_keyboard_network = nullptr;
    s_wifi_password_mask = nullptr;
    s_wifi_keyboard_status = nullptr;
    s_easter_message = nullptr;
    s_phone_status = nullptr;
    s_phone_station = nullptr;
    for (auto &bar : s_wifi_bars) bar = nullptr;
    s_meter = nullptr;
    for (auto &row : s_settings_rows) row = nullptr;
    for (auto &label : s_settings_labels) label = nullptr;
    for (auto &box : s_wifi_row_box) box = nullptr;
    for (auto &label : s_wifi_row_ssid) label = nullptr;
    for (auto &row_bars : s_wifi_row_bars) {
        for (auto &bar : row_bars) bar = nullptr;
    }
    s_wifi_drawn_key = kWifiMaxKeys;
    for (auto &label : s_wifi_key_label) label = nullptr;
}

void apply_settings_selection() {
    for (std::size_t i = 0; i < s_settings_row_count; ++i) {
        if (!s_settings_rows[i] || !s_settings_labels[i]) continue;
        const bool active = i == s_settings_selected;
        ui_pixel_set_selected(s_settings_rows[i], active, true);
        lv_obj_set_style_bg_color(s_settings_rows[i],
                                  lv_color_hex(active ? kAmberSoft : kPanel), 0);
        lv_obj_set_style_text_color(s_settings_labels[i],
                                    lv_color_hex(kText), 0);
    }
}

void build_settings(RadioSettingsPage page, std::size_t selected, uint8_t volume) {
    reset_transient_objects(Page::Settings);
    s_settings_page = page;
    s_settings_selected = selected;
    s_volume = volume;
    s_settings_row_count = 0;

    if (page == RadioSettingsPage::Volume) {
        lv_obj_t *title = make_label(s_screen, "音量", 12, 16, 216, kText,
                                     &buddy_font_16);
        set_centered(title);
        s_volume_value = make_label(s_screen, "55%", 12, 84, 216, kAmber,
                                    &lv_font_montserrat_20);
        set_centered(s_volume_value);
        s_volume_bar = lv_bar_create(s_screen);
        lv_obj_set_pos(s_volume_bar, 30, 136);
        lv_obj_set_size(s_volume_bar, 180, 14);
        lv_bar_set_range(s_volume_bar, 0, 100);
        lv_obj_set_style_bg_color(s_volume_bar, lv_color_hex(kGrid), LV_PART_MAIN);
        lv_obj_set_style_bg_color(s_volume_bar, lv_color_hex(kAmber), LV_PART_INDICATOR);
        lv_obj_set_style_radius(s_volume_bar, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(s_volume_bar, 0, LV_PART_INDICATOR);
        make_taskbar(s_screen);
        lv_obj_t *hint = make_label(s_screen, PASSPORT_TR("上下调节  确定返回", "上下調整  確定返回"),
                                    12, 291, 216, UI_TEXT);
        set_centered(hint);
        apply_volume();
        return;
    }

    static constexpr const char *kMenuItems[] = {
        "音量", PASSPORT_TR("城市电台", "城市電台"), PASSPORT_TR("定时播放", "定時播放"), PASSPORT_TR("屏幕设置", "螢幕設定"), PASSPORT_TR("网络设置", "網路設定"), PASSPORT_TR("蓝牙", "藍牙"), "返回",
    };
    static constexpr const char *kCityItems[] = {
        PASSPORT_TR("自动定位", "自動定位"), "北京", "上海", "广州", "深圳", "长沙", "杭州", "成都",
    };
    static constexpr const char *kSleepTimerItems[] = {
        PASSPORT_TR("无定时", "無定時"), PASSPORT_TR("15 分钟", "15 分鐘"), PASSPORT_TR("30 分钟", "30 分鐘"), PASSPORT_TR("60 分钟", "60 分鐘"), PASSPORT_TR("90 分钟", "90 分鐘"), "返回",
    };
    char brightness_item[32];
    char timeout_item[48];
    std::snprintf(brightness_item, sizeof(brightness_item), "亮度 %u%%",
                  static_cast<unsigned>(radio_display_brightness()));
    const uint16_t timeout = radio_display_timeout_seconds();
    if (!timeout) {
        std::snprintf(timeout_item, sizeof(timeout_item), PASSPORT_TR("自动熄屏 关闭", "自動休眠 關閉"));
    } else if (timeout < 60) {
        std::snprintf(timeout_item, sizeof(timeout_item), PASSPORT_TR("自动熄屏 %u 秒", "自動休眠 %u 秒"),
                      static_cast<unsigned>(timeout));
    } else {
        std::snprintf(timeout_item, sizeof(timeout_item), PASSPORT_TR("自动熄屏 %u 分钟", "自動休眠 %u 分鐘"),
                      static_cast<unsigned>(timeout / 60));
    }
    const char *display_items[] = {brightness_item, timeout_item, "返回"};
    static constexpr const char *kWifiMenuItems[] = {
        PASSPORT_TR("连接新网络", "連接新網路"), PASSPORT_TR("已存网络", "已存網路"), "返回",
    };

    const char *const *items = nullptr;
    std::size_t item_count = 0;
    const char *title_text = PASSPORT_TR("设置", "設定");
    const char *hint_text = PASSPORT_TR("上下选择  确定进入", "上下選擇  確定進入");
    switch (page) {
        case RadioSettingsPage::Menu:
            items = kMenuItems;
            item_count = sizeof(kMenuItems) / sizeof(kMenuItems[0]);
            break;
        case RadioSettingsPage::City:
            items = kCityItems;
            item_count = sizeof(kCityItems) / sizeof(kCityItems[0]);
            title_text = PASSPORT_TR("城市电台", "城市電台");
            hint_text = PASSPORT_TR("确定选择  长按返回", "確定選擇  長按返回");
            break;
        case RadioSettingsPage::SleepTimer:
            items = kSleepTimerItems;
            item_count = sizeof(kSleepTimerItems) / sizeof(kSleepTimerItems[0]);
            title_text = PASSPORT_TR("定时播放", "定時播放");
            hint_text = PASSPORT_TR("确定开始  长按返回", "確定開始  長按返回");
            break;
        case RadioSettingsPage::Display:
            items = display_items;
            item_count = sizeof(display_items) / sizeof(display_items[0]);
            title_text = PASSPORT_TR("屏幕设置", "螢幕設定");
            hint_text = PASSPORT_TR("确定切换  长按返回", "確定切換  長按返回");
            break;
        case RadioSettingsPage::WifiMenu:
            items = kWifiMenuItems;
            item_count = sizeof(kWifiMenuItems) / sizeof(kWifiMenuItems[0]);
            title_text = PASSPORT_TR("网络设置", "網路設定");
            hint_text = PASSPORT_TR("确定进入  长按返回", "確定進入  長按返回");
            break;
        default:
            return;
    }

    const bool compact = item_count > 3;
    const bool extra_compact = item_count > 6;
    const bool city_rows = item_count >= 8;
    const int first_y = city_rows ? 34 : (extra_compact ? 39 : (compact ? 45 : 70));
    const int row_height = city_rows ? 27 : (extra_compact ? 29 : (compact ? 32 : 42));
    const int row_gap = city_rows ? 30 : (extra_compact ? 34 : (compact ? 38 : 55));
    s_settings_row_count = item_count;
    if (s_settings_selected >= item_count) s_settings_selected = 0;

    lv_obj_t *title = make_label(s_screen, title_text, 12, 13, 216, kText,
                                 &buddy_font_16);
    set_centered(title);
    for (std::size_t i = 0; i < item_count; ++i) {
        const int y = first_y + static_cast<int>(i) * row_gap;
        s_settings_rows[i] = make_box(s_screen, 24, y, 192, row_height, kPanel, 7);
        s_settings_labels[i] = make_label(s_settings_rows[i], items[i], 0,
                                          city_rows ? 5 :
                                          extra_compact ? 5 : (compact ? 7 : 12),
                                          192, kText);
        set_centered(s_settings_labels[i]);
    }
    apply_settings_selection();
    make_taskbar(s_screen);
    lv_obj_t *hint = make_label(s_screen, hint_text, 12, 291, 216, UI_TEXT);
    set_centered(hint);
}

void build_saved_wifi(const char *const *ssids, std::size_t count,
                      std::size_t selected) {
    reset_transient_objects(Page::Settings);
    s_settings_page = RadioSettingsPage::SavedWifi;
    const std::size_t total = count + 1;
    selected = std::min(selected, total - 1);

    lv_obj_t *title = make_label(s_screen, PASSPORT_TR("已存网络", "已存網路"), 12, 12, 216, kText,
                                 &buddy_font_16);
    set_centered(title);
    lv_obj_t *state = make_label(s_screen,
                                  count ? PASSPORT_TR("上下选择  确定设置", "上下選擇  確定設定") : PASSPORT_TR("无保存网络", "無已存網路"),
                                 12, 40, 216, count ? kMuted : kAmber);
    set_centered(state);

    const std::size_t first = total <= kWifiVisibleRows
                                  ? 0
                                  : std::min(selected > 2 ? selected - 2 : 0,
                                             total - kWifiVisibleRows);
    for (std::size_t row = 0; row < kWifiVisibleRows; ++row) {
        const std::size_t index = first + row;
        if (index >= total) break;
        const bool active = index == selected;
        const int y = 67 + static_cast<int>(row) * 34;
        s_settings_rows[row] = make_box(s_screen, 18, y, 204, 29,
                                        active ? kAmberSoft : kPanel, 5);
        ui_pixel_set_selected(s_settings_rows[row], active, true);
        const char *text = index < count ? ssids[index] : "返回";
        s_settings_labels[row] = make_label(
            s_settings_rows[row], passport::ssid_display(text, &buddy_font_16).c_str(), 8, 6, 188, active ? UI_AMBER : kMuted,
            index < count ? ssid_font(text) : &buddy_font_16);
        set_centered(s_settings_labels[row]);
    }
    make_taskbar(s_screen);
    lv_obj_t *hint = make_label(s_screen, PASSPORT_TR("长按确定返回", "長按確定返回"), 12, 291, 216, UI_TEXT);
    set_centered(hint);
}

void build_wifi_action(const char *ssid, std::size_t selected) {
    reset_transient_objects(Page::Settings);
    s_settings_page = RadioSettingsPage::WifiAction;
    s_settings_selected = selected % 3;
    s_settings_row_count = 3;
    lv_obj_t *title = make_label(s_screen, PASSPORT_TR("网络设置", "網路設定"), 12, 13, 216, kText,
                                 &buddy_font_16);
    set_centered(title);
    lv_obj_t *network = make_label(s_screen, passport::ssid_display(ssid ? ssid : "WIFI", &buddy_font_16).c_str(), 12, 45, 216,
                                   kAmber, ssid_font(ssid));
    set_centered(network);
    static constexpr const char *kItems[] = {PASSPORT_TR("设为首选", "設為首選"), PASSPORT_TR("删除网络", "刪除網路"), "返回"};
    for (std::size_t i = 0; i < 3; ++i) {
        const int y = 83 + static_cast<int>(i) * 55;
        s_settings_rows[i] = make_box(s_screen, 24, y, 192, 42, kPanel, 7);
        s_settings_labels[i] = make_label(s_settings_rows[i], kItems[i], 0, 12,
                                          192, kText);
        set_centered(s_settings_labels[i]);
    }
    apply_settings_selection();
    make_taskbar(s_screen);
    lv_obj_t *hint = make_label(s_screen, PASSPORT_TR("长按确定返回", "長按確定返回"), 12, 291, 216, UI_TEXT);
    set_centered(hint);
}

void build_wifi_delete_confirm(const char *ssid, std::size_t selected) {
    reset_transient_objects(Page::Settings);
    s_settings_page = RadioSettingsPage::WifiDeleteConfirm;
    s_settings_selected = selected % 2;
    s_settings_row_count = 2;
    lv_obj_t *title = make_label(s_screen, PASSPORT_TR("确认删除", "確認刪除"), 12, 18, 216, kText,
                                 &buddy_font_16);
    set_centered(title);
    lv_obj_t *network = make_label(s_screen, passport::ssid_display(ssid ? ssid : "WIFI", &buddy_font_16).c_str(), 12, 55, 216,
                                   kAmber, ssid_font(ssid));
    set_centered(network);
    lv_obj_t *warning = make_label(s_screen, PASSPORT_TR("删除后无法自动连接", "刪除後無法自動連線"), 12, 88, 216,
                                   kMuted);
    set_centered(warning);
    static constexpr const char *kItems[] = {"返回", PASSPORT_TR("确认删除", "確認刪除")};
    for (std::size_t i = 0; i < 2; ++i) {
        const int y = 132 + static_cast<int>(i) * 61;
        s_settings_rows[i] = make_box(s_screen, 24, y, 192, 45, kPanel, 7);
        s_settings_labels[i] = make_label(s_settings_rows[i], kItems[i], 0, 13,
                                          192, kText);
        set_centered(s_settings_labels[i]);
    }
    apply_settings_selection();
}

void build_easter_egg(const char *message) {
    reset_transient_objects(Page::EasterEgg);
    lv_obj_t *title = make_label(s_screen, PASSPORT_TR("蓝牙", "藍牙"), 12, 12, 216, kAmber,
                                 &buddy_font_16);
    set_centered(title);
    s_easter_message = make_label(s_screen, message ? message : PASSPORT_TR("正在加载彩蛋", "正在載入彩蛋"),
                                  12, 146, 216, kText);
    set_centered(s_easter_message);
    make_taskbar(s_screen);
    lv_obj_t *hint = make_label(s_screen, PASSPORT_TR("确定返回", "確定返回"), 12, 291, 216, UI_TEXT);
    set_centered(hint);
}

void update_wifi_list(const WifiNetworkView *networks, std::size_t count,
                      std::size_t selected, bool scanning, bool can_cancel) {
    const char *state_text = scanning ? PASSPORT_TR("正在寻找网络", "正在尋找網路") :
                             count ? PASSPORT_TR("选择网络后输入密码", "選擇網路後輸入密碼") : PASSPORT_TR("未找到网络 · 确定重试", "找不到網路 · 確定重試");
    lv_label_set_text(s_wifi_state, state_text);
    lv_obj_set_style_text_color(s_wifi_state,
                                lv_color_hex(scanning ? kAmber : kMuted), 0);
    if (s_wifi_list_hint) {
        lv_label_set_text(s_wifi_list_hint,
                          can_cancel ? PASSPORT_TR("上下选择 · 长按确定返回", "上下選擇 · 長按確定返回") : PASSPORT_TR("上下选择 · 确定连接", "上下選擇 · 確定連線"));
    }

    const std::size_t first = count <= kWifiVisibleRows
                                  ? 0
                                  : std::min(selected > 2 ? selected - 2 : 0,
                                             count - kWifiVisibleRows);
    for (std::size_t row = 0; row < kWifiVisibleRows; ++row) {
        const std::size_t index = first + row;
        const bool present = index < count;
        const bool active = present && index == selected;
        ui_pixel_set_selected(s_wifi_row_box[row], active, true);
        lv_obj_set_style_bg_color(s_wifi_row_box[row],
                                  lv_color_hex(active ? kAmberSoft : kPanel), 0);
        if (!present) {
            lv_label_set_text(s_wifi_row_ssid[row], "");
            for (int b = 0; b < 3; ++b) {
                lv_obj_set_style_bg_opa(s_wifi_row_bars[row][b], LV_OPA_0, 0);
            }
            continue;
        }

        const uint32_t color = active ? UI_AMBER : kMuted;
        char ssid_disp[34 + 2];
        std::snprintf(ssid_disp, sizeof(ssid_disp), "%s%s",
                      networks[index].secure ? "*" : "", passport::ssid_display(networks[index].ssid, &buddy_font_16).c_str());
        lv_label_set_text(s_wifi_row_ssid[row], ssid_disp);
        lv_obj_set_style_text_font(s_wifi_row_ssid[row],
                                   ssid_font(networks[index].ssid), 0);
        lv_obj_set_style_text_color(s_wifi_row_ssid[row], lv_color_hex(color), 0);
        // 右侧"WiFi 信号"三格:RSSI 分档与首页一致(-60/-75)
        const int rssi = networks[index].rssi;
        const int level = rssi == -128 ? 0 : rssi >= -60 ? 3 : (rssi >= -75 ? 2 : 1);
        for (int b = 0; b < 3; ++b) {
            lv_obj_set_style_bg_color(s_wifi_row_bars[row][b],
                                      lv_color_hex(active ? kGrid : kMuted), 0);
            lv_obj_set_style_bg_opa(s_wifi_row_bars[row][b],
                                    rssi == -128 ? LV_OPA_0 : b < level ? LV_OPA_COVER : LV_OPA_30, 0);
        }
    }
}

void build_wifi_list(const WifiNetworkView *networks, std::size_t count,
                     std::size_t selected, bool scanning, const char *setup_ap_ssid,
                     bool can_cancel) {
    reset_transient_objects(Page::WifiList);
    // The compact UI font contains the complete setup vocabulary. The larger
    // station-title font intentionally contains only station-name glyphs.
    make_label(s_screen, PASSPORT_TR("无线网络", "無線網路"), 12, 12, 216, kText, &ui_font_20);
    s_wifi_state = make_label(s_screen, "", 12, 42, 216, kMuted);
    set_centered(s_wifi_state);

    for (std::size_t row = 0; row < kWifiVisibleRows; ++row) {
        const int y = 68 + static_cast<int>(row) * 34;
        s_wifi_row_box[row] = make_box(s_screen, 12, y, 216, 29, kPanel, 5);
        s_wifi_row_ssid[row] = make_label(s_wifi_row_box[row], "", 9, 6, 172,
                                          kMuted, &buddy_font_16);
        // 右侧"WiFi 信号"三格条:与首页/桌面顶栏同一视觉语言
        for (int b = 0; b < 3; ++b) {
            const int h = 5 + b * 4;
            s_wifi_row_bars[row][b] =
                make_box(s_wifi_row_box[row], 190 + b * 6, 22 - h, 4, h, kMuted, 1);
        }
    }

    make_taskbar(s_screen);
    s_wifi_list_hint = make_label(s_screen, "", 12, 279, 216, UI_TEXT);
    set_centered(s_wifi_list_hint);
    char portal[96];
    if (setup_ap_ssid && setup_ap_ssid[0]) std::snprintf(portal, sizeof(portal), PASSPORT_TR("手机连 %s", "手機連 %s"), setup_ap_ssid);
    else std::snprintf(portal, sizeof(portal), PASSPORT_TR("长按下重新搜索", "長按下重新搜尋"));  // long OK returns
    lv_obj_t *hint = make_label(s_screen, portal, 12, 300, 216, UI_MUTED,
                                &buddy_font_16);
    set_centered(hint);
    update_wifi_list(networks, count, selected, scanning, can_cancel);
}

struct WifiKeyText { const char *cap, *hint; };
// Null hint: an ordinary character that types itself.
WifiKeyText wifi_key_text(WifiKeyboardPage page, const char *key) {
    const bool letters = page == WifiKeyboardPage::Lower || page == WifiKeyboardPage::Upper;
    if (!std::strcmp(key, " ")) return {PASSPORT_TR("空格", "空格"), PASSPORT_TR("确定输入空格", "確定輸入空格")};
    if (!std::strcmp(key, "GO")) return {PASSPORT_TR("连接", "連線"), PASSPORT_TR("确定连接网络", "確定連接網路")};
    if (!std::strcmp(key, "DEL")) return {PASSPORT_TR("删除", "刪除"), PASSPORT_TR("确定删除一位", "確定刪除一位")};
    if (!std::strcmp(key, "ABC")) return {PASSPORT_TR("大写", "大寫"), PASSPORT_TR("确定切换大写字母", "確定切換大寫字母")};
    if (!std::strcmp(key, "abc")) return {letters ? PASSPORT_TR("小写", "小寫") : PASSPORT_TR("字母", "字母"),
                                          PASSPORT_TR("确定切换小写字母", "確定切換小寫字母")};
    if (!std::strcmp(key, "123")) return {PASSPORT_TR("数字", "數字"), PASSPORT_TR("确定切换数字符号", "確定切換數字符號")};
    if (!std::strcmp(key, "#+=")) return {PASSPORT_TR("符号", "符號"), PASSPORT_TR("确定查看更多符号", "確定查看更多符號")};
    return {key, nullptr};
}

// Character keys fill a 6-column grid. Controls always own the bottom row, so
// they never move when the page changes.
void place_wifi_key(lv_obj_t *key, WifiKeyboardPage page, std::size_t i, std::size_t count) {
    const std::size_t first_control = count - passport::wifi_keyboard::kControls;
    const bool control = i >= first_control;
    if (control) lv_obj_set_pos(key, 15 + static_cast<int>(i - first_control) * 42, 249);
    else lv_obj_set_pos(key, 15 + static_cast<int>(i % 6) * 35, 109 + static_cast<int>(i / 6) * 28);
    lv_obj_set_size(key, control ? 38 : 31, 24);
    lv_obj_set_style_text_font(key, control ? &buddy_font_16 : &lv_font_montserrat_14, 0);
    lv_obj_set_style_pad_top(key, control ? 2 : 4, 0);
    lv_label_set_text(key, wifi_key_text(page, radio_ui_wifi_key(page, i)).cap);
}

void focus_wifi_key(lv_obj_t *key, bool active) {
    // Labels have no border and kAmberSoft equals kPanelSoft, so focus needs an
    // explicit high-contrast fill. The ring is an outline: a border would take
    // width from the text and wrap the wider keycaps.
    lv_obj_set_style_bg_color(key, lv_color_hex(active ? UI_AMBER : kPanelSoft), 0);
    lv_obj_set_style_outline_width(key, active ? 2 : 0, 0);
    lv_obj_set_style_outline_color(key, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_text_color(key, lv_color_hex(active ? UI_BG : kText), 0);
}

void update_wifi_keyboard(const char *ssid, const char *password, std::size_t password_length,
                          WifiKeyboardPage page, std::size_t selected,
                          const char *status) {
    lv_label_set_text(s_wifi_keyboard_network, passport::ssid_display(ssid ? ssid : "WIFI", &buddy_font_16).c_str());
    lv_obj_set_style_text_font(s_wifi_keyboard_network, ssid_font(ssid), 0);

    char masked[21];
    passport::wifi_keyboard::mask(masked, password, password_length);
    lv_label_set_text(s_wifi_password_mask, password_length ? masked : PASSPORT_TR("输入密码", "輸入密碼"));
    lv_obj_set_style_text_color(s_wifi_password_mask,
                                lv_color_hex(password_length ? kText : kMuted), 0);

    const std::size_t key_count = radio_ui_wifi_key_count(page);
    if (key_count > 0) selected %= key_count;
    // Holding UP/DOWN moves the focus about nine times a second. Repaint only
    // the two keys that changed unless the whole page is new.
    const bool new_page = s_wifi_drawn_key == kWifiMaxKeys || s_wifi_drawn_page != page;
    for (std::size_t i = 0; i < kWifiMaxKeys; ++i) {
        if (i >= key_count) {
            if (new_page) lv_obj_add_flag(s_wifi_key_label[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (new_page) {
            lv_obj_remove_flag(s_wifi_key_label[i], LV_OBJ_FLAG_HIDDEN);
            place_wifi_key(s_wifi_key_label[i], page, i, key_count);
        }
        if (new_page || (selected != s_wifi_drawn_key && (i == selected || i == s_wifi_drawn_key)))
            focus_wifi_key(s_wifi_key_label[i], i == selected);
    }
    s_wifi_drawn_page = page;
    s_wifi_drawn_key = selected;

    char navigation[112];
    const char *selected_key = radio_ui_wifi_key(page, selected);
    const char *action = !password_length && !std::strcmp(selected_key, "DEL")
        ? PASSPORT_TR("还没有输入密码", "還沒有輸入密碼") : wifi_key_text(page, selected_key).hint;
    if (action) std::snprintf(navigation, sizeof(navigation), "%s", action);
    else std::snprintf(navigation, sizeof(navigation), PASSPORT_TR("确定输入 %s · 已输 %u 位", "確定輸入 %s · 已輸 %u 字元"),
                       selected_key, (unsigned)password_length);
    lv_label_set_text(s_wifi_keyboard_status,
                      status && status[0] ? status : navigation);
    lv_obj_set_style_text_color(s_wifi_keyboard_status,
                                lv_color_hex(status && status[0] ? kRed : UI_TEXT), 0);
}

void build_wifi_keyboard(const char *ssid, const char *password, std::size_t password_length,
                         WifiKeyboardPage page, std::size_t selected,
                         const char *status) {
    reset_transient_objects(Page::WifiKeyboard);
    make_label(s_screen, PASSPORT_TR("输入密码", "輸入密碼"), 12, 10, 216, kText, &ui_font_20);
    s_wifi_keyboard_network = make_label(s_screen, "", 12, 39, 216, kAmber,
                                          &buddy_font_16);
    set_centered(s_wifi_keyboard_network);

    lv_obj_t *password_box = make_box(s_screen, 18, 66, 204, 34, kPanel, 6);
    s_wifi_password_mask = make_label(password_box, PASSPORT_TR("输入密码", "輸入密碼"), 8, 8, 188, kMuted,
                                      &buddy_font_16);
    set_centered(s_wifi_password_mask);

    for (auto &key : s_wifi_key_label) {
        // One styled label per key keeps the keyboard within the 24 KB LVGL
        // heap. A separate box + label for every key exhausted that heap near
        // key 31 and caused an immediate Store access fault.
        key = make_label(s_screen, "", 0, 0, 31, kText, &lv_font_montserrat_14);
        lv_obj_set_style_bg_opa(key, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(key, 0, 0);
        set_centered(key);
    }

    make_taskbar(s_screen);
    s_wifi_keyboard_status = make_label(s_screen, "", 12, 279, 216, UI_TEXT);
    set_centered(s_wifi_keyboard_status);
    lv_obj_t *hint = make_label(s_screen, PASSPORT_TR("按住快移 · 长按确定返回", "按住快移 · 長按確定返回"), 12, 300, 216, UI_MUTED);
    set_centered(hint);
    update_wifi_keyboard(ssid, password, password_length, page, selected, status);
}

void build_wifi_connecting(const char *ssid, const char *detail, bool success = false) {
    reset_transient_objects(Page::WifiConnecting);
    make_label(s_screen, success ? PASSPORT_TR("无线网络已连接", "無線網路已連線") : PASSPORT_TR("正在连接无线网络", "正在連線無線網路"), 12, 37, 216, kText,
               &buddy_font_16);
    lv_obj_t *network = make_label(s_screen, passport::ssid_display(ssid ? ssid : "WIFI", &buddy_font_16).c_str(), 12, 102, 216,
                                   kAmber, ssid_font(ssid));
    set_centered(network);
    s_pair_dot = make_box(s_screen, 108, 151, 24, 24, kAmber, LV_RADIUS_CIRCLE);
    if (success) lv_obj_add_flag(s_pair_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *message = make_label(s_screen, detail ? detail : PASSPORT_TR("正在连接", "正在連線"),
                                   12, 205, 216, kMuted);
    set_centered(message);
}

void apply_phone() {
    if (!s_phone_status || !s_phone_station) return;
    ui_pixel_label_set_text(s_phone_station, s_station_name_text);
    const bool on = phone_relay::connected();
    ui_pixel_label_set_text(s_phone_status, on ? PASSPORT_TR("手机已连接", "手機已連線")
                                               : PASSPORT_TR("等待手机连接", "等待手機連線"));
    ui_pixel_text_color(s_phone_status, on ? kGreen : UI_TEXT_DIM);
}

void build_phone(const char *url) {
    reset_transient_objects(Page::Phone);
    s_main_group = make_box(s_screen, 0, 0, 240, 320, kBackground);
    ui_pixel_top_bar(s_main_group);
    make_label(s_main_group, PASSPORT_TR("手机耳机播放", "手機耳機播放"), 42, 3, 156, UI_TEXT, &buddy_font_16);
    s_phone_station = make_label(s_main_group, "", 12, 34, 216, kText);
    lv_obj_set_height(s_phone_station, 20);
    set_centered(s_phone_station);
    lv_obj_t *qr = lv_qrcode_create(s_main_group);
    lv_qrcode_set_size(qr, 136);
    // Black on white for any theme: scanners need the contrast.
    lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
    lv_qrcode_set_quiet_zone(qr, true);
    lv_obj_set_pos(qr, (240 - 136) / 2, 62);
    lv_qrcode_update(qr, url, std::strlen(url));
    lv_obj_t *address = make_label(s_main_group, url, 12, 204, 216, kText, &lv_font_montserrat_14);
    set_centered(address);
    lv_obj_t *hint = make_label(s_main_group, PASSPORT_TR("手机连同一网络后扫码", "手機連同一網路後掃碼"), 12, 224, 216, UI_TEXT_DIM);
    set_centered(hint);
    s_phone_status = make_label(s_main_group, "", 12, 246, 216, UI_TEXT_DIM);
    set_centered(s_phone_status);
    ui_pixel_footer(s_main_group, PASSPORT_TR("上下换台 · 确定返回", "上下換台 · 確定返回"),
                    PASSPORT_TR("长按上键切回喇叭", "長按上鍵切回喇叭"), &buddy_font_16);
    apply_phone();
}

void timer_callback(lv_timer_t *timer) {
    // Audio and the sleep timer run independently of this visual timer.
    const bool visible = app_registry_screen_is_on();
    lv_timer_set_period(timer, visible ? 50 : 1000);
    if (!visible || s_page == Page::Library) return;
    s_animation += 17;
    if (s_page == Page::Config || s_page == Page::WifiConnecting) {
        if (s_pair_dot) {
            const uint8_t triangle = s_animation < 128 ? s_animation : 255 - s_animation;
            lv_obj_set_style_opa(s_pair_dot, 70 + triangle, 0);
        }
        return;
    }

    if (s_page == Page::Phone) {
        if (lv_tick_get() - s_clock_tick >= 500) {
            s_clock_tick = lv_tick_get();
            apply_phone();
        }
        return;
    }

    if(s_volume_until && (int32_t)(lv_tick_get()-s_volume_until)>=0){s_volume_until=0;apply_sleep_timer();}
    // The audio meter needs 20 Hz; clock and sleep labels only need 1 Hz.
    const uint32_t now = lv_tick_get();
    if (now - s_clock_tick >= 1000) {
        s_clock_tick = now;
        // A phone can leave or reconnect without a key event. Also catch up
        // if a redraw was skipped while another task held the display lock.
        if (s_page == Page::Main && s_phone_wait_shown != (s_network_connected && radio_player_waiting_for_phone()))
            apply_playback();
        if (s_clock) {
            // Keep the same timezone and unsynchronized placeholder as Home.
            char text[8];
            home_clock_format_time(text, sizeof(text));
            ui_pixel_label_set_text(s_clock, text);
        }
        apply_sleep_timer();
    }

    if (++s_battery_ticks >= 100) {
        s_battery_ticks = 0;
        ui_pixel_battery_set(&s_battery, bsp_battery_soc());
    }

    if (s_meter) {
        uint8_t levels[kMeterCount];
        taskENTER_CRITICAL(&s_meter_lock);
        std::memcpy(levels, s_pending_levels, sizeof(levels));
        taskEXIT_CRITICAL(&s_meter_lock);
        if (std::memcmp(levels, s_drawn_levels, sizeof(levels)) != 0) {
            std::memcpy(s_drawn_levels, levels, sizeof(levels));
            lv_obj_invalidate(s_meter);
            apply_grille();
        }
    }
}

}  // namespace

bool radio_ui_init() {
    if (s_screen) return true;
    if (!bsp_lvgl_lock(1000)) return false;
    s_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(s_screen);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(kBackground), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    // start() 紧接着会建立目标页面。这里不预建再清空，避免首次进入 Radio
    // 重复分配整套 LVGL 对象并把启动时间翻倍。
    s_ui_timer = lv_timer_create(timer_callback, 50, nullptr);
    if (s_ui_timer) lv_timer_pause(s_ui_timer);
    bsp_lvgl_unlock();
    return true;
}

void radio_ui_show_library(const radio_library::View &view) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    static lv_obj_t *title, *counter, *hint;
    using radio_library::View;
    // Pausing opens this page, so it wears the theme of the player behind it.
    const bool soft = ui_theme_is_soft();
    if (s_page != Page::Library) {
        reset_transient_objects(Page::Library);
        if (soft) {
            s_main_group = soft_part(s_screen, 0, 0, 240, 320, nullptr);
            ui_soft_background(s_main_group);
        }
        lv_obj_t *parent = soft ? s_main_group : s_screen;
        title = make_label(parent, "", 14, 12, 160, kText);
        lv_obj_set_height(title, 22);
        counter = make_label(parent, "", 176, 14, 50, kMuted, &lv_font_montserrat_14);
        lv_obj_set_style_text_align(counter, LV_TEXT_ALIGN_RIGHT, 0);
        for (std::size_t i = 0; i < View::kRows; ++i) {
            const int y = 40 + 38 * static_cast<int>(i);
            auto *box = soft ? ui_soft_card(parent, 12, y, 216, 34, 11) : make_box(parent, 12, y, 216, 34, UI_SURFACE, 8);
            if (!soft) lv_obj_set_style_border_width(box, 1, 0);
            s_settings_rows[i] = box;
            auto *label = make_label(box, "", 11, soft ? 7 : 6, 194, kText);
            lv_obj_set_height(label, 21);
            s_settings_labels[i] = label;
        }
        hint = soft ? ui_soft_footer(parent, "", PASSPORT_TR("长按确定返回", "長按確定返回"))
                    : ui_pixel_footer(parent, "", PASSPORT_TR("长按确定返回", "長按確定返回"), &buddy_font_16);
    }
    ui_pixel_label_set_text(title, view.title);
    ui_pixel_label_set_text(counter, view.counter);
    ui_pixel_label_set_text(hint, view.hint);
    for (std::size_t i = 0; i < View::kRows; ++i) {
        const bool selected = view.focus == i;
        lv_obj_set_flag(s_settings_rows[i], LV_OBJ_FLAG_HIDDEN, !view.rows[i][0]);
        if (soft) {
            // Same selected and plain cards as the podcast lists.
            ui_pixel_bg_color(s_settings_rows[i], ui_soft_select_color());
            const lv_opa_t opa = ui_theme_is_light() ? (selected ? 225 : 150) : (selected ? 66 : 34);
            if (lv_obj_get_style_bg_opa(s_settings_rows[i], LV_PART_MAIN) != opa)
                lv_obj_set_style_bg_opa(s_settings_rows[i], opa, 0);
            ui_soft_outline(s_settings_rows[i], selected);
        } else {
            ui_pixel_set_selected(s_settings_rows[i], selected, true);
        }
        ui_pixel_label_set_text(s_settings_labels[i], view.rows[i]);
        ui_pixel_text_color(s_settings_labels[i], !selected ? kText : soft ? ui_soft_accent_text_color() : UI_ACCENT);
    }
    bsp_lvgl_unlock();
}

void radio_ui_show_main() {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_main();
    lv_screen_load(s_screen);
    if (s_ui_timer) lv_timer_resume(s_ui_timer);
    bsp_lvgl_unlock();
}

void radio_ui_show_phone(const char *url) {
    if (!s_screen || !url || !bsp_lvgl_lock(500)) return;
    build_phone(url);
    lv_screen_load(s_screen);
    if (s_ui_timer) lv_timer_resume(s_ui_timer);
    bsp_lvgl_unlock();
}

void radio_ui_hide() {
    if (!bsp_lvgl_lock(500)) return;
    if (s_ui_timer) lv_timer_pause(s_ui_timer);
    reset_transient_objects(Page::Main);
    bsp_lvgl_unlock();
}

void radio_ui_show_config(const char *ssid, const char *url) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_config(ssid, url);
    bsp_lvgl_unlock();
}

void radio_ui_deinit() {
    if (!bsp_lvgl_lock(-1)) return;
    if (s_ui_timer) { lv_timer_delete(s_ui_timer); s_ui_timer = nullptr; }
    if (s_screen) { reset_transient_objects(Page::Main); lv_obj_delete(s_screen); s_screen = nullptr; }
    bsp_lvgl_unlock();
}

void radio_ui_show_wifi_list(const WifiNetworkView *networks, std::size_t count,
                             std::size_t selected, bool scanning,
                             const char *setup_ap_ssid, bool can_cancel) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    if (s_page == Page::WifiList && s_wifi_state) {
        update_wifi_list(networks, count, selected, scanning, can_cancel);
    } else {
        build_wifi_list(networks, count, selected, scanning, setup_ap_ssid,
                        can_cancel);
        lv_screen_load(s_screen);
    }
    bsp_lvgl_unlock();
}

void radio_ui_show_wifi_keyboard(const char *ssid, const char *password, std::size_t password_length,
                                 WifiKeyboardPage page, std::size_t selected,
                                 const char *status) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    if (s_page == Page::WifiKeyboard && s_wifi_password_mask) {
        update_wifi_keyboard(ssid, password, password_length, page, selected, status);
    } else {
        build_wifi_keyboard(ssid, password, password_length, page, selected, status);
        lv_screen_load(s_screen);
    }
    bsp_lvgl_unlock();
}

void radio_ui_show_wifi_connecting(const char *ssid, const char *detail) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_wifi_connecting(ssid, detail);
    lv_screen_load(s_screen);
    if (s_ui_timer) lv_timer_resume(s_ui_timer);
    bsp_lvgl_unlock();
}

const char *radio_ui_wifi_key(WifiKeyboardPage page, std::size_t index) {
    return passport::wifi_keyboard::key(page, index);
}

void radio_ui_show_wifi_success(const char *ssid) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_wifi_connecting(ssid, PASSPORT_TR("连接成功 · 确定返回", "連線成功 · 確定返回"), true);
    lv_screen_load(s_screen);
    if (s_ui_timer) lv_timer_pause(s_ui_timer);
    bsp_lvgl_unlock();
}

std::size_t radio_ui_wifi_key_count(WifiKeyboardPage page) {
    return passport::wifi_keyboard::page(page).count;
}

void radio_ui_set_network(bool connected, const char *detail) {
    s_network_connected = connected;
    if (detail) std::snprintf(s_network_detail, sizeof(s_network_detail), "%s", detail);
    if (!s_screen || !bsp_lvgl_lock(250)) return;
    apply_network();
    apply_playback();
    apply_sleep_timer();
    bsp_lvgl_unlock();
}

void radio_ui_set_location(const char *location) {
    std::snprintf(s_location_text, sizeof(s_location_text), "%s",
                  location && location[0] ? location : "NATIONAL");
    if (!s_screen || !bsp_lvgl_lock(250)) return;
    if (s_location) apply_station();
    bsp_lvgl_unlock();
}

void radio_ui_set_station(std::size_t index, std::size_t count,
                          const RadioStation &station) {
    s_station_index = index;
    s_station_count = std::max<std::size_t>(count, 1);
    s_station_frequency = station.frequency_decihz;
    std::snprintf(s_station_name_text, sizeof(s_station_name_text), "%s", station.name);
    std::snprintf(s_station_description_text, sizeof(s_station_description_text), "%s",
                  station.description);
    if (!s_screen || !bsp_lvgl_lock(250)) return;
    apply_station();
    bsp_lvgl_unlock();
}

void radio_ui_set_playback(RadioPlaybackState state, const char *detail) {
    if (state != RadioPlaybackState::Playing) {
        taskENTER_CRITICAL(&s_meter_lock);
        std::memset(s_pending_levels, 0, sizeof(s_pending_levels));
        taskEXIT_CRITICAL(&s_meter_lock);
    }
    s_playback_state = state;
    std::snprintf(s_playback_detail, sizeof(s_playback_detail), "%s",
                  detail && detail[0] ? detail : playback_text());
    if (!s_screen || !bsp_lvgl_lock(250)) return;
    apply_playback();
    apply_sleep_timer();
    bsp_lvgl_unlock();
}

void radio_ui_set_audio_levels(const uint8_t *levels, std::size_t count) {
    if (!levels) return;
    const std::size_t copy_count = std::min(count, kMeterCount);
    taskENTER_CRITICAL(&s_meter_lock);
    std::memcpy(s_pending_levels, levels, copy_count);
    std::memset(s_pending_levels + copy_count, 0, kMeterCount - copy_count);
    taskEXIT_CRITICAL(&s_meter_lock);
}

void radio_ui_show_settings(RadioSettingsPage page, std::size_t selected,
                            uint8_t volume) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    if (s_page == Page::Settings && s_settings_page == page &&
        page != RadioSettingsPage::Volume &&
        page != RadioSettingsPage::Display && s_settings_row_count > 0) {
        s_settings_selected = selected % s_settings_row_count;
        apply_settings_selection();
    } else {
        build_settings(page, selected, volume);
    }
    bsp_lvgl_unlock();
}

void radio_ui_show_saved_wifi(const char *const *ssids, std::size_t count,
                              std::size_t selected) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_saved_wifi(ssids, count, selected);
    bsp_lvgl_unlock();
}

void radio_ui_show_wifi_action(const char *ssid, std::size_t selected) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_wifi_action(ssid, selected);
    bsp_lvgl_unlock();
}

void radio_ui_show_wifi_delete_confirm(const char *ssid, std::size_t selected) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    build_wifi_delete_confirm(ssid, selected);
    bsp_lvgl_unlock();
}

void radio_ui_show_easter_egg(const char *message) {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    if (s_page == Page::EasterEgg && s_easter_message) {
        lv_label_set_text(s_easter_message, message ? message : PASSPORT_TR("正在加载彩蛋", "正在載入彩蛋"));
        lv_obj_remove_flag(s_easter_message, LV_OBJ_FLAG_HIDDEN);
    } else {
        build_easter_egg(message);
    }
    bsp_lvgl_unlock();
}

bool radio_ui_show_easter_egg_frame(const uint8_t *jpeg, std::size_t size,
                                    uint16_t width, uint16_t height) {
    if (!jpeg || !size || !s_screen || !width || !height ||
        kVideoWidth % width != 0 || kVideoHeight % height != 0) {
        ESP_LOGE("radio_ui", "Video frame rejected: jpeg=%p size=%u %ux%u screen=%p",
                 jpeg, static_cast<unsigned>(size),
                 static_cast<unsigned>(width), static_cast<unsigned>(height),
                 s_screen);
        return false;
    }
    const uint16_t scale_x = kVideoWidth / width;
    const uint16_t scale_y = kVideoHeight / height;
    if (scale_x != scale_y || scale_x == 0 || scale_x > kMaxVideoScale) {
        ESP_LOGE("radio_ui", "Video scale invalid %ux%u", scale_x, scale_y);
        return false;
    }
    if (!ensure_direct_video_buffers()) {
        ESP_LOGE("radio_ui", "Video buffers unavailable: work=%p stripe=%p",
                 s_jpeg_work, s_video_stripe);
        return false;
    }
    if (!bsp_lvgl_lock(500)) {
        ESP_LOGE("radio_ui", "LVGL lock timeout for video frame");
        return false;
    }
    if (s_page != Page::EasterEgg) {
        ESP_LOGE("radio_ui", "Video frame page mismatch page=%d", static_cast<int>(s_page));
        bsp_lvgl_unlock();
        return false;
    }

    if (s_video_color_pending) {
        if (!drain_video_color_transfers()) {
            bsp_lvgl_unlock();
            return false;
        }
        s_video_color_pending = false;
    }

    DirectJpegContext context = {
        .data = jpeg,
        .size = size,
        .position = 0,
        .source_width = width,
        .source_height = height,
        .scale = static_cast<uint8_t>(scale_x),
        .failed = false,
    };
    JDEC decoder = {};
    JRESULT result = jd_prepare(&decoder, direct_jpeg_input, s_jpeg_work,
                                kJpegWorkSize, &context);
    if (result == JDR_OK && decoder.width == width && decoder.height == height) {
        result = jd_decomp(&decoder, direct_jpeg_output, 0);
    } else {
        ESP_LOGE("radio_ui", "JPEG prepare failed %d (%ux%u expected %ux%u)",
                 result, decoder.width, decoder.height, width, height);
    }
    if (result != JDR_OK || context.failed) {
        ESP_LOGE("radio_ui", "JPEG decomp failed %d context_failed=%d",
                 result, context.failed);
    }
    bsp_lvgl_unlock();
    return result == JDR_OK && !context.failed;
}

void radio_ui_finish_easter_egg() {
    if (!s_screen || !bsp_lvgl_lock(500)) return;
    release_direct_video_buffers();
    build_main();
    bsp_lvgl_unlock();
}

void radio_ui_set_volume(uint8_t volume) {
    s_volume = volume;
    if (!s_screen || !bsp_lvgl_lock(250)) return;
    apply_volume();
    s_volume_until = lv_tick_get() + 1200;
    s_last_sleep_seconds = UINT32_MAX;
    apply_sleep_timer();
    bsp_lvgl_unlock();
}
