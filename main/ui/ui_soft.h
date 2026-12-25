#pragma once
// 日光 / 静夜 themes: soft gradient background, translucent cards, rounded type.
#include "lvgl.h"
#include "ui_palette.h"
#include "ui_pixel.h"

#ifdef __cplusplus
extern "C" {
#endif

// Clock (DM Serif Display), temperature (Outfit) and app symbols (Phosphor
// Fill); see third_party/.
LV_FONT_DECLARE(ui_soft_time)
LV_FONT_DECLARE(ui_soft_32)
LV_FONT_DECLARE(ui_soft_icons)
LV_FONT_DECLARE(ui_soft_freq)     // 48 px radio frequency (DM Serif Display)
LV_FONT_DECLARE(ui_soft_net)      // "NET" beside the number of a station without a frequency
LV_FONT_DECLARE(ui_soft_channel)  // 14 px podcast channel symbols (Phosphor Fill)

// Paint the screen with the current soft theme's gradient. The picture is a
// 31x41 colour grid interpolated while drawing, so it needs no buffer.
void ui_soft_background(lv_obj_t *screen);

// Translucent rounded card over the gradient.
lv_obj_t *ui_soft_card(lv_obj_t *parent, int x, int y, int w, int h, int radius);
// Hairline around a card; the accent colour marks the selected one.
void ui_soft_outline(lv_obj_t *card, bool selected);
// App page: gradient, signal bars, centred title and battery without a bar or rule.
lv_obj_t *ui_soft_page(const char *title, lv_obj_t *bars[3], ui_pixel_battery_t *battery);
// Two key-hint lines without a rule. Returns the first; the second follows it.
lv_obj_t *ui_soft_footer(lv_obj_t *parent, const char *action, const char *navigation);
uint32_t ui_soft_accent_color(void);       // Large numerals and graphics.
uint32_t ui_soft_accent_text_color(void);  // 16 px text on a card.
uint32_t ui_soft_bubble_color(void);       // Filled shape behind white text.
uint32_t ui_soft_warm_color(void);         // Tuning needle, tenths and selection mark; not small text.
uint32_t ui_soft_select_color(void);
lv_opa_t ui_soft_select_opa(void);

#ifdef __cplusplus
}
#endif
