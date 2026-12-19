#pragma once
#include <algorithm>
#include <cstdint>

namespace muse_view {
struct Fit {
    int w, h;
    Fit(int width, int height) {
        if (width * 320 >= height * 240) {
            w = 240;
            h = std::max(1, (height * w + width / 2) / width);
        } else {
            h = 320;
            w = std::max(1, (width * h + height / 2) / height);
        }
    }
    static int position(int pixel, int source, int target) {
        return target <= 1 ? 0 : pixel * (source - 1) * 256 / (target - 1);
    }
    static uint16_t mix(uint16_t a, uint16_t b, int weight) {
        auto channel = [=](int shift, int mask) {
            int x = (a >> shift) & mask, y = (b >> shift) & mask;
            return ((x * (256-weight) + y * weight + 128) >> 8) << shift;
        };
        return channel(11,31) | channel(5,63) | channel(0,31);
    }
};
}
