// Shared pixel-art helpers for Audiobook and Podcast Scheme 1 UI.
// Header-only, zero heap allocations, rendered via pixel_scene::Ink.
#pragma once

#include "ui/pixel_scene.h"
#include "ui_pixel.h"

#include <algorithm>
#include <cstdint>

namespace media_visuals {

// 11x11 MSB-first bitmaps (bit 10 is leftmost pixel).
inline constexpr uint16_t kIconFire[11] = {
    0x020, 0x060, 0x0E8, 0x1F8, 0x3F8, 0x338, 0x61C, 0x61C, 0x338, 0x1F0, 0x0F0,
};
inline constexpr uint16_t kIconMagnifier[11] = {
    0x1F0, 0x318, 0x60C, 0x60C, 0x60C, 0x318, 0x1F0, 0x01C, 0x00E, 0x007, 0x003,
};
inline constexpr uint16_t kIconScroll[11] = {
    0x3FE, 0x401, 0x2F4, 0x204, 0x2F4, 0x204, 0x2E4, 0x204, 0x401, 0x3FE, 0x000,
};
inline constexpr uint16_t kIconPlanet[11] = {
    0x0F0, 0x1F8, 0x3FC, 0x3FE, 0x7FA, 0x7FC, 0x3FE, 0x1F8, 0x0F0, 0x000, 0x000,
};
inline constexpr uint16_t kIconShelf[11] = {
    0x7FF, 0x493, 0x493, 0x493, 0x7FF, 0x529, 0x529, 0x7FF, 0x204, 0x000, 0x000,
};
inline constexpr uint16_t kIconSpark[11] = {
    0x020, 0x020, 0x0A8, 0x070, 0x7FF, 0x070, 0x0A8, 0x020, 0x020, 0x000, 0x000,
};
inline constexpr uint16_t kIconChart[11] = {
    0x002, 0x006, 0x01E, 0x066, 0x186, 0x606, 0x006, 0x006, 0x006, 0x7FF, 0x000,
};
inline constexpr uint16_t kIconMic[11] = {
    0x0E0, 0x1F0, 0x1F0, 0x1F0, 0x0E0, 0x208, 0x318, 0x1F0, 0x040, 0x1F0, 0x000,
};
inline constexpr uint16_t kIconFan[11] = {
    0x0E0, 0x3F8, 0x70E, 0x6E6, 0x442, 0x0E0, 0x0E0, 0x040, 0x040, 0x0E0, 0x000,
};

inline void draw_bitmap(pixel_scene::Ink &ink, int x, int y, const uint16_t rows[11],
                        uint32_t color, int scale = 1) {
    for (int ry = 0; ry < 11; ++ry) {
        const uint16_t row = rows[ry];
        if (!row) continue;
        for (int rx = 0; rx < 11; ++rx) {
            if (row & (1u << (10 - rx))) {
                ink.box(x + rx * scale, y + ry * scale, scale, scale, color);
            }
        }
    }
}

inline void draw_status_dot(pixel_scene::Ink &ink, int x, int y, uint32_t color) {
    if (ui_theme_is_studio()) {
        ink.rbox(x, y, 5, 5, color, 2);
    } else {
        ink.box(x, y, 5, 5, color);
    }
}

inline void draw_active_bar(pixel_scene::Ink &ink, int h, uint32_t color) {
    const bool studio = ui_theme_is_studio();
    const int bar_y = studio ? (h >= 60 ? 8 : h >= 28 ? 6 : 8) : 0;
    const int bar_h = studio ? std::max(8, h - bar_y * 2) : h;
    if (studio) {
        ink.rbox(0, bar_y, 3, bar_h, color, 2);
    } else {
        ink.box(0, bar_y, 3, bar_h, color);
    }
}

inline void draw_mini_book(pixel_scene::Ink &ink, int x, int y,
                           uint32_t spine_color, uint32_t ribbon_color) {
    const bool studio = ui_theme_is_studio();
    ink.rbox(x, y, 22, 26, UI_SURFACE, studio ? 3 : 0, spine_color, 1);
    ink.box(x + 3, y + 3, 3, 20, spine_color);
    ink.box(x + 9, y + 6, 9, 2, UI_TEXT);
    ink.box(x + 9, y + 11, 7, 2, UI_TEXT_DIM);
    ink.box(x + 14, y + 16, 3, 12, ribbon_color);
}

inline void draw_hero_book(pixel_scene::Ink &ink, int x, int y,
                           uint32_t spine_color, uint32_t ribbon_color) {
    const bool studio = ui_theme_is_studio();
    ink.rbox(x, y, 60, 68, UI_SURFACE_ALT, studio ? 6 : 0, UI_BORDER, 1);
    ink.rbox(x + 3, y + 4, 8, 60, spine_color, studio ? 2 : 0);
    ink.rbox(x + 13, y + 5, 42, 58, UI_SURFACE, studio ? 3 : 0, UI_BORDER, 1);
    static constexpr int kLineWidths[5] = {22, 28, 18, 26, 15};
    for (int i = 0; i < 5; ++i) {
        ink.box(x + 19, y + 13 + i * 8, kLineWidths[i], 2,
                i == 0 ? (studio ? UI_SECONDARY : UI_TEXT) : UI_TEXT_DIM);
    }
    const int bx = x + 43;
    ink.box(bx, y + 5, 3, 68, ribbon_color);
    ink.box(bx + 3, y + 5, 2, 64, ribbon_color);
    ink.box(bx + 5, y + 5, 3, 68, ribbon_color);
}

inline void draw_mini_cassette(pixel_scene::Ink &ink, int x, int y,
                               uint32_t accent_color, uint32_t reel_color) {
    const bool studio = ui_theme_is_studio();
    ink.rbox(x, y, 30, 20, UI_SURFACE, studio ? 3 : 0, accent_color, 1);
    ink.rbox(x + 4, y + 5, 22, 9, UI_BG, studio ? 2 : 0, UI_BORDER, 1);
    ink.rbox(x + 6, y + 7, 5, 5, UI_BG, 2, reel_color, 1);
    ink.rbox(x + 19, y + 7, 5, 5, UI_BG, 2, reel_color, 1);
    ink.box(x + 11, y + 9, 8, 1, UI_TEXT_DIM);
}

// Cassette deck geometry shared by the drawing and the reel-hub repaint.
inline constexpr int kDeckWindowX = 18, kDeckWindowY = 25, kDeckWindowH = 38;
inline constexpr int kDeckReelInset = 34, kDeckHubHalf = 6;

// Deck-local box (inclusive) of reel `side`'s hub: everything a reel_phase step
// changes. Radius (progress) and colour (playing) changes need a full repaint.
struct DeckBox { int x1, y1, x2, y2; };
inline DeckBox cassette_hub(int w, int side) {
    const int cx = side ? w - kDeckWindowX - kDeckReelInset : kDeckWindowX + kDeckReelInset;
    const int cy = kDeckWindowY + kDeckWindowH / 2;
    return {cx - kDeckHubHalf, cy - kDeckHubHalf, cx + kDeckHubHalf - 1, cy + kDeckHubHalf - 1};
}

inline void draw_cassette_deck(pixel_scene::Ink &ink, int w, int h,
                               uint8_t progress_pct, uint8_t reel_phase, bool playing) {
    const bool studio = ui_theme_is_studio();
    const uint32_t sec = studio ? UI_SECONDARY : UI_ACCENT;
    const uint32_t tape_col = studio ? UI_WARNING : UI_ACCENT;

    // Outer cassette housing + top label ridge
    ink.rbox(0, 0, w, h, UI_SURFACE, studio ? 8 : 0, UI_BORDER, 1);
    ink.rbox(10, 6, w - 20, 15, UI_SURFACE_ALT, studio ? 3 : 0);
    ink.box(10, 6, 48, 3, UI_ACCENT);

    // Dark recessed tape window
    const int wx = kDeckWindowX;
    const int wy = kDeckWindowY;
    const int ww = w - 2 * kDeckWindowX;
    const int wh = kDeckWindowH;
    ink.rbox(wx, wy, ww, wh, UI_BG, studio ? 5 : 0, UI_BORDER, 1);

    const uint8_t pct = progress_pct > 100 ? 100 : progress_pct;
    const int left_r = 15 - (pct * 5) / 100;
    const int right_r = 10 + (pct * 5) / 100;
    const int cy = wy + wh / 2;

    static constexpr int8_t kSpokeDx[8] = {4, 3, 0, -3, -4, -3, 0, 3};
    static constexpr int8_t kSpokeDy[8] = {0, 3, 4, 3, 0, -3, -4, -3};

    const int reel_x[2] = {wx + kDeckReelInset, wx + ww - kDeckReelInset};
    const int reel_r[2] = {left_r, right_r};
    const uint8_t phase_off[2] = {0, 1};

    for (int s = 0; s < 2; ++s) {
        const int cx = reel_x[s];
        const int tr = reel_r[s];
        ink.rbox(cx - tr, cy - tr, tr * 2, tr * 2, UI_SURFACE_ALT, tr, UI_TEXT_DIM, 1);
        ink.rbox(cx - kDeckHubHalf, cy - kDeckHubHalf, 2 * kDeckHubHalf, 2 * kDeckHubHalf, UI_BG,
                 kDeckHubHalf, sec, 1);
        ink.box(cx - 1, cy - 1, 3, 3, UI_TEXT);
        const uint8_t p = (reel_phase + phase_off[s]) & 7u;
        const uint32_t tooth_col = playing ? UI_TEXT : UI_TEXT_DIM;
        for (int k = 0; k < 4; ++k) {
            const uint8_t idx = (p + k * 2) & 7u;
            ink.box(cx + kSpokeDx[idx] - 1, cy + kSpokeDy[idx] - 1, 2, 2, tooth_col);
        }
    }

    // Center tape window + 5 ticks + magnetic tape ribbon
    const int mx = wx + 56;
    const int mw = ww - 112;
    ink.rbox(mx, wy + 11, mw, 16, UI_SURFACE, studio ? 2 : 0, UI_BORDER, 1);
    for (int t = 0; t < 5; ++t) {
        ink.box(mx + 9 + t * 12, wy + 13, 1, 4, UI_TEXT_DIM);
    }
    ink.box(mx + 2, wy + 22, mw - 4, 2, tape_col);

    // Bottom screw dots
    ink.box(22, h - 7, 3, 3, UI_BORDER);
    ink.box(w - 25, h - 7, 3, 3, UI_BORDER);
}

inline void draw_progress_bar(pixel_scene::Ink &ink, int w, int h,
                              int fill_px, uint32_t fill_color) {
    const bool studio = ui_theme_is_studio();
    const int track_h = studio ? 4 : 3;
    const int track_y = (h - track_h) / 2;
    const int clamped = std::max(1, std::min(w, fill_px));
    ink.rbox(0, track_y, w, track_h, studio ? UI_SURFACE_ALT : UI_BORDER, studio ? 2 : 0);
    ink.rbox(0, track_y, clamped, track_h, fill_color, studio ? 2 : 0);
    const int knob = 8;
    const int kx = std::max(0, std::min(w - knob, clamped - knob / 2));
    const int ky = (h - knob) / 2;
    ink.rbox(kx, ky, knob, knob, UI_TEXT, studio ? 4 : 0, fill_color, 2);
}

inline void draw_scrollbar(pixel_scene::Ink &ink, int h,
                           unsigned first, unsigned visible, unsigned total,
                           uint32_t thumb_color) {
    if (total <= visible || visible == 0 || h <= 0) return;
    ink.box(0, 0, 2, h, UI_BORDER);
    const int thumb_h = std::max(14, int(uint32_t(h) * visible / total));
    const int max_y = h - thumb_h;
    const int thumb_y = (total > visible)
        ? std::min(max_y, int(uint32_t(max_y) * first / (total - visible)))
        : 0;
    ink.box(0, thumb_y, 2, thumb_h, thumb_color);
}

} // namespace media_visuals
