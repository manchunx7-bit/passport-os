// components/bsp/include/bsp_display.h
// ST7789P3 240x320 显示:SPI 面板初始化 + 厂商专属寄存器 + LEDC 背光调光。
#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 初始化 SPI 总线、面板、厂商寄存器、背光 LEDC。成功后屏幕已上电但内容未定。
esp_err_t bsp_display_init(void);

// 取底层面板句柄。想直接 esp_lcd_panel_draw_bitmap 画,或接 LVGL 以外的 GUI 时用。
// 未初始化返回 NULL。
esp_lcd_panel_handle_t bsp_display_panel(void);

// 取底层 panel io 句柄(LVGL 接入需要)。未初始化返回 NULL。
esp_lcd_panel_io_handle_t bsp_display_io(void);

// 不经 LVGL,同步把整屏 GRAM 铺成一个纯色(LVGL RGB565 表示,如 0x03120B)。
// 用于"必须保证整屏已是确定颜色"的场合 —— 典型:点亮背光前先把底铺好,
// 否则 LVGL 单缓冲分块异步刷新没推到的区域会露出未初始化的白屏。
// 阻塞到写完。需要约 7.5KB 内部 DMA 内存,失败返回 ESP_ERR_NO_MEM。
esp_err_t bsp_display_fill(uint16_t color);

// 背光亮度 0..100(%)。LEDC PWM,0=全灭。
void bsp_display_backlight(uint8_t percent);
// 当前请求亮度(未乘 master 上限)。熄屏后为 0,唤醒前需自己保存原值。
uint8_t bsp_display_get_backlight(void);

// 整机亮度上限 0..100(%)。App 仍可熄屏或临时调暗，但不能越过用户设置。
void bsp_display_set_master_brightness(uint8_t percent);
uint8_t bsp_display_get_master_brightness(void);

// 面板电源:off → ST7789 SLPIN(0x10) 睡眠——内部振荡器停,功耗降至 μA 级;
// on → SLPOUT(0x11) + 120ms 等待 + DISPON(0x29)。DRAM 内容保留,唤醒即显示,
// 无需重绘。未初始化时 no-op。
void bsp_display_power(bool on);

// ---------------------------------------------------------------------------
// LVGL 接入(可选层)。必须先 bsp_display_init() 成功后再调。
// 不想用 LVGL 的开发者可忽略本段,直接用 bsp_display_panel() 自己画。
// ---------------------------------------------------------------------------
// 前向声明:LVGL 里 lv_display_t 是 `typedef struct _lv_display_t lv_display_t;`,
// 故此处用 struct 形式即可,避免本头文件强行 include lvgl.h。
struct _lv_display_t;

// 启动 LVGL 与其渲染任务,返回 lv_display_t*。失败返回 NULL。
struct _lv_display_t *bsp_lvgl_init(void);

// LVGL 非线程安全:在【非 LVGL 任务】里操作任何 lv_* 对象前后必须加解锁。
bool bsp_lvgl_lock(int timeout_ms);
void bsp_lvgl_unlock(void);

#ifdef __cplusplus
}
#endif
