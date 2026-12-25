#pragma once
// Drawing shared by the radio and podcast pages of the 日光 / 静夜 themes.
#include "ui/pixel_scene.h"
#include "ui_pixel.h"
#include "ui_soft.h"

#include <algorithm>
#include <cstdint>

namespace soft_scene {

inline void shape(pixel_scene::Ink &ink, int x, int y, int w, int h, uint32_t color, int radius,
                  lv_opa_t opa = LV_OPA_COVER) {
    ink.paint.radius = radius;
    ink.paint.bg_opa = opa;
    ink.box(x, y, w, h, color);
}

// Rounded level bars across `w`; silence leaves a row of dots instead of a gap.
inline void meter(pixel_scene::Ink &ink, int w, int h, const uint8_t *levels, int count) {
    constexpr int kBar = 5;
    for (int i = 0; i < count; ++i) {
        const int x = i * (w - kBar) / (count - 1);
        const int height = kBar + (h - kBar) * std::min<int>(levels[i], 100) / 100;
        const bool on = levels[i] != 0;
        shape(ink, x, h - height, kBar, height,
              on ? ui_studio_meter_color(unsigned(i), unsigned(count), levels[i]) : UI_TEXT_DIM, 2,
              on ? LV_OPA_COVER : LV_OPA_40);
    }
}

// 10 px high; the knob stays inside [0, w).
inline void progress(pixel_scene::Ink &ink, int w, int fill) {
    fill = std::clamp(fill, 5, w - 5);
    const bool light = ui_theme_is_light();
    shape(ink, 0, 3, w, 4, light ? UI_TEXT : 0xFFFFFF, 2, 38);
    shape(ink, 0, 3, fill, 4, UI_ACCENT, 2);
    shape(ink, fill - 5, 0, 10, 10, light ? UI_ACCENT : 0xFFFFFF, 5);
    shape(ink, fill - 2, 3, 4, 4, light ? 0xFFFFFF : UI_ACCENT, 2);
}

// Draw rows [first_row, first_row + rows) of a strip image with its first shown row at (x, y).
inline void strip(pixel_scene::Ink &ink, const lv_image_dsc_t *image, int x, int y, int first_row, int rows,
                  lv_opa_t opa = LV_OPA_COVER) {
    const lv_area_t window{ink.origin.x1 + x, ink.origin.y1 + y,
                           ink.origin.x1 + x + int(image->header.w) - 1, ink.origin.y1 + y + rows - 1};
    if (!ink.visible(window)) return;
    const lv_area_t saved = ink.layer->_clip_area;
    const lv_area_t clip{std::max(saved.x1, window.x1), std::max(saved.y1, window.y1),
                         std::min(saved.x2, window.x2), std::min(saved.y2, window.y2)};
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = image;
    d.opa = opa;
    const lv_area_t whole{window.x1, window.y1 - first_row, window.x2,
                          window.y1 - first_row + int(image->header.h) - 1};
    ink.layer->_clip_area = clip;
    lv_draw_image(ink.layer, &d, &whole);
    ink.layer->_clip_area = saved;
}

inline void image(pixel_scene::Ink &ink, const lv_image_dsc_t *source, int x, int y) {
    strip(ink, source, x, y, 0, int(source->header.h));
}

inline int text_width(const char *text, const lv_font_t *font) {
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

}  // namespace soft_scene
