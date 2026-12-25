/* 日光 / 静夜 background: any way of cutting the screen into bands gives the same
 * pixels, neighbours never jump, and the printed text keeps its contrast. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/ui_soft_fill.h"

#define W 240
#define H 320
static uint16_t whole[W * H], tiled[W * H];

static double channel(double v) { return v <= 0.03928 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }
static double luminance(double r, double g, double b) { return .2126 * channel(r) + .7152 * channel(g) + .0722 * channel(b); }

int main(void)
{
    /* Secondary text of the two palettes in ui_pixel.c: the faintest text on the gradient. */
    const unsigned dim[2] = {0x57617F, 0xBAC5E2};
    for (int night = 0; night < 2; ++night) {
        memset(tiled, 0, sizeof(tiled));
        ui_soft_fill(whole, W, 0, 0, W - 1, H - 1, night);
        for (int y = 0; y < H; y += 7)
            for (int x = 0; x < W; x += 13) {
                const int x2 = x + 12 < W ? x + 12 : W - 1, y2 = y + 6 < H ? y + 6 : H - 1;
                ui_soft_fill(&tiled[y * W + x], W, x, y, x2, y2, night);
            }
        assert(!memcmp(whole, tiled, sizeof(whole)));

        const unsigned d = dim[night];
        const double text = luminance((d >> 16) / 255., (d >> 8 & 255) / 255., (d & 255) / 255.);
        double worst = 99;
        for (int y = 0; y + 8 <= H; y += 8)
            for (int x = 0; x + 8 <= W; x += 8) {
                double r = 0, g = 0, b = 0;
                for (int i = 0; i < 64; ++i) {
                    const uint16_t p = whole[(y + i / 8) * W + x + i % 8];
                    r += p >> 11; g += p >> 5 & 63; b += p & 31;
                    if (i % 8) {
                        const uint16_t q = whole[(y + i / 8) * W + x + i % 8 - 1];
                        assert(abs((p >> 11) - (q >> 11)) <= 2 && abs((p & 31) - (q & 31)) <= 2);
                    }
                }
                const double ground = luminance(r / 64 / 31, g / 64 / 63, b / 64 / 31);
                const double hi = fmax(text, ground), lo = fmin(text, ground);
                worst = fmin(worst, (hi + .05) / (lo + .05));
            }
        printf("Soft background %s: faintest text contrast %.1f:1\n", night ? "night" : "day", worst);
        assert(worst >= 4.0);
    }
    puts("Soft backgrounds are seam-free: PASS");
    return 0;
}
