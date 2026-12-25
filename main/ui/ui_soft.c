#include "ui_soft.h"
#include "ui_pixel.h"
#include "ui_soft_fill.h"
#include "app_fonts.h"

static bool night(void) { return ui_theme_get() == UI_THEME_NIGHT; }

static void draw_background(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_COVER_CHECK) {
        // The gradient is opaque: LVGL must not repaint whatever lies under the screen.
        lv_event_set_cover_res(event, LV_COVER_RES_COVER);
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t screen;
    lv_obj_get_coords(lv_event_get_target(event), &screen);
    const lv_area_t *clip = &layer->_clip_area;
    const lv_area_t area = {LV_MAX(clip->x1, screen.x1), LV_MAX(clip->y1, screen.y1),
                            LV_MIN(clip->x2, screen.x2), LV_MIN(clip->y2, screen.y2)};
    if (area.x1 > area.x2 || area.y1 > area.y2) return;
    if (layer->draw_buf && layer->color_format == LV_COLOR_FORMAT_RGB565 && screen.x1 == 0 && screen.y1 == 0) {
        // The screen object is drawn before anything else is queued on the
        // layer, so writing pixels directly keeps the paint order.
        uint16_t *dst = lv_draw_layer_go_to_xy(layer, area.x1 - layer->buf_area.x1, area.y1 - layer->buf_area.y1);
        ui_soft_fill(dst, layer->draw_buf->header.stride / 2, area.x1, area.y1, area.x2, area.y2, night());
        return;
    }
    lv_draw_rect_dsc_t plain;
    lv_draw_rect_dsc_init(&plain);
    plain.bg_color = lv_color_hex(UI_BG);
    plain.bg_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &plain, &area);
}

void ui_soft_background(lv_obj_t *screen)
{
    ui_pixel_background(screen);
    lv_obj_set_style_bg_opa(screen, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(screen, draw_background, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(screen, draw_background, LV_EVENT_COVER_CHECK, NULL);
}

lv_obj_t *ui_soft_card(lv_obj_t *parent, int x, int y, int w, int h, int radius)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_radius(card, radius, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(night() ? 0xA9BCFF : 0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(card, night() ? 34 : 178, 0);
    return card;
}

void ui_soft_outline(lv_obj_t *card, bool selected)
{
    // Pages call this on every refresh. Setting a style repaints the card even
    // when the value is the same, so touch it only when the outline changes.
    const lv_color_t color = lv_color_hex(selected ? UI_ACCENT : 0xFFFFFF);
    const lv_opa_t opa = selected ? 150 : night() ? 26 : 200;
    if (lv_obj_get_style_border_width(card, 0) == 1 && lv_obj_get_style_border_opa(card, 0) == opa &&
        lv_color_eq(lv_obj_get_style_border_color(card, 0), color)) return;
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, color, 0);
    lv_obj_set_style_border_opa(card, opa, 0);
}

lv_obj_t *ui_soft_page(const char *title, lv_obj_t *bars[3], ui_pixel_battery_t *battery)
{
    lv_obj_t *screen = lv_obj_create(NULL);
    ui_soft_background(screen);
    ui_pixel_wifi_bars_create(screen, UI_STATUS_WIFI_X, 18, bars);
    lv_obj_t *name = ui_pixel_label(screen, title, &buddy_font_16, UI_TEXT);
    ui_pixel_status_text_align(name, 50, 100, LV_TEXT_ALIGN_CENTER);
    *battery = ui_pixel_battery_create(screen, UI_STATUS_BATTERY_X, 6, UI_TEXT, &lv_font_montserrat_14);
    return screen;
}

lv_obj_t *ui_soft_footer(lv_obj_t *parent, const char *action, const char *navigation)
{
    lv_obj_t *first = NULL;
    for (int i = 0; i < 2; ++i) {
        lv_obj_t *line = ui_pixel_label(parent, i ? navigation : action, &buddy_font_16, UI_TEXT_DIM);
        lv_obj_set_pos(line, 12, 275 + i * 21);
        lv_obj_set_size(line, 216, 20);
        lv_obj_set_style_text_align(line, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(line, LV_LABEL_LONG_MODE_DOTS);
        if (!first) first = line;
    }
    return first;
}

uint32_t ui_soft_accent_text_color(void) { return night() ? 0x9DBBFF : 0x4655C4; }
uint32_t ui_soft_bubble_color(void) { return night() ? 0x4F66C8 : 0x5563D2; }
uint32_t ui_soft_accent_color(void) { return night() ? 0x8FB2FF : 0x5B6BD8; }
uint32_t ui_soft_warm_color(void) { return night() ? 0xFFC878 : 0xD9822B; }
uint32_t ui_soft_select_color(void) { return night() ? 0xA9BCFF : 0xFFFFFF; }
lv_opa_t ui_soft_select_opa(void) { return night() ? 78 : 235; }
