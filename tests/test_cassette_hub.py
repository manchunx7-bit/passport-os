"""A reel step of the podcast cassette changes pixels only inside the repainted hubs."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]

mocks = {
    'ui/pixel_scene.h': r'''
#pragma once
#include <cstdint>
#include <vector>
struct Shape { int x, y, w, h; uint32_t fill; int radius; uint32_t border; int border_w;
    bool operator==(const Shape &o) const {
        return x == o.x && y == o.y && w == o.w && h == o.h && fill == o.fill &&
               radius == o.radius && border == o.border && border_w == o.border_w;
    } };
namespace pixel_scene {
struct Ink {
    std::vector<Shape> shapes;
    void box(int x, int y, int w, int h, uint32_t c) { shapes.push_back({x, y, w, h, c, 0, 0, 0}); }
    void rbox(int x, int y, int w, int h, uint32_t f, int r, uint32_t b = 0, int bw = 0) {
        shapes.push_back({x, y, w, h, f, r, b, bw});
    }
};
}
''',
    'ui_pixel.h': r'''
#pragma once
enum : uint32_t { UI_ACCENT = 1, UI_BG, UI_BORDER, UI_SECONDARY, UI_SURFACE, UI_SURFACE_ALT,
                  UI_TEXT, UI_TEXT_DIM, UI_WARNING };
inline bool g_studio = false;
inline bool ui_theme_is_studio() { return g_studio; }
''',
}

test = r'''
#include <cassert>
#include <cstdio>
#include "apps/podcast/media_visuals.h"
using media_visuals::cassette_hub;
static bool inside(const Shape &s, const media_visuals::DeckBox &b) {
    return s.x >= b.x1 && s.y >= b.y1 && s.x + s.w - 1 <= b.x2 && s.y + s.h - 1 <= b.y2;
}
int main() {
    int checked = 0;
    for (bool studio : {false, true}) {
        g_studio = studio;
        for (int pct = 0; pct <= 100; pct += 5) {
            for (bool playing : {false, true}) {
                for (int phase = 0; phase < 8; ++phase) {
                    pixel_scene::Ink a, b;
                    media_visuals::draw_cassette_deck(a, 216, 76, pct, phase, playing);
                    media_visuals::draw_cassette_deck(b, 216, 76, pct, (phase + 1) & 7, playing);
                    assert(a.shapes.size() == b.shapes.size());
                    for (size_t i = 0; i < a.shapes.size(); ++i) {
                        if (a.shapes[i] == b.shapes[i]) continue;
                        for (const Shape *s : {&a.shapes[i], &b.shapes[i]})
                            assert(inside(*s, cassette_hub(216, 0)) || inside(*s, cassette_hub(216, 1)));
                        ++checked;
                    }
                }
            }
        }
    }
    assert(checked > 0);
    // Each hub is the 12x12 box drawn at the reel centre, well inside the deck.
    for (int side = 0; side < 2; ++side) {
        const auto h = cassette_hub(216, side);
        assert(h.x2 - h.x1 == 11 && h.y2 - h.y1 == 11 && h.x1 > 0 && h.x2 < 216 && h.y2 < 76);
    }
    std::puts("Cassette deck: a reel step changes only the two 12x12 hubs (both themes, all progress) PASS");
}
'''

with tempfile.TemporaryDirectory(prefix='cassette-hub-') as tmp:
    inc = Path(tmp) / 'inc'
    for name, body in mocks.items():
        path = inc / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(body, encoding='utf-8')
    src = Path(tmp) / 'probe.cc'
    exe = Path(tmp) / 'probe'
    src.write_text(test, encoding='utf-8')
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(inc), '-I' + str(root / 'main'), str(src), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
