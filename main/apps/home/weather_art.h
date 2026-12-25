#pragma once
#include "lvgl.h"
#ifdef __cplusplus
extern "C" {
#endif
#define WEATHER_ART_W 52
#define WEATHER_ART_H 36
// Smooth weather picture for the soft themes, chosen by WMO weather code.
const lv_image_dsc_t *weather_art(uint16_t code);
#ifdef __cplusplus
}
#endif
