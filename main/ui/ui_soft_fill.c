// Gradient sampler of the soft themes. No LVGL, so the host tests run the same code.
#include "ui_soft_fill.h"
#include "ui_soft_grid.h"

#define CELL 8
#define COLS (240 / CELL + 1)

// RGB565 alone would show bands on such slow gradients; an 8x8 ordered dither hides them.
static const uint8_t s_bayer[8][8] = {
    {0, 32, 8, 40, 2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26},
    {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
    {3, 35, 11, 43, 1, 33, 9, 41}, {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21},
};

void ui_soft_fill(uint16_t *dst, uint32_t stride_px, int x1, int y1, int x2, int y2, bool night)
{
    const uint8_t(*grid)[COLS][3] = night ? s_night_grid : s_day_grid;
    for (int y = y1; y <= y2; ++y, dst += stride_px) {
        const uint8_t(*top)[3] = grid[y / CELL];
        const uint8_t(*bottom)[3] = grid[y / CELL + 1];
        const uint8_t *bayer = s_bayer[y & 7];
        const int fy = y % CELL;
        uint16_t *out = dst;
        for (int x = x1; x <= x2;) {
            // 17-bit fixed point: value * 31 (or 63) / 255, with 6 bits of position.
            const int col = x / CELL;
            int32_t value[3], step[3];
            for (int c = 0; c < 3; ++c) {
                const int32_t left = top[col][c] * (CELL - fy) + bottom[col][c] * fy;
                const int32_t right = top[col + 1][c] * (CELL - fy) + bottom[col + 1][c] * fy;
                const int32_t scale = c == 1 ? 506 : 249;
                step[c] = (right - left) * scale;
                value[c] = left * scale * CELL + step[c] * (x % CELL);
            }
            const int end = (col + 1) * CELL - 1 < x2 ? (col + 1) * CELL - 1 : x2;
            for (; x <= end; ++x) {
                // Opposite thresholds for green keep the overall brightness even.
                const int32_t t = (int32_t)bayer[x & 7] << 11, g = (63 << 11) - t;
                *out++ = (uint16_t)(((value[0] + t) >> 17) << 11 | ((value[1] + g) >> 17) << 5 | (value[2] + t) >> 17);
                value[0] += step[0]; value[1] += step[1]; value[2] += step[2];
            }
        }
    }
}
