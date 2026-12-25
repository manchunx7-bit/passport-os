#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Fill screen area [x1..x2] x [y1..y2] of an RGB565 buffer; dst is pixel (x1, y1).
void ui_soft_fill(uint16_t *dst, uint32_t stride_px, int x1, int y1, int x2, int y2, bool night);
#ifdef __cplusplus
}
#endif
