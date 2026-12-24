// 首页(个人主页)应用。
//
// 小内存约束下的三条硬规矩(改动时请保持):
//   1. 头像索引静态存放；显示缓冲仅在首页分配，离开首页即释放;
//   2. 文件 IO(读头像)与网络 IO(拉天气)一律在**不持 LVGL 锁**时完成;
//   3. stop() 必须删屏,与 Launcher 的 launcher_ui_hide() 同理,C3 内部堆没有余量
//      同时容纳两个应用的界面。
//
// 2026-09-13 视觉精致化(全部为"对象拼画 + 低频动画",无 canvas/图片资源):
//   - 昼夜主题:任务里每小时核对,19 点~次日 6 点切夜景(ui_pixel 主题系统);
//   - 天气卡左侧画像素天气图标(晴/少云/阴/雾/雨/雪/雷),拉取中显示四点 spinner;
//   - 无头像空态换全机吉祥物(会眨眼的像素小电视),替代灰色剪影;
//   - 底部白字加墨色错位硬阴影,压在草地上也清晰。
//
// 2026-09-13 晚 · 首页版式重构(上中下三层,用户定稿):
//   顶部:像素块大时钟(5×7 字模拼块,真·像素粗体,直接画在天空上)+ 日期行;
//   中部:组合卡 = 左头像(橙框) + 右侧 天气图标/短语 + 城市 + 温度 + 湿度·风级一行
//        (原两张统计卡降维合并进这一行);
//   底部:名牌卡 = 姓名(20px 标题字) + 个性签名,浮在天空上,草地只留按键提示。
//
// 2026-09-13 深夜 · 绿磷光锁屏改版(参照用户提供的复古终端风参考图):
//   整页黑底 + 磷光绿单色,三列布局:
//   左卡(104×202):人像区(96×140,头像经亮度阈值转 A8 单色) + 姓名 + 签名;
//   右列(120 宽):点阵时钟卡(5×7 字模,每格画 4×4 光点) / 日期+城市+Wi-Fi 卡 /
//                天气卡(单色图标 + 温度 + 短语 + 分隔线 + 风向·风级);
//   底部:240×108 A8 艺术底图全宽出血(tools/gen_band_art.py 生成,内置两张,
//        长按上键切换),电池悬浮在底图右上,按键提示压在底图下缘黑条上。
//   美术显示走 LVGL A8 快速路径(alpha 蒙版 + image_recolor 纯色),已核对
//   lv_draw_sw_img.c:233 与 lv_draw_sw_blend_to_rgb565.c。
#include "apps/home/app_home.h"

#include "companion_bg_mic.h"
#include "apps/home/band_art.h"
#include "apps/home/home_clock.h"
#include "apps/home/home_profile.h"
#include "apps/home/home_upload.h"
#include "apps/home/home_weather.h"
#include "apps/home/home_glucose.h"
#include "apps/voice/time_sync.h"
#include "launcher/app_registry.h"
#include "bsp_display.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "fonts/app_fonts.h"   // buddy_font_16:首页中文动态文本全靠它
#include "ui_pixel.h"
#include "ui/pixel_scene.h"
#include "wifi_manager.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

extern "C" {
#include "bsp_battery.h"
}

#include <algorithm>
#include <ctime>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr char kTag[] = "app_home";

// A8 artwork encodes highlights: keep a dark home scene even in the light theme.
#define kBg (ui_theme_color_on_dark(UI_COLOR_BG))
#define kPhos (ui_theme_color_on_dark(UI_COLOR_TEXT))
#define kPhosDim (ui_theme_color_on_dark(UI_COLOR_TEXT_DIM))
#define kPhosBorder (ui_theme_color_on_dark(UI_COLOR_BORDER))
#define kClock (ui_theme_get() == UI_THEME_NEON || ui_theme_is_studio() ? UI_ACCENT : ui_theme_get() == UI_THEME_PLAYFUL ? ui_theme_color_on_dark(UI_COLOR_SECONDARY) : kPhos)
#define kBand (ui_theme_get() == UI_THEME_NEON || ui_theme_is_studio() ? UI_SECONDARY : ui_theme_get() == UI_THEME_PLAYFUL ? ui_theme_color_on_dark(UI_COLOR_SUCCESS) : UI_AMBER)
#define kTemperature (ui_theme_is_multicolor() ? ui_theme_color_on_dark(UI_COLOR_TERTIARY) : kPhos)
#define kWeatherAccent (ui_theme_color_on_dark(ui_theme_get() == UI_THEME_NEON || ui_theme_is_studio() ? UI_COLOR_SUCCESS : UI_COLOR_ACCENT))

// 兼容既有更新函数的语义色:磷光风格里"强调/在线"都是亮绿,弱化都是暗绿。
#define kText (kPhos)
#define kSub (kPhosDim)
#define kMuted (kPhosDim)
#define kAccent (kPhos)
#define kOnline (kPhos)
#define kOffline (kPhosDim)

// 版式栅格:所有元素都挂在这几个常量上,改一个边距整屏跟着走,不再散落硬编码。
constexpr int kMargin = 12;
constexpr int kContentW = 240 - kMargin * 2;  // 216
constexpr int kInfoLeft = 118; // Visible left edge of time, date and location pin.

constexpr int64_t kWeatherFirstDelayMs = 15000;
// 亮屏时天气每 15 分钟自动刷新(Open-Meteo 当前值本身按 15 分钟更新);
// 空气质量模型更新慢,保持 30 分钟,不增加 TLS 请求次数。
constexpr int64_t kWeatherPeriodMs = 900000;
constexpr int64_t kAirPeriodMs = 1800000;
// 失败(信号差/热点刚连上)后先 30 秒快速重试两次,仍失败再每 2 分钟一次,
// 避免亮屏的一分钟内一直显示"暂无",也不在断网时频繁握手。
constexpr int64_t kWeatherQuickRetryMs = 30000;
constexpr int kWeatherQuickRetries = 2;
constexpr int64_t kWeatherRetryMs = 120000;
// 超过 2 小时的天气在风级行改为显示"几小时前更新",户外断网时不把旧数据当实时。
constexpr int64_t kWeatherStaleSec = 7200;
constexpr int64_t kUploadTimeoutMs = 600000;

// Only the Home worker owns this state. Keep deadlines across app visits so a
// fresh sample does not cause another pair of TLS requests on every return.
struct WeatherSchedule {
    static constexpr unsigned Weather = 1, Air = 2, Both = Weather | Air;
    int64_t weather_due_ms = -1, air_due_ms = -1;
    int weather_failures = 0;
    char lat[HOME_COORD_MAX]{}, lon[HOME_COORD_MAX]{};

    unsigned due(int64_t now, int64_t entered, bool force, const home_profile_t &profile) const {
        if (!profile.lat[0] || !profile.lon[0]) return 0;
        if (force || (lat[0] && (std::strcmp(lat, profile.lat) || std::strcmp(lon, profile.lon)))) return Both;
        if (weather_due_ms < 0 && air_due_ms < 0) return now - entered >= kWeatherFirstDelayMs ? Both : 0;
        return (weather_due_ms <= now ? Weather : 0u) | (air_due_ms <= now ? Air : 0u);
    }

    void begin(unsigned requests, int64_t now, const home_profile_t &profile) {
        std::snprintf(lat, sizeof(lat), "%s", profile.lat);
        std::snprintf(lon, sizeof(lon), "%s", profile.lon);
        // An interrupted request stays due when the next Home worker starts.
        if (requests & Weather) weather_due_ms = now;
        if (requests & Air) air_due_ms = now;
    }

    void finish(unsigned request, int64_t now, esp_err_t result) {
        if (request == Air) {
            air_due_ms = now + kAirPeriodMs;
            return;
        }
        if (result == ESP_OK) {
            weather_failures = 0;
            weather_due_ms = now + kWeatherPeriodMs;
            return;
        }
        ++weather_failures;
        weather_due_ms = now + (weather_failures <= kWeatherQuickRetries
                                ? kWeatherQuickRetryMs : kWeatherRetryMs);
    }
};
WeatherSchedule s_weather_schedule;

// 应用互斥运行,切走时归还,谁在用谁付钱。
std::atomic<bool> s_home_active{false};
// 界面存活开关:home_task 每轮持锁刷新前检查,stop() 删屏前置 false。
// 解决"stop 超时后任务仍活着却去写已删除 label"这一类的 use-after-free。
std::atomic<bool> s_ui_alive{false};
std::atomic<bool> s_force_weather{false};
int64_t s_manual_weather_ms = -30000;
uint8_t s_detail_mode = 0;
lv_obj_t *s_screen = nullptr;
lv_obj_t *s_clk_text = nullptr;        // 顶部左:当前时钟 "23:41"
lv_obj_t *s_wx_text = nullptr;         // 顶部右:天气 "晴 18℃"
lv_obj_t *s_glu_when = nullptr;        // 采样行 "12月8日 23:41 · 3 分钟前"
lv_obj_t *s_glu_value = nullptr;       // 血糖大读数(ui_digits_48)
lv_obj_t *s_glu_delta = nullptr;       // 与上一条相比的差值 "-0.2"
lv_obj_t *s_glu_unit = nullptr;        // 单位 mmol/L 或 mg/dL
lv_obj_t *s_glu_hint = nullptr;        // 未配置 / 等待数据 / 鉴权失败 提示
lv_obj_t *s_glu_arrow_a = nullptr;     // 趋势箭头的杆 + 头(第一组)
lv_obj_t *s_glu_arrow_b = nullptr;
lv_obj_t *s_glu_arrow_c = nullptr;     // 双箭头时的第二组
lv_obj_t *s_glu_arrow_d = nullptr;
lv_obj_t *s_glu_curve = nullptr;       // 近 4 小时曲线
lv_obj_t *s_glu_curve_lo = nullptr;    // 目标范围上下限
lv_obj_t *s_glu_curve_hi = nullptr;
lv_obj_t *s_glu_card_box[3] = {nullptr, nullptr, nullptr};
lv_obj_t *s_glu_card_label[3] = {nullptr, nullptr, nullptr};
lv_obj_t *s_glu_card_value[3] = {nullptr, nullptr, nullptr};
uint32_t s_glu_version_seen = 0;
uint32_t s_glu_color = 0;               // 数值当前颜色(按 mmol/L 阈值)
lv_point_precise_t s_arrow_pts[4][4];   // 箭头折线点(绝对坐标,由 refresh 填)
lv_point_precise_t s_curve_pts[HOME_GLUCOSE_CURVE_POINTS];
lv_point_precise_t s_curve_lo_pts[2];
lv_point_precise_t s_curve_hi_pts[2];
lv_obj_t *s_lbl_date = nullptr;
lv_obj_t *s_wifi_bars[3] = {nullptr, nullptr, nullptr};
ui_pixel_battery_t s_batt = {nullptr, nullptr};
lv_obj_t *s_band_img = nullptr;        // 底部艺术底图
bool s_share_visible = false;
uint8_t s_share_index = 0;
lv_obj_t *s_lbl_name = nullptr;
lv_obj_t *s_lbl_sig = nullptr;
lv_obj_t *s_wicon_zone = nullptr;    // Weather glyph: 22×22, drawn without child objects.
lv_obj_t *s_lbl_city = nullptr;
lv_obj_t *s_lbl_wtext = nullptr;
lv_obj_t *s_lbl_temp = nullptr;
lv_obj_t *s_lbl_humidity = nullptr;  // 湿度 (网格第 1 行左)
lv_obj_t *s_lbl_wind = nullptr;      // 风向 (网格第 1 行右)
lv_obj_t *s_lbl_feels = nullptr;     // 体感 (网格第 2 行左)
lv_obj_t *s_lbl_stat = nullptr;      // 状态 (网格第 2 行右)
lv_obj_t *s_lbl_footer = nullptr;
uint8_t s_band_index = 0;
lv_image_dsc_t s_band_dsc[2];
uint16_t s_wicon_code = 0;
bool s_wicon_visible = false;
uint8_t s_spin_phase = 0;
bool s_wicon_spinning = false;
bool s_weather_fetching = false;
TaskHandle_t s_task_handle = nullptr;
std::atomic<bool> s_worker_running{false};

// ---- 天气像素图标:WMO 码 → 方块拼画,与整机"积木"图标语言同源 ----
void update_weather_labels(const home_profile_t *prof);  // 定义在本段之后
lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                     lv_text_align_t align);

lv_obj_t *px_container(lv_obj_t *parent, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    return o;
}

lv_obj_t *px_block(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    return o;
}

// Stepped contours share a one-pixel edge and two-pixel accents at native size.
void wicon_cloud(pixel_scene::Ink &ink, int x, int y) {
    const uint32_t edge = kPhos;
    ink.box(x + 8, y, 5, 1, edge);
    ink.box(x + 6, y + 1, 2, 2, edge);
    ink.box(x + 13, y + 1, 2, 2, edge);
    ink.box(x + 3, y + 3, 4, 1, edge);
    ink.box(x + 15, y + 3, 2, 1, edge);
    ink.box(x + 1, y + 4, 2, 1, edge);
    ink.box(x + 17, y + 4, 2, 1, edge);
    ink.box(x, y + 5, 1, 4, edge);
    ink.box(x + 19, y + 5, 1, 4, edge);
    ink.box(x + 1, y + 9, 2, 1, edge);
    ink.box(x + 17, y + 9, 2, 1, edge);
    ink.box(x + 3, y + 10, 14, 1, edge);
    ink.box(x + 4, y + 8, 12, 1, kPhosDim);
}

void draw_weather_icon_event(lv_event_t *event) {
    if (!s_wicon_visible) return;
    pixel_scene::Ink ink(event);
    if (s_wicon_spinning) {
        static constexpr int dots[4][2] = {{10, 3}, {16, 9}, {10, 15}, {4, 9}};
        for (int i = 0; i < 4; ++i)
            ink.box(dots[i][0], dots[i][1], 3, 3, i == s_spin_phase ? kPhos : kPhosDim);
        return;
    }
    const uint32_t sun = ui_theme_is_multicolor()
        ? ui_theme_color_on_dark(UI_COLOR_WARNING) : kPhos;
    const uint32_t water = ui_theme_is_multicolor()
        ? ui_theme_color_on_dark(UI_COLOR_SECONDARY) : kPhos;
    const uint16_t code = s_wicon_code;
    if (code == 0) {
        // Open solar disc with eight short, balanced rays.
        ink.box(8, 6, 6, 2, sun); ink.box(8, 14, 6, 2, sun);
        ink.box(6, 8, 2, 6, sun); ink.box(14, 8, 2, 6, sun);
        ink.box(10, 1, 2, 3, sun); ink.box(10, 18, 2, 3, sun);
        ink.box(1, 10, 3, 2, sun); ink.box(18, 10, 3, 2, sun);
        ink.box(3, 3, 2, 2, sun); ink.box(17, 3, 2, 2, sun);
        ink.box(3, 17, 2, 2, sun); ink.box(17, 17, 2, 2, sun);
        return;
    }
    if (code == 1 || code == 2) {
        // The sun peeks above the cloud; keep the foreground outline clear.
        ink.box(14, 3, 4, 1, sun); ink.box(13, 4, 1, 2, sun);
        ink.box(18, 4, 1, 3, sun); ink.box(16, 0, 1, 2, sun);
        ink.box(20, 2, 2, 1, sun); ink.box(20, 6, 2, 1, sun);
        wicon_cloud(ink, 1, 8);
        return;
    }
    const bool fog = code == 45 || code == 48;
    const bool rain = (code >= 51 && code <= 67) || (code >= 80 && code <= 82);
    const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    const bool thunder = code >= 95;
    wicon_cloud(ink, 1, fog || rain || snow || thunder ? 2 : 5);
    if (fog) {
        ink.box(3, 16, 11, 1, kPhosDim); ink.box(16, 16, 3, 1, kPhosDim);
        ink.box(5, 19, 13, 1, kPhosDim);
    } else if (rain) {
        for (int x : {5, 11, 17}) {
            ink.box(x, 16, 1, 2, water); ink.box(x - 1, 18, 1, 2, water);
        }
    } else if (snow) {
        for (int x : {6, 15}) {
            ink.box(x, 16, 1, 5, water); ink.box(x - 2, 18, 5, 1, water);
        }
    } else if (thunder) {
        ink.box(11, 14, 3, 2, sun); ink.box(9, 16, 4, 2, sun);
        ink.box(11, 18, 2, 1, sun); ink.box(10, 19, 2, 2, sun);
    }
}

void wicon_clear(void) {
    s_wicon_visible = false;
    s_wicon_spinning = false;
    if (s_ui_alive.load() && s_wicon_zone) lv_obj_invalidate(s_wicon_zone);
}

void weather_icon_draw(uint16_t code) {
    s_wicon_code = code;
    s_wicon_visible = true;
    s_wicon_spinning = false;
    if (s_wicon_zone) lv_obj_invalidate(s_wicon_zone);
}

void weather_spinner_draw(void) {
    s_spin_phase = 0;
    s_wicon_visible = true;
    s_wicon_spinning = true;
    if (s_wicon_zone) lv_obj_invalidate(s_wicon_zone);
}

void weather_icon_spin_tick(void) {
    if (!s_wicon_spinning || !s_ui_alive.load() || !s_wicon_zone) return;
    s_spin_phase = (s_spin_phase + 1) & 3;
    lv_obj_invalidate(s_wicon_zone);
}

// 天气区整体刷新:文字行 + 左侧图标。调用方需已持 LVGL 锁。
void refresh_weather_ui(void) {
    if (!s_ui_alive.load() || s_screen == nullptr) return;
    home_profile_t prof;
    home_profile_get(&prof);
    update_weather_labels(&prof);
    if (prof.lat[0] == '\0') {
        wicon_clear();                       // 未设城市:只留文字提示
    } else if (s_weather_fetching) {
        weather_spinner_draw();
    } else {
        home_weather_t w;
        if (home_weather_get(&w) && w.valid) {
            weather_icon_draw(w.code);
        } else {
            wicon_clear();                   // 无数据:不画,文字会提示"获取中"
        }
    }
}

// ---- 点阵时钟 ----
// 5×7 字模(行位掩码,bit4=最左列),每个点亮格画一个 4×4 光点(格距 5),
// 呈现 LED 点阵质感,与磷光锁屏参考图一致。不依赖任何字体文件。
constexpr int kCell = 5;             // 格距 → 数字 25×35
constexpr int kDot = 4;              // 光点边长(留 1px 缝出点阵感)
constexpr int kDigitW = 5 * kCell;   // 25
constexpr int kClockH = 7 * kCell;   // 35
constexpr uint8_t kDashGlyphIdx = 10;
const uint8_t kDigitGlyphs[11][7] = {
    {0x1F, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1F},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
    {0x1F, 0x01, 0x01, 0x1F, 0x10, 0x10, 0x1F},  // 2
    {0x1F, 0x01, 0x01, 0x0F, 0x01, 0x01, 0x1F},  // 3
    {0x11, 0x11, 0x11, 0x1F, 0x01, 0x01, 0x01},  // 4
    {0x1F, 0x10, 0x10, 0x1F, 0x01, 0x01, 0x1F},  // 5
    {0x1F, 0x10, 0x10, 0x1F, 0x11, 0x11, 0x1F},  // 6
    {0x1F, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04},  // 7
    {0x1F, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x1F},  // 8
    {0x1F, 0x11, 0x11, 0x1F, 0x01, 0x01, 0x1F},  // 9
    {0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00},  // '-' 占位
};

// ---- 血糖面板 ----
// 趋势用中文文字表达,与 Nightscout direction 一一对应。
static const char *glucose_trend_text(uint8_t trend) {
    switch (trend) {
        case HOME_GLUCOSE_TREND_DOUBLE_UP: return "快速上升";
        case HOME_GLUCOSE_TREND_SINGLE_UP: return "上升";
        case HOME_GLUCOSE_TREND_FORTY_FIVE_UP: return "缓慢上升";
        case HOME_GLUCOSE_TREND_FLAT: return "平稳";
        case HOME_GLUCOSE_TREND_FORTY_FIVE_DOWN: return "缓慢下降";
        case HOME_GLUCOSE_TREND_SINGLE_DOWN: return "下降";
        case HOME_GLUCOSE_TREND_DOUBLE_DOWN: return "快速下降";
        default: return "";
    }
}

// 数值文本:mmol 格式 "5.6"/"12.3",mg/dL 为整数 "123"。真值恒存 mmol×10,mg/dL 显示时换回并四舍五入。
static void glucose_format(uint16_t mmol_x10, bool mgdl, char *buf, size_t len) {
    if (mgdl) snprintf(buf, len, "%d", (int)(mmol_x10 * 18.016 / 10.0 + 0.5));
    else snprintf(buf, len, "%u.%u", mmol_x10 / 10, mmol_x10 % 10);
}

// 按数值取色:颜色阈值以 mmol/L 为准,4.0–9.9 绿,<4.0 红,≥10 黄。
static uint32_t glucose_color(uint16_t mmol_x10) {
    if (mmol_x10 < 40) return ui_theme_color_on_dark(UI_COLOR_DANGER);
    if (mmol_x10 >= 100) return ui_theme_color_on_dark(UI_COLOR_WARNING);
    return ui_theme_color_on_dark(UI_COLOR_SUCCESS);
}

// ---- 血糖主区 ----
// 版面(240×320):顶部两行小字 / 48px 大读数 + 趋势箭头 + 差值 / 单位 /
// 近 4 小时曲线 / IOB·COB·BASAL 三张卡片。
constexpr int kGluValueX = 39, kGluValueY = 66, kGluValueW = 120, kGluValueH = 56;
constexpr int kArrowBoxX = 165, kArrowBoxY = 66, kArrowBoxSize = 36;
constexpr int kGluUnitY = 124;
constexpr int kCurveX = 18, kCurveY = 152, kCurveW = 204, kCurveH = 84;
constexpr int kCardY = 242, kCardW = 66, kCardH = 40, kCardGap = 6;
constexpr int kCurveLo = 39, kCurveHi = 100;   // 目标范围 3.9–10.0 mmol/L

// 趋势箭头:每个方向由一根杆 + 一个 V 形头组成,都是 lv_line。
// 双箭头再画一组,沿垂直方向偏移。坐标相对箭头盒(36×36,中心 18,18)。
static void arrow_group(lv_obj_t *shaft, lv_obj_t *head, lv_point_precise_t *pts,
                        float cx, float cy, float dx, float dy, uint32_t color) {
    const float half = 16.0f, hl = 11.0f, hw = 7.0f;
    const float tx = cx - dx * half, ty = cy - dy * half;   // 尾
    const float px = cx + dx * half, py = cy + dy * half;   // 尖
    const float nx = -dy, ny = dx;                          // 垂线
    pts[0] = {(lv_value_precise_t)tx, (lv_value_precise_t)ty};
    pts[1] = {(lv_value_precise_t)px, (lv_value_precise_t)py};
    pts[2] = {(lv_value_precise_t)(px - dx * hl + nx * hw), (lv_value_precise_t)(py - dy * hl + ny * hw)};
    pts[3] = {(lv_value_precise_t)px, (lv_value_precise_t)py};
    pts[4] = {(lv_value_precise_t)(px - dx * hl - nx * hw), (lv_value_precise_t)(py - dy * hl - ny * hw)};
    lv_line_set_points(shaft, pts, 2);
    lv_line_set_points(head, pts + 2, 3);
    lv_obj_set_style_line_color(shaft, lv_color_hex(color), 0);
    lv_obj_set_style_line_color(head, lv_color_hex(color), 0);
    lv_obj_remove_flag(shaft, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_HIDDEN);
}

void glucose_arrow_refresh(uint8_t trend, uint32_t color) {
    if (!s_glu_arrow_a) return;
    // 第二组默认隐藏;只有双箭头时显示
    lv_obj_add_flag(s_glu_arrow_c, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_glu_arrow_d, LV_OBJ_FLAG_HIDDEN);
    if (trend == HOME_GLUCOSE_TREND_NONE) {
        lv_obj_add_flag(s_glu_arrow_a, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_glu_arrow_b, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float dx = 0, dy = 0;
    bool twin = false;
    switch (trend) {
        case HOME_GLUCOSE_TREND_DOUBLE_UP: dx = 0; dy = -1; twin = true; break;
        case HOME_GLUCOSE_TREND_SINGLE_UP: dx = 0; dy = -1; break;
        case HOME_GLUCOSE_TREND_FORTY_FIVE_UP: dx = 0.7071f; dy = -0.7071f; break;
        case HOME_GLUCOSE_TREND_FLAT: dx = 1; dy = 0; break;
        case HOME_GLUCOSE_TREND_FORTY_FIVE_DOWN: dx = 0.7071f; dy = 0.7071f; break;
        case HOME_GLUCOSE_TREND_SINGLE_DOWN: dx = 0; dy = 1; break;
        case HOME_GLUCOSE_TREND_DOUBLE_DOWN: dx = 0; dy = 1; twin = true; break;
        default: break;
    }
    const float cx = kArrowBoxSize / 2.0f, cy = kArrowBoxSize / 2.0f;
    arrow_group(s_glu_arrow_a, s_glu_arrow_b, s_arrow_pts[0], cx, cy, dx, dy, color);
    if (twin) {
        // 沿垂直方向错开 8px,形成 ⇈ / ⇊
        const float nx = -dy * 8.0f, ny = dx * 8.0f;
        arrow_group(s_glu_arrow_c, s_glu_arrow_d, s_arrow_pts[1], cx + nx, cy + ny, dx, dy, color);
    }
}

// 曲线:横轴均匀铺满曲线宽度,纵轴按数据自适应(至少覆盖 4.0 mmol/L),
// 这样平稳期也能看出起伏。超出可视范围的读数被钳到底/顶。
void glucose_curve_refresh(const home_glucose_t &g, uint32_t color) {
    if (!s_glu_curve) return;
    const int n = g.curve_count;
    if (n < 2) {
        lv_obj_add_flag(s_glu_curve, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_glu_curve_lo, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_glu_curve_hi, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int lo = g.curve[0], hi = g.curve[0];
    for (int i = 1; i < n; ++i) {
        if (g.curve[i] < lo) lo = g.curve[i];
        if (g.curve[i] > hi) hi = g.curve[i];
    }
    if (hi - lo < 40) {           // 至少 4.0 mmol/L 的纵向跨度
        const int mid = (hi + lo) / 2;
        lo = mid - 20;
        hi = mid + 20;
    }
    const int pad = (hi - lo) / 6;
    lo -= pad;
    hi += pad;

    // 坐标相对曲线框(子对象),不要再加框的绝对位置
    const int x0 = 5, x1 = kCurveW - 5;
    const int y0 = 8, y1 = kCurveH - 8;
    auto to_y = [&](int v) {
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        return y1 - (int)((long)(v - lo) * (y1 - y0) / (hi - lo));
    };
    for (int i = 0; i < n; ++i) {
        s_curve_pts[i].x = (lv_value_precise_t)(x0 + (long)i * (x1 - x0) / (n - 1));
        s_curve_pts[i].y = (lv_value_precise_t)to_y(g.curve[i]);
    }
    lv_line_set_points(s_glu_curve, s_curve_pts, (uint32_t)n);
    lv_obj_set_style_line_color(s_glu_curve, lv_color_hex(color), 0);
    lv_obj_remove_flag(s_glu_curve, LV_OBJ_FLAG_HIDDEN);

    // 目标范围两条参考线;出了画面就藏起来,不画到框外
    auto range_line = [&](lv_obj_t *line, lv_point_precise_t *pts, int v) {
        if (v < lo || v > hi) {
            lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        pts[0] = {(lv_value_precise_t)x0, (lv_value_precise_t)to_y(v)};
        pts[1] = {(lv_value_precise_t)x1, (lv_value_precise_t)to_y(v)};
        lv_line_set_points(line, pts, 2);
        lv_obj_remove_flag(line, LV_OBJ_FLAG_HIDDEN);
    };
    range_line(s_glu_curve_lo, s_curve_lo_pts, kCurveLo);
    range_line(s_glu_curve_hi, s_curve_hi_pts, kCurveHi);
}

// 三张指标卡:取不到值显示 --,不拿 0 冒充。
void glucose_cards_refresh(const home_glucose_t &g) {
    char buf[16];
    if (s_glu_card_value[0]) {
        if (g.has_iob) std::snprintf(buf, sizeof(buf), "%.1fU", g.iob);
        else std::snprintf(buf, sizeof(buf), "--");
        lv_label_set_text(s_glu_card_value[0], buf);
    }
    if (s_glu_card_value[1]) {
        if (g.has_cob) std::snprintf(buf, sizeof(buf), "%.0fg", g.cob);
        else std::snprintf(buf, sizeof(buf), "--");
        lv_label_set_text(s_glu_card_value[1], buf);
    }
    if (s_glu_card_value[2]) {
        if (g.has_basal) std::snprintf(buf, sizeof(buf), "%.2f", g.basal);
        else std::snprintf(buf, sizeof(buf), "--");
        lv_label_set_text(s_glu_card_value[2], buf);
    }
}

void glucose_panel_refresh() {
    if (!s_glu_value) return;
    home_glucose_t g;
    home_glucose_get(&g);
    const uint32_t color = g.valid ? glucose_color(g.mmol_x10) : kPhos;
    s_glu_color = color;

    if (g.valid) {
        char buf[8];
        glucose_format(g.mmol_x10, g.unit_mgdl, buf, sizeof(buf));
        lv_label_set_text(s_glu_value, buf);
        lv_label_set_text(s_glu_unit, g.unit_mgdl ? "mg/dL" : "mmol/L");
        if (g.has_delta) {
            const int d = g.delta_x10;
            const int mag = d < 0 ? -d : d;
            std::snprintf(buf, sizeof(buf), "%s%d.%d", d < 0 ? "-" : "+", mag / 10, mag % 10);
            lv_label_set_text(s_glu_delta, buf);
        } else {
            lv_label_set_text(s_glu_delta, "");
        }
    } else {
        lv_label_set_text(s_glu_value, "");
        lv_label_set_text(s_glu_unit, "");
        lv_label_set_text(s_glu_delta, "");
    }
    lv_obj_set_style_text_color(s_glu_value, lv_color_hex(color), 0);
    lv_obj_set_style_text_color(s_glu_unit, lv_color_hex(color), 0);
    lv_obj_set_style_text_color(s_glu_delta, lv_color_hex(color), 0);
    glucose_arrow_refresh(g.valid ? (uint8_t)g.trend : HOME_GLUCOSE_TREND_NONE, color);
    glucose_curve_refresh(g, color);
    glucose_cards_refresh(g);

    // 采样行:月日 + 时:分,再加距今多久
    if (s_glu_when) {
        char buf[64];
        if (g.valid && g.sample_epoch) {
            time_t t = (time_t)g.sample_epoch + time_sync_tz_offset_sec();
            struct tm tmv;
            gmtime_r(&t, &tmv);
            char ago[32] = "";
            const time_t now = time(nullptr);
            if (now > (time_t)g.sample_epoch && home_clock_valid()) {
                long mins = (long)((now - (time_t)g.sample_epoch) / 60);
                if (mins < 1) std::snprintf(ago, sizeof(ago), " · 刚刚");
                else if (mins < 60) std::snprintf(ago, sizeof(ago), " · %ld 分钟前", mins);
                else std::snprintf(ago, sizeof(ago), " · %ld 小时前", mins / 60);
            }
            std::snprintf(buf, sizeof(buf), "%d月%d日 %02d:%02d%s", tmv.tm_mon + 1, tmv.tm_mday,
                          tmv.tm_hour, tmv.tm_min, ago);
        } else {
            std::snprintf(buf, sizeof(buf), "尚未取到读数");
        }
        lv_label_set_text(s_glu_when, buf);
    }

    if (s_glu_hint) {
        if (!g.configured) {
            lv_label_set_text(s_glu_hint, "未配置");
            lv_obj_remove_flag(s_glu_hint, LV_OBJ_FLAG_HIDDEN);
        } else if (!g.valid) {
            lv_label_set_text(s_glu_hint, g.auth_failed ? "鉴权失败" : "等待数据");
            lv_obj_remove_flag(s_glu_hint, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_glu_hint, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void glucose_panel_create(lv_obj_t *parent) {
    // 顶部左:当前时钟;顶部右:天气
    s_clk_text = make_label(parent, &lv_font_montserrat_16, kPhos, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_pos(s_clk_text, 18, 27);
    lv_obj_set_size(s_clk_text, 60, 20);
    lv_label_set_text(s_clk_text, "--:--");

    s_wx_text = make_label(parent, &buddy_font_16, kPhosDim, LV_TEXT_ALIGN_RIGHT);
    lv_obj_set_pos(s_wx_text, 118, 27);
    lv_obj_set_size(s_wx_text, 104, 20);
    lv_label_set_long_mode(s_wx_text, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_wx_text, "");

    // 采样行
    s_glu_when = make_label(parent, &buddy_font_16, kPhosDim, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_pos(s_glu_when, 10, 47);
    lv_obj_set_size(s_glu_when, 220, 20);
    lv_label_set_long_mode(s_glu_when, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text(s_glu_when, "");

    // 大读数(右对齐,箭头贴在它右侧)
    s_glu_value = make_label(parent, &ui_digits_48, kPhos, LV_TEXT_ALIGN_RIGHT);
    lv_obj_set_pos(s_glu_value, kGluValueX, kGluValueY);
    lv_obj_set_size(s_glu_value, kGluValueW, kGluValueH);
    lv_label_set_text(s_glu_value, "");

    // 箭头盒:两根杆 + 两套头,双箭头时才用到后两个
    lv_obj_t *box = px_container(parent, kArrowBoxX, kArrowBoxY, kArrowBoxSize, kArrowBoxSize);
    s_glu_arrow_a = lv_line_create(box);
    s_glu_arrow_b = lv_line_create(box);
    s_glu_arrow_c = lv_line_create(box);
    s_glu_arrow_d = lv_line_create(box);
    lv_obj_t *lines[4] = {s_glu_arrow_a, s_glu_arrow_b, s_glu_arrow_c, s_glu_arrow_d};
    for (lv_obj_t *ln : lines) {
        lv_obj_set_style_line_width(ln, 4, 0);
        lv_obj_set_style_line_rounded(ln, true, 0);
        lv_obj_add_flag(ln, LV_OBJ_FLAG_HIDDEN);
    }

    // 差值
    s_glu_delta = make_label(parent, &lv_font_montserrat_14, kPhos, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_pos(s_glu_delta, kArrowBoxX - 6, kGluValueY + 38);
    lv_obj_set_size(s_glu_delta, kArrowBoxSize + 12, 18);
    lv_label_set_text(s_glu_delta, "");

    // 单位
    s_glu_unit = make_label(parent, &buddy_font_16, kPhos, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_pos(s_glu_unit, 10, kGluUnitY);
    lv_obj_set_size(s_glu_unit, 220, 20);
    lv_label_set_text(s_glu_unit, "");

    // 提示(未配置 / 等待数据 / 鉴权失败)
    s_glu_hint = make_label(parent, &buddy_font_16, kPhosDim, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_pos(s_glu_hint, 10, kGluValueY + 16);
    lv_obj_set_size(s_glu_hint, 220, 20);
    lv_label_set_long_mode(s_glu_hint, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_add_flag(s_glu_hint, LV_OBJ_FLAG_HIDDEN);

    // 曲线框
    lv_obj_t *cbox = px_container(parent, kCurveX, kCurveY, kCurveW, kCurveH);
    lv_obj_set_style_radius(cbox, 4, 0);
    lv_obj_set_style_border_width(cbox, 1, 0);
    lv_obj_set_style_border_color(cbox, lv_color_hex(kPhosBorder), 0);
    lv_obj_set_style_bg_color(cbox, lv_color_hex(ui_theme_color_on_dark(UI_COLOR_SURFACE)), 0);
    lv_obj_set_style_bg_opa(cbox, LV_OPA_COVER, 0);
    s_glu_curve = lv_line_create(cbox);
    s_glu_curve_lo = lv_line_create(cbox);
    s_glu_curve_hi = lv_line_create(cbox);
    lv_obj_set_style_line_width(s_glu_curve, 2, 0);
    lv_obj_set_style_line_rounded(s_glu_curve, true, 0);
    for (lv_obj_t *ln : {s_glu_curve_lo, s_glu_curve_hi}) {
        lv_obj_set_style_line_width(ln, 1, 0);
        lv_obj_set_style_line_color(ln, lv_color_hex(kPhosBorder), 0);
    }

    // 三张指标卡
    const int cards_x0 = (240 - (kCardW * 3 + kCardGap * 2)) / 2;
    const char *labels[3] = {"IOB", "COB", "BASAL"};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *card = px_container(parent, cards_x0 + i * (kCardW + kCardGap), kCardY, kCardW, kCardH);
        lv_obj_set_style_radius(card, 4, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(kPhosBorder), 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(ui_theme_color_on_dark(UI_COLOR_SURFACE)), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        s_glu_card_box[i] = card;

        lv_obj_t *lab = make_label(card, &lv_font_montserrat_10, kPhosDim, LV_TEXT_ALIGN_CENTER);
        lv_obj_set_pos(lab, 0, 4);
        lv_obj_set_size(lab, kCardW, 14);
        lv_label_set_text(lab, labels[i]);
        s_glu_card_label[i] = lab;

        lv_obj_t *val = make_label(card, &lv_font_montserrat_16, kPhos, LV_TEXT_ALIGN_CENTER);
        lv_obj_set_pos(val, 0, 18);
        lv_obj_set_size(val, kCardW, 20);
        lv_label_set_long_mode(val, LV_LABEL_LONG_MODE_CLIP);
        lv_label_set_text(val, "--");
        s_glu_card_value[i] = val;
    }

    glucose_panel_refresh();
}

// 顶部时钟:只更新文本,不再逐秒重绘点阵槽。
void update_clock_labels() {
    if (!s_clk_text) return;
    if (home_clock_valid()) {
        char time_buf[8];
        home_clock_format_time(time_buf, sizeof(time_buf));
        lv_label_set_text(s_clk_text, time_buf);
    } else {
        lv_label_set_text(s_clk_text, "--:--");
    }
}

void update_battery_label() {
    ui_pixel_battery_set_on_dark(&s_batt, bsp_battery_soc());

    const bool connected = WifiManager::GetInstance().IsConnected();
    int bars = 0;
    uint32_t color = kOffline;
    if (connected) {
        const int rssi = WifiManager::GetInstance().GetRssi();
        bars = rssi >= -60 ? 3 : (rssi >= -75 ? 2 : 1);
        color = kOnline;
    }
    ui_pixel_wifi_bars_set(s_wifi_bars, bars, color);
}

// 顶部右侧只显示"天气短语 + 温度",城市写在资料里,首页不再重复。
void update_weather_labels(const home_profile_t *prof) {
    if (!s_ui_alive.load() || !s_wx_text) return;
    if (prof->lat[0] == '\0') {
        lv_label_set_text(s_wx_text, "");
        return;
    }
    home_weather_t w;
    if (home_weather_get(&w) && w.valid) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s %d°", home_weather_code_text(w.code),
                      static_cast<int>(w.temp_c));
        lv_label_set_text(s_wx_text, buf);
    } else {
        lv_label_set_text(s_wx_text, s_weather_fetching ? "更新中" : "");
    }
}

void footer_set(const char *text, const lv_font_t *font, uint32_t color) {
    if (lv_obj_get_style_text_font(s_lbl_footer, LV_PART_MAIN) != font)
        lv_obj_set_style_text_font(s_lbl_footer, font, 0);
    ui_pixel_text_color(s_lbl_footer, color);
    ui_pixel_label_set_text(s_lbl_footer, text);

}

void update_footer_label() {
    if (home_upload_active()) {
        footer_set(home_upload_url(), &lv_font_montserrat_14, kPhos);
        return;
    }

    if (s_detail_mode == 1) {
        footer_set("长按上刷新 · 长按下设置", &buddy_font_16, kPhosDim);
        return;
    }
    if (s_detail_mode == 2) {
        if (!WifiManager::GetInstance().IsConnected()) {
            footer_set("未连接无线网络", &buddy_font_16, kPhos);
            return;
        }
        home_weather_t w;
        const bool ok = home_weather_get(&w);
        const std::string ip = WifiManager::GetInstance().GetIpAddress();
        char line[48];
        char age[24] = "暂无天气";
        if (ok && w.valid) {
            home_weather_age_text(w.updated_at,
                                  home_clock_valid() ? static_cast<int64_t>(std::time(nullptr)) : 0,
                                  age, sizeof(age));
        }
        std::snprintf(line, sizeof(line), "%s · 确定刷新", age);
        footer_set(line, &buddy_font_16, kPhos);
        return;
    }
    if (s_detail_mode == 3) {
        home_air_quality_t air;
        if (WifiManager::GetInstance().IsConnected() && home_air_quality_get(&air)) {
            char line[48];
            std::snprintf(line, sizeof(line), "PM2.5 %u.%u ug/m3",
                          (unsigned)(air.pm25_x10 / 10), (unsigned)(air.pm25_x10 % 10));
            footer_set(line, &lv_font_montserrat_14, kPhos);
        } else {
            footer_set("PM2.5 暂无数据", &buddy_font_16, kPhos);
        }
        return;
    }
    if (s_detail_mode == 4) {
        footer_set("Open-Meteo/CAMS 估算", &buddy_font_16, kPhos);
        return;
    }
    footer_set("上名片 · 下详情 · 确定应用", &buddy_font_16, kPhosDim);
}

void apply_profile(const home_profile_t *prof) {
    // 姓名/签名不再上首页,资料只影响天气与血糖配置。
    (void)prof;
    refresh_weather_ui();
}

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                     lv_text_align_t align) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, align, 0);
    return label;
}

// Passport paper details are drawn on demand without retained child objects.
void create_ui() {
    s_screen = lv_obj_create(nullptr);
    lv_obj_set_style_pad_all(s_screen, 0, 0);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(kBg), 0);
    lv_obj_set_style_border_width(s_screen, 0, 0);

    // ---- 状态栏 (y0..24):Wi-Fi 信号 + 电池,回到最顶部 ----
    lv_obj_t *top = ui_pixel_top_bar(s_screen);
    if (ui_theme_get() == UI_THEME_PLAYFUL) {
        ui_pixel_bg_color(top, kBg);
        lv_obj_set_style_border_color(top, lv_color_hex(kPhosBorder), 0);
    }
    ui_pixel_wifi_bars_create(s_screen, UI_STATUS_WIFI_X, 18, s_wifi_bars);
    s_batt = ui_pixel_battery_create(s_screen, UI_STATUS_BATTERY_X, 6, kPhos, &lv_font_montserrat_14);

    lv_obj_t *passport = ui_pixel_label(s_screen, "PASSPORT", &lv_font_montserrat_14, kPhosDim);
    lv_obj_set_pos(passport, 42, 4);


    // ---- 血糖主区:时钟/天气/大读数/箭头/差值/曲线/指标卡 ----
    glucose_panel_create(s_screen);

    // ---- 按键提示:底黑条 + 1px 细分隔线 + 提拉 6px 安全边距 ----
    px_block(s_screen, 0, 292, 240, 1, kPhosBorder);
    lv_obj_t *strip = px_block(s_screen, 0, 293, 240, 27, kBg);
    lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
    s_lbl_footer = make_label(s_screen, &buddy_font_16, kPhosDim, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_width(s_lbl_footer, kContentW);
    lv_obj_align(s_lbl_footer, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_label_set_long_mode(s_lbl_footer, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_lbl_footer, "上名片 · 下详情 · 确定应用");
}

constexpr uint16_t kJpegMcuHeight = 16;
constexpr std::size_t kJpegWorkSize = 4096;

struct ShareJpegContext {
    FILE *fp;
    uint16_t *stripe;
    uint16_t width;
    uint16_t height;
    bool color_pending;
    bool failed;
};

std::size_t share_jpeg_input(JDEC *decoder, uint8_t *buffer, std::size_t requested) {
    auto *context = static_cast<ShareJpegContext *>(decoder->device);
    if (!context || !context->fp) return 0;
    if (buffer) {
        return std::fread(buffer, 1, requested, context->fp);
    } else {
        return std::fseek(context->fp, static_cast<long>(requested), SEEK_CUR) == 0 ? requested : 0;
    }
}

int share_jpeg_output(JDEC *decoder, void *bitmap, JRECT *rectangle) {
    auto *context = static_cast<ShareJpegContext *>(decoder->device);
    if (!context || !bitmap || !rectangle || context->failed) return 0;

    const uint16_t block_width = rectangle->right - rectangle->left + 1;
    const uint16_t block_height = rectangle->bottom - rectangle->top + 1;
    if (rectangle->right >= context->width || rectangle->bottom >= context->height) {
        context->failed = true;
        return 0;
    }

    if (rectangle->left == 0 && context->color_pending) {
        if (bsp_display_io()) {
            esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, nullptr, 0);
        }
        context->color_pending = false;
    }

    uint16_t *target = context->stripe;
    if (!target) {
        context->failed = true;
        return 0;
    }

    // TJPGD 输出格式为 BGR888
    const auto *bgr = static_cast<const uint8_t *>(bitmap);
    for (uint16_t y = 0; y < block_height; ++y) {
        uint16_t *row = target + static_cast<std::size_t>(y) * context->width;
        for (uint16_t x = 0; x < block_width; ++x) {
            const std::size_t input = (static_cast<std::size_t>(y) * block_width + x) * 3U;
            const uint16_t color = static_cast<uint16_t>(
                ((bgr[input + 2] & 0xf8U) << 8U) |
                ((bgr[input + 1] & 0xfcU) << 3U) |
                (bgr[input] >> 3U));
            row[rectangle->left + x] = __builtin_bswap16(color);
        }
    }

    if (rectangle->right + 1U == context->width) {
        const uint16_t panel_top = rectangle->top;
        const uint16_t panel_bottom = rectangle->bottom + 1U;
        if (esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, panel_top,
                                      context->width, panel_bottom, target) != ESP_OK) {
            context->failed = true;
            return 0;
        }
        context->color_pending = true;
    }
    return 1;
}

bool home_show_share_image() {
    char path[HOME_SHARE_PATH_MAX];
    if (!home_profile_share_path_at(s_share_index, path, sizeof(path))) return false;
    FILE *fp = std::fopen(path, "rb");
    if (!fp) {
        ESP_LOGW(kTag, "Cannot open share image: %s", path);
        return false;
    }

    auto *work = static_cast<uint8_t *>(std::malloc(kJpegWorkSize));
    auto *stripe = static_cast<uint16_t *>(
        std::malloc(HOME_SHARE_W * kJpegMcuHeight * sizeof(uint16_t)));
    if (!work || !stripe) {
        ESP_LOGE(kTag, "Alloc failed for share JPEG decoding");
        if (work) std::free(work);
        if (stripe) std::free(stripe);
        std::fclose(fp);
        return false;
    }

    ShareJpegContext context = {
        .fp = fp,
        .stripe = stripe,
        .width = HOME_SHARE_W,
        .height = HOME_SHARE_H,
        .color_pending = false,
        .failed = false,
    };

    JDEC decoder;
    JRESULT res = jd_prepare(&decoder, share_jpeg_input, work, kJpegWorkSize, &context);
    if (res != JDR_OK) {
        ESP_LOGW(kTag, "jd_prepare failed: %d", res);
        std::free(work);
        std::free(stripe);
        std::fclose(fp);
        return false;
    }

    if (decoder.width > HOME_SHARE_W || decoder.height > HOME_SHARE_H) {
        ESP_LOGW(kTag, "Share image dimensions (%ux%u) exceed max (%ux%u)",
                 decoder.width, decoder.height, HOME_SHARE_W, HOME_SHARE_H);
        std::free(work);
        std::free(stripe);
        std::fclose(fp);
        return false;
    }
    context.width = decoder.width;
    context.height = decoder.height;

    res = jd_decomp(&decoder, share_jpeg_output, 0);
    std::fclose(fp);

    if (context.color_pending && bsp_display_io()) {
        esp_lcd_panel_io_tx_param(bsp_display_io(), 0x00, nullptr, 0);
    }

    std::free(work);
    std::free(stripe);

    if (res != JDR_OK || context.failed) {
        ESP_LOGW(kTag, "jd_decomp failed: %d (failed=%d)", res, context.failed);
        return false;
    }

    ESP_LOGI(kTag, "Wallet card displayed: %ux%u color JPEG index=%u free=%u largest=%u",
        decoder.width, decoder.height, s_share_index, (unsigned)esp_get_free_heap_size(),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return true;
}

void toggle_share_view() {
    if (s_share_visible) {
        bsp_lvgl_lock(-1);
        s_share_visible = false;
        lv_display_t *disp = lv_display_get_default();
        if (disp) lv_display_enable_invalidation(disp, true);
        if (s_screen) lv_obj_invalidate(s_screen);
        bsp_lvgl_unlock();
        return;
    }

    if (!home_profile_has_share_image()) {
        ESP_LOGW(kTag, "UP: no valid wallet card file");
        // 尚未上传随身名片时保留原有的手动天气刷新能力。
        s_force_weather.store(true);
        return;
    }

    bsp_lvgl_lock(-1);
    s_share_index = 0;
    s_share_visible = true;
    lv_display_t *disp = lv_display_get_default();
    if (disp) lv_display_enable_invalidation(disp, false);
    bsp_lvgl_unlock();

    // 在锁外执行文件读取与分块直推屏幕
    if (!home_show_share_image()) {
        bsp_lvgl_lock(-1);
        s_share_visible = false;
        if (disp) lv_display_enable_invalidation(disp, true);
        if (s_screen) lv_obj_invalidate(s_screen);
        bsp_lvgl_unlock();
    }
}

// 长按上键:循环切换底部艺术底图(城市夜景 → 山湖月色;将来加入用户上传槽)。
void band_art_next(void) {
    s_band_index = (s_band_index + 1) % 2;
    if (s_band_img) {
        lv_image_set_src(s_band_img, &s_band_dsc[s_band_index]);
    }
}

void home_task(void *arg) {
    (void)arg;
    const int64_t start_ms = esp_timer_get_time() / 1000;
    int64_t upload_started_ms = 0;
    bool upload_ps_high = false; // 上传模式是否已切 BALANCED 省电档
    bool clock_on = false;
    uint32_t last_profile_ver = home_profile_version();
    home_profile_t prof;
    home_profile_get(&prof);

    while (s_home_active.load()) {
        const int64_t now_ms = esp_timer_get_time() / 1000;

        if (bsp_lvgl_lock(1000)) {
            if (s_ui_alive.load() && app_registry_screen_is_on() && !s_share_visible) {
                update_clock_labels();
                update_battery_label();
                // 底部行每秒重算:上传模式下它会把刚拿到的 IP 补进 URL,
                // 避免"Wi-Fi 刚连上还没拿到地址"时显示成空的 http://。
                update_footer_label();
                weather_icon_spin_tick();
            }
            bsp_lvgl_unlock();
        }

        // Wi-Fi 就绪才跑 SNTP;断开即停,避免 lwIP 一直重试。
        const bool connected = WifiManager::GetInstance().IsConnected();
        if (connected && !clock_on) {
            home_clock_start();
            clock_on = true;
        } else if (!connected && clock_on) {
            home_clock_stop();
            clock_on = false;
        }

        // 资料(含头像)变化:先在锁外做文件 IO,再持锁更新 UI。
        const uint32_t profile_ver = home_profile_version();
        if (profile_ver != last_profile_ver) {
            last_profile_ver = profile_ver;
            char previous_lat[HOME_COORD_MAX], previous_lon[HOME_COORD_MAX];
            std::snprintf(previous_lat, sizeof(previous_lat), "%s", prof.lat);
            std::snprintf(previous_lon, sizeof(previous_lon), "%s", prof.lon);
            home_profile_get(&prof);
            if (std::strcmp(previous_lat, prof.lat) || std::strcmp(previous_lon, prof.lon))
                s_force_weather.store(true);
            if (bsp_lvgl_lock(1000)) {
                if (s_ui_alive.load()) apply_profile(&prof);
                bsp_lvgl_unlock();
            }
        }

        // 血糖:已配置时每 4 分钟拉一次;首次进入首页或设置页刚保存时立即拉。
        // 与天气请求错开:同一时刻只跑一个 TLS 会话。
        const uint32_t glu_ver = home_glucose_version();
        if (s_glu_version_seen != glu_ver) {
            if (bsp_lvgl_lock(1000)) {
                if (s_ui_alive.load() && !s_share_visible) {
                    glucose_panel_refresh();
                    s_glu_version_seen = glu_ver;  // 只有真正刷新过才记版本,否则下次还会重试
                }
                bsp_lvgl_unlock();
            }
        }
        if (connected && app_registry_screen_is_on() && !s_weather_fetching) {
            const esp_err_t glu = home_glucose_poll();
            if (glu == ESP_OK) s_glu_version_seen = 0; // 下一轮刷新面板
            else if (glu != ESP_ERR_NOT_FINISHED && glu != ESP_ERR_INVALID_STATE)
                ESP_LOGW("home", "glucose poll skipped: %d", (int)glu);
        }

        // 首次进入延迟 15s;跨页面复用样本,到期自动刷新,手动刷新或换城市立即请求。
        // 熄屏期间不发请求(省电);亮屏后若已到期,下一轮循环立即刷新。
        home_profile_get(&prof);
        const unsigned requests = connected && app_registry_screen_is_on()
            ? s_weather_schedule.due(now_ms, start_ms, s_force_weather.load(), prof) : 0;
        if (requests) {
            s_force_weather.store(false);
            s_weather_schedule.begin(requests, now_ms, prof);
            // 拉取期间天气卡左侧转四点 spinner(每秒转一格),结束后按结果换图标
            s_weather_fetching = true;
            if (bsp_lvgl_lock(1000)) {
                refresh_weather_ui();
                bsp_lvgl_unlock();
            }
            // 首页平时用 MAX modem sleep(约 1 秒才收一次下行),TLS 多次往返会
            // 把建连拖到接近超时。请求期间临时切到 MIN modem,结束即恢复;
            // 应用切换会等本任务退出后再设置下一个应用的档位。
            WifiManager::GetInstance().SetPowerSaveLevel(WifiPowerSaveLevel::BALANCED);
            if (requests & WeatherSchedule::Weather) {
                const auto result = home_weather_refresh(prof.lat, prof.lon); // 阻塞数秒,不持锁
                if (s_home_active.load()) s_weather_schedule.finish(WeatherSchedule::Weather, esp_timer_get_time() / 1000, result);
            }
            if (s_home_active.load() && (requests & WeatherSchedule::Air)) {
                const auto result = home_air_quality_refresh(prof.lat, prof.lon);
                if (s_home_active.load()) s_weather_schedule.finish(WeatherSchedule::Air, esp_timer_get_time() / 1000, result);
            }
            WifiManager::GetInstance().SetPowerSaveLevel(
                home_upload_active() ? WifiPowerSaveLevel::BALANCED : WifiPowerSaveLevel::LOW_POWER);
            s_weather_fetching = false;
            if (!s_home_active.load()) break;
            // 无论成败都要刷新一次:成功换天气图标,失败把 spinner 撤下来
            if (bsp_lvgl_lock(1000)) {
                refresh_weather_ui();
                bsp_lvgl_unlock();
            }
        }

        // 上传模式期间恢复即时下行(手机/设备往返都要快),结束时回到待机省电档。
        // 用电平变化检测,按键开启与 10 分钟自动超时两条路径都覆盖。
        const bool upload_active = home_upload_active();
        if (upload_active != upload_ps_high) {
            upload_ps_high = upload_active;
            WifiManager::GetInstance().SetPowerSaveLevel(
                upload_active ? WifiPowerSaveLevel::BALANCED : WifiPowerSaveLevel::LOW_POWER);
        }

        // 上传模式 10 分钟自动关闭,避免 httpd 长期占着内存。
        if (home_upload_active()) {
            if (upload_started_ms == 0) {
                upload_started_ms = now_ms;
            } else if (now_ms - upload_started_ms >= kUploadTimeoutMs) {
                home_upload_stop();
                upload_started_ms = 0;
            }
        } else {
            upload_started_ms = 0;
        }

        // 1s 周期拆成 10×100ms:stop() 后 ≤100ms 内退出任务,应用切换不再
        // 等满一秒 —— 切入小智/收音机时的过渡黑屏时间显著缩短。
        for (int i = 0; i < 10 && s_home_active.load(); ++i) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    s_task_handle = nullptr;
    s_worker_running.store(false);
    vTaskDelete(NULL);
}

void home_init() {
    home_profile_init();
    home_weather_init();
    home_glucose_init();
    // 只有 voice 应用调过 time_sync_init();首页自己调一次保证时区已载入(幂等 NVS 读)。
    time_sync_init();

    // 内置底图(A8,数据在 flash,零 RAM 占用)
    const uint8_t *band_data[2] = {kBandArtCity, kBandArtMountain};
    for (int i = 0; i < 2; ++i) {
        s_band_dsc[i].header.magic = LV_IMAGE_HEADER_MAGIC;
        s_band_dsc[i].header.cf = LV_COLOR_FORMAT_A8;
        s_band_dsc[i].header.flags = 0;
        s_band_dsc[i].header.w = BAND_ART_W;
        s_band_dsc[i].header.h = BAND_ART_H;
        s_band_dsc[i].header.stride = BAND_ART_W;
        s_band_dsc[i].data_size = BAND_ART_W * BAND_ART_H;
        s_band_dsc[i].data = band_data[i];
    }

    ESP_LOGI(kTag, "Home app subsystems ready");
}

void home_start() {
    ESP_LOGI(kTag, "Starting Home app");
    home_weather_allow_requests();
    home_glucose_resume();  // 每次回到首页:重新允许请求并清掉节流,第一轮循环就拉新数据
    s_home_active.store(true);
    s_ui_alive.store(true);
    s_detail_mode = 0;
    s_share_visible = false;

    // 首屏资料在持锁前读完:SPIFFS 首次挂载可达几十毫秒,不应阻塞 LVGL 任务。
    home_profile_t prof;
    home_profile_get(&prof);
    s_glu_version_seen = 0;

    bsp_lvgl_lock(-1);
    if (!s_screen) create_ui();
    apply_profile(&prof);
    update_clock_labels();
    update_battery_label();
    update_footer_label();
    lv_scr_load(s_screen);
    bsp_lvgl_unlock();

    // 栈给 8192 而不是文档里的 4096:本任务内会跑 HTTPS(mbedTLS 握手调用链很深),
    // 4KB 栈在证书校验阶段有溢出风险;另外天气图标走 LVGL TJPEG decoder_info
    // (文件源),它把 4KB 的 TJPGD_WORKBUFF_SIZE 放在栈上(lv_tjpgd.c:110),
    // 6144 在换工具链后实测爆栈(Stack protection fault,2026-09-13)。
    s_worker_running.store(true);
    BaseType_t created = xTaskCreate(home_task, "home_app", 8192, NULL, 4, &s_task_handle);
    if (created != pdPASS) {
        s_worker_running.store(false);
        s_task_handle = nullptr;
        ESP_LOGE(kTag, "Failed to create home task; free heap: %u KB",
                 (unsigned)(esp_get_free_heap_size() / 1024));
        return;
    }
    ESP_LOGI(kTag, "Home app started; free heap: %u KB",
             (unsigned)(esp_get_free_heap_size() / 1024));
}

bool home_prepare_stop() {
    s_home_active.store(false);
    s_ui_alive.store(false);
    home_weather_cancel_requests();
    return !s_worker_running.load();
}

void home_stop() {
    ESP_LOGI(kTag, "Stopping Home app");
    s_home_active.store(false);
    home_weather_cancel_requests();
    home_glucose_cancel_requests();
    // 先撤掉 UI 开关:home_task 持锁刷新前会看它,避免"删屏后任务还在写标签"。
    s_ui_alive.store(false);

    // Registry calls this only after prepare_stop reports completion. Never
    // delete a task inside DNS/TLS: it may still own heap or socket locks.
    if (!home_prepare_stop()) return;

    home_upload_stop();
    home_clock_stop();

    bsp_lvgl_lock(-1);
    if (s_screen) {
        lv_obj_delete(s_screen);
    }
    s_screen = nullptr;
    s_clk_text = nullptr;
    s_wx_text = nullptr;
    s_glu_when = nullptr;
    s_glu_value = nullptr;
    s_glu_delta = nullptr;
    s_glu_unit = nullptr;
    s_glu_hint = nullptr;
    s_glu_arrow_a = s_glu_arrow_b = s_glu_arrow_c = s_glu_arrow_d = nullptr;
    s_glu_curve = s_glu_curve_lo = s_glu_curve_hi = nullptr;
    for (lv_obj_t *&c : s_glu_card_box) c = nullptr;
    for (lv_obj_t *&c : s_glu_card_label) c = nullptr;
    for (lv_obj_t *&c : s_glu_card_value) c = nullptr;
    for (lv_obj_t *&bar : s_wifi_bars) bar = nullptr;
    s_batt = {nullptr, nullptr};
    s_band_img = nullptr;
    s_lbl_name = nullptr;
    s_lbl_sig = nullptr;
    s_wicon_zone = nullptr;
    s_wicon_visible = false;
    s_wicon_spinning = false;
    s_lbl_city = nullptr;
    s_lbl_wtext = nullptr;
    s_lbl_temp = nullptr;
    s_lbl_humidity = nullptr;
    s_lbl_wind = nullptr;
    s_lbl_feels = nullptr;
    s_lbl_stat = nullptr;
    s_lbl_footer = nullptr;
    if (s_share_visible) {
        lv_display_t *disp = lv_display_get_default();
        if (disp) lv_display_enable_invalidation(disp, true);
        s_share_visible = false;
    }
    bsp_lvgl_unlock();

    ESP_LOGI(kTag, "Home app stopped. Free heap: %u KB",
             (unsigned)(esp_get_free_heap_size() / 1024));
}

void home_on_key(uint8_t btn, app_btn_event_t event, uint16_t mv) {
    (void)mv;

    // 手机设置与首次开机共用同一个热点入口。
    if (btn == BSP_BTN_DOWN && event == BTN_EVT_LONG) {
        app_registry_switch_to(APP_ID_WIFI);
        return;
    }

    // 长按 UP = 无线麦快捷键说话（最近有伴侣连接时），否则立即拉一次血糖。
    if (btn == BSP_BTN_UP && event == BTN_EVT_LONG) {
        if (s_share_visible) return;
        if (bg_mic_pc_recent() && bg_mic_start_hw_ptt()) {
            return;
        }
        // 底部艺术图已从首页移除，长按改为手动刷新血糖（清掉节流，下一轮循环立即拉）。
        s_glu_version_seen = 0;
        home_glucose_resume();
        return;
    }

    if (btn == BSP_BTN_UP && (event == BTN_EVT_LONG_UP || event == BTN_EVT_RELEASE)) {
        if (bg_mic_is_hw_ptt()) {
            bg_mic_stop(true);
            return;
        }
    }

    if (event != BTN_EVT_CLICK) return;

    if (s_share_visible && (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN)) {
        home_share_gallery_t gallery;
        if (home_profile_gallery_get(&gallery) == ESP_OK && gallery.count > 1) {
            const uint8_t previous = s_share_index;
            s_share_index = (s_share_index + gallery.count + (btn == BSP_BTN_UP ? -1 : 1)) % gallery.count;
            if (!home_show_share_image()) {
                s_share_index = previous;
                if (!home_show_share_image()) toggle_share_view();
            }
        }
        return;
    }

    // OK 短按 = 打开应用板块。
    if (btn == BSP_BTN_OK) {
        if (s_share_visible) {
            toggle_share_view();
            return;
        }
        if (s_detail_mode == 2) {
            const int64_t now = esp_timer_get_time() / 1000;
            bsp_lvgl_lock(-1);
            if (now - s_manual_weather_ms >= 30000 && WifiManager::GetInstance().IsConnected()) {
                s_manual_weather_ms = now;
                s_force_weather.store(true);
                footer_set("正在更新天气", &buddy_font_16, kPhos);
            } else {
                footer_set("请稍后再试", &buddy_font_16, kPhos);
            }
            bsp_lvgl_unlock();
            return;
        }
        ESP_LOGI(kTag, "Opening app drawer from Home");
        app_registry_switch_to(APP_ID_LAUNCHER);
        return;
    }

    if (btn == BSP_BTN_UP) {
        toggle_share_view();
        return;
    } else if (btn == BSP_BTN_DOWN) {
        if (s_share_visible) {
            toggle_share_view();
            return;
        }
        // 操作提示、手势、网络/天气、PM2.5 单位及数据来源。
        s_detail_mode = static_cast<uint8_t>((s_detail_mode + 1) % 5);
    } else {
        return;
    }

    bsp_lvgl_lock(-1);
    update_footer_label();
    bsp_lvgl_unlock();
}

}  // namespace

const passport_app_t g_home_app = {
    .id = APP_ID_HOME,
    .name = "首页",
    .en_name = "HOME",
    .desc = "时钟 · 天气 · 名片 · 上传",
    .tag = "直连",
    .theme_color = 0xDDB36C,
    .init = home_init,
    .start = home_start,
    .stop = home_stop,
    .on_key = home_on_key,
    .prepare_stop = home_prepare_stop,
};
