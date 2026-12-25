"""Generate the artwork of the 日光 / 静夜 themes: background colour grids and weather icons.

  python tools/gen_soft_assets.py

Fonts of the same themes (DM Serif Display clock, Outfit digits, Phosphor icons) come from lv_font_conv; the exact
command is recorded in the header of each main/fonts/ui_soft_*.c file.
"""
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
CELL, W, H = 8, 240, 320  # must match UI_SOFT_BG_CELL in ui_soft_bg.c


def rgb(s):
    return np.array([int(s[i:i + 2], 16) for i in (1, 3, 5)], float)


def mesh(base, blobs):
    """Soft colour blobs, sampled only at the grid nodes; the device interpolates between them."""
    y, x = np.mgrid[0:H + 1:CELL, 0:W + 1:CELL].astype(float)
    a = np.ones((*x.shape, 3)) * rgb(base)
    for cx, cy, r, c, s in blobs:
        k = (np.exp(-(((x - cx) ** 2 + (y - cy) ** 2) / (2 * r * r))) * s)[..., None]
        a = a * (1 - k) + rgb(c) * k
    return a.clip(0, 255).round().astype('uint8')


GRIDS = {
    'day': mesh('#EDF1FA', [(20, 10, 110, '#C9EEF7', 1), (230, 60, 100, '#DDD3FA', 1),
                            (30, 300, 110, '#FBE9D2', .9), (230, 300, 100, '#CFF1E4', .95)]),
    # The glow stays dim enough for the weather card and the key hint printed on it.
    'night': mesh('#0C1220', [(120, -20, 150, '#161F3C', 1), (50, 345, 95, '#1F8F7C', .5),
                              (200, 360, 95, '#2B4FC4', .6), (120, 380, 60, '#5BE0BE', .15)]),
}

# ---- weather icons, drawn at 8x and reduced ----
IW, IH, S = 60, 42, 8
OW, OH = 52, 36  # size on screen


def layer():
    return Image.new('RGBA', (IW * S, IH * S), (0, 0, 0, 0))


def fill(im, mask, top, bottom, y0=0, y1=IH):
    t = ((np.arange(IH * S) / S - y0) / (y1 - y0)).clip(0, 1)[:, None, None]
    g = np.broadcast_to(rgb(top) * (1 - t) + rgb(bottom) * t, (IH * S, IW * S, 3)).astype('uint8')
    im.paste(Image.fromarray(g), (0, 0), mask)


def cloud(im, dx, dy, k, top, bottom):
    m = Image.new('L', im.size, 0)
    d = ImageDraw.Draw(m)
    for x, y, r in ((12, 24, 9), (24, 16, 13), (37, 22, 10)):
        d.ellipse([v * S for v in ((x - r) * k + dx, (y - r) * k + dy, (x + r) * k + dx, (y + r) * k + dy)], fill=255)
    d.rounded_rectangle([v * S for v in (4 * k + dx, 17 * k + dy, 47 * k + dx, 33 * k + dy)], 8 * k * S, fill=255)
    fill(im, m, top, bottom, dy, dy + 33 * k)


def sun(im, cx, cy, r, rays=True):
    m = Image.new('L', im.size, 0)
    d = ImageDraw.Draw(m)
    d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=255)
    if rays:
        for i in range(8):
            a = i * np.pi / 4
            p = [(cx + np.cos(a) * q, cy + np.sin(a) * q) for q in (r + 4, r + 7.5)]
            d.line([(x * S, y * S) for x, y in p], fill=255, width=int(2.8 * S))
            for x, y in p:
                d.ellipse([(x - 1.4) * S, (y - 1.4) * S, (x + 1.4) * S, (y + 1.4) * S], fill=255)
    fill(im, m, '#FFD25E', '#FF9F2E', cy - r - 7, cy + r + 7)


FRONT, BACK = ('#E9EFFF', '#B9C7F1'), ('#A9B8EC', '#8797DC')


def bars(im, items, color, width):
    d = ImageDraw.Draw(im)
    c = tuple(int(v) for v in rgb(color)) + (255,)
    for x0, y0, x1, y1 in items:
        d.line([x0 * S, y0 * S, x1 * S, y1 * S], fill=c, width=int(width * S))
        for x, y in ((x0, y0), (x1, y1)):
            d.ellipse([(x - width / 2) * S, (y - width / 2) * S, (x + width / 2) * S, (y + width / 2) * S], fill=c)


def icon(name):
    im = layer()
    if name == 'clear':
        sun(im, 30, 21, 11)
    elif name == 'partly':
        sun(im, 40, 14, 9.5, False)
        cloud(im, 3, 6, 1, *FRONT)
    elif name == 'cloudy':
        cloud(im, 19, 0, .78, *BACK)
        cloud(im, 2, 6, 1, *FRONT)
    else:
        cloud(im, 8, 0, .86, *(FRONT if name != 'thunder' else ('#E3E9FB', '#A3B2E8')))
        if name == 'fog':
            bars(im, [(10, 33, 40, 33), (18, 39, 50, 39)], '#9FAEDF', 3)
        elif name == 'rain':
            bars(im, [(18, 32, 15.5, 38.5), (29, 32, 26.5, 38.5), (40, 32, 37.5, 38.5)], '#3F8CFF', 3)
        elif name == 'snow':
            bars(im, [(17, 34, 17, 34), (29, 38, 29, 38), (41, 34, 41, 34)], '#7FB4FF', 4.6)
        elif name == 'thunder':
            ImageDraw.Draw(im).polygon([(x * S, y * S) for x, y in ((31, 20), (21, 32), (28, 32), (25, 41.5), (37, 28), (30, 28), (34, 20))], fill='#FFB020')
    return im.resize((OW, OH), Image.LANCZOS)


def indexed(im):
    """LVGL I8 with an alpha palette: 1 KB palette + one byte per pixel."""
    a = np.asarray(im).astype(int)
    a[a[..., 3] < 6] = 0
    # Octree is Pillow's only RGBA quantizer; it keeps the anti-aliased edges.
    q = Image.fromarray(a.astype('uint8'), 'RGBA').quantize(256, method=Image.Quantize.FASTOCTREE)
    pal = np.array(q.getpalette('RGBA') + [0] * 1024)[:1024].reshape(256, 4)
    return bytes(pal[:, [2, 1, 0, 3]].astype('uint8').tobytes()) + bytes(np.asarray(q).tobytes())


def orb(size):
    """小智's face in the soft themes: a glossy ball; the eyes are drawn by the firmware."""
    k = 6
    n = size * k
    y, x = np.mgrid[0:n, 0:n].astype(float)
    c, r = (n - 1) / 2, n / 2 - k
    a = np.deg2rad(52)
    t = (((x - c + r) * np.cos(a) + (y - c + r) * np.sin(a)) / (2 * r * (np.cos(a) + np.sin(a)))).clip(0, 1)
    stops = [rgb(s) for s in ('#BFE6FF', '#8FA6FF', '#7D6BEA', '#C98BE8')]
    im = np.stack([np.interp(t, np.linspace(0, 1, 4), [s[i] for s in stops]) for i in range(3)], -1)

    def glow(cx, cy, rx, ry, colour, strength):
        d = ((x - c - cx * r) / (rx * r)) ** 2 + ((y - c - cy * r) / (ry * r)) ** 2
        m = np.exp(-d * .8)[..., None] * strength
        return im * (1 - m) + rgb(colour) * m
    im = glow(-.35, -.5, .55, .38, '#FFFFFF', .78)
    im = glow(.3, .72, .6, .3, '#FFC2E6', .72)
    mask = np.hypot(x - c, y - c) <= r
    px = np.dstack([im, mask * 255.]).astype('uint8')
    # Premultiplied reduction keeps the rim free of dark fringes.
    f = px.astype(float)
    f[..., :3] *= f[..., 3:] / 255
    f = f.reshape(size, k, size, k, 4).mean((1, 3))
    f[..., :3] = np.where(f[..., 3:] > 0, f[..., :3] * 255 / np.maximum(f[..., 3:], 1e-6), 0)
    return f


def indexed_ball(f):
    """I8 with an error-diffused palette, so the wide gradient shows no bands."""
    h, w, _ = f.shape
    solid = f[..., 3] > 254
    base = Image.fromarray(np.where(f[..., 3:] > 0, f[..., :3], 160).round().astype('uint8'))
    pal = np.array(base.quantize(200, method=Image.Quantize.MEDIANCUT, kmeans=3).getpalette()[:600], float).reshape(-1, 3)
    out = np.zeros((h, w), int)
    err = np.zeros((h + 1, w + 2, 3))
    for yy in range(h):
        for xx in range(w):
            if not solid[yy, xx]:
                continue
            want = f[yy, xx, :3] + err[yy, xx + 1]
            i = int(((pal - want) ** 2).sum(1).argmin())
            out[yy, xx] = i
            e = (want - pal[i]) * .8
            err[yy, xx + 2] += e * 7 / 16
            err[yy + 1, xx] += e * 3 / 16
            err[yy + 1, xx + 1] += e * 5 / 16
            err[yy + 1, xx + 2] += e / 16
    table = np.zeros((256, 4), int)
    table[:len(pal), :3], table[:len(pal), 3] = pal.round(), 255  # flat art may need fewer colours
    edge = [(yy, xx) for yy, xx in zip(*np.nonzero(~solid & (f[..., 3] > 5)))]
    e = np.array([f[p] for p in edge])
    cent = e[np.linspace(0, len(e) - 1, 55).astype(int)]
    for _ in range(12):
        near = ((e[:, None] - cent[None]) ** 2).sum(2).argmin(1)
        cent = np.array([e[near == i].mean(0) if (near == i).any() else cent[i] for i in range(55)])
    table[200:255] = cent.round()
    out[~solid] = 255  # transparent
    for p, i in zip(edge, near):
        out[p] = 200 + i
    return bytes(table[:, [2, 1, 0, 3]].clip(0, 255).astype('uint8').tobytes()) + bytes(out.astype('uint8').tobytes())


def rows(data, n=24):
    return ''.join('    ' + ','.join(map(str, data[i:i + n])) + ',\n' for i in range(0, len(data), n))


def cassette(w, h, light, detail, shadow=0):
    """Podcast cassette without the two hubs, which the firmware draws turning on top.
    Returns premultiplied-reduced RGBA and the hub centres; `shadow` adds a soft margin."""
    s, k = 8, h / 100
    cw, ch = w + 2 * shadow, h + (shadow * 2 + 2 if shadow else 0)
    shell, edge, paper, dark = (('#46527E', '#6B79AC', '#FFFFFF', '#1C2340') if light else
                                ('#2A3556', '#4A5A8C', '#E9EDF8', '#0D1426'))
    im = Image.new('RGBA', (cw * s, ch * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    ox = shadow

    def box(x, y, ww, hh, r, c):
        d.rounded_rectangle([(x + ox) * s, y * s, (x + ox + ww) * s - 1, (y + hh) * s - 1], r * s, fill=c)

    def disc(x, y, r, c):
        d.ellipse([(x + ox - r) * s, (y - r) * s, (x + ox + r) * s, (y + r) * s], fill=c)
    box(0, 0, w, h, 10 * k + 2, edge)
    box(1, 1, w - 2, h - 2, 10 * k + 1, shell)
    m = 10 * k
    box(m, 8 * k, w - 2 * m, 66 * k, 5 * k + 1, paper)
    for i, c in enumerate(('#58CDB4', '#FFC067', '#8D9BF5')):
        box(m, (27 + 5 * i) * k, w - 2 * m, 5 * k, 0, c)
    ww, wh, wy = w * .62, 34 * k, 32 * k
    wx = (w - ww) / 2
    box(wx, wy, ww, wh, wh / 2, dark)
    cy, hubs = wy + wh / 2, (wx + wh / 2 + k, wx + ww - wh / 2 - k)
    # Wound tape seen through the middle window.
    clip = Image.new('L', im.size, 0)
    a, b = wx + wh * 1.12, wx + ww - wh * 1.12
    ImageDraw.Draw(clip).rounded_rectangle([(a + ox) * s, (wy + 5 * k) * s, (b + ox) * s, (wy + wh - 5 * k) * s], 3 * k * s, fill=255)
    tape = Image.new('RGBA', im.size, rgb8('#33406A'))
    e = ImageDraw.Draw(tape)
    for x, r in zip(hubs, (40, 46)):
        for i in range(6):
            q = (r - 2.2 * i) * k
            e.ellipse([(x + ox - q) * s, (cy - q) * s, (x + ox + q) * s, (cy + q) * s], fill='#8A5A44' if i % 2 else '#70463A')
    im.paste(tape, (0, 0), clip)
    if detail:
        top = h - 17 * k
        d.polygon([(v * s + (0 if i % 2 else ox * s)) for i, v in enumerate((w * .2, h - 1, w * .235, top, w * .765, top, w * .8, h - 1))], fill=edge)
        for x in (.31, .42, .58, .69):
            disc(w * x, h - 8 * k, 2.6 * k, dark)
        for x, y in ((5.5 * k, 5.5 * k), (w - 5.5 * k, 5.5 * k), (5.5 * k, 94 * k), (w - 5.5 * k, 94 * k)):
            disc(x, y, 1.8 * k, dark)
    else:
        for x in hubs:  # too small to turn: drawn in place
            disc(x, cy, 13.5 * k, '#F4F6FF')
            disc(x, cy, 6 * k, dark)
    if shadow:
        blur = Image.new('L', im.size, 0)
        ImageDraw.Draw(blur).rounded_rectangle([(ox + 6) * s, 14 * s, (ox + w - 6) * s, (h + 5) * s], 12 * s, fill=105)
        under = Image.new('RGBA', im.size, rgb8('#46527E'))
        under.putalpha(blur.filter(ImageFilter.GaussianBlur(shadow * .55 * s)))
        im = Image.alpha_composite(under, im)
    return reduce(np.asarray(im).astype(float), s), [round(x + ox) for x in hubs], round(cy)


def rgb8(s):
    return tuple(int(v) for v in rgb(s)) + (255,)


def reduce(f, k):
    f = f.copy()
    f[..., :3] *= f[..., 3:] / 255
    f = f.reshape(f.shape[0] // k, k, f.shape[1] // k, k, 4).mean((1, 3))
    f[..., :3] = np.where(f[..., 3:] > 0, f[..., :3] * 255 / np.maximum(f[..., 3:], 1e-6), 0)
    return f


HUB, HUB_STEPS = 30, 4


def hub_strip():
    """Toothed hub in four steps of 15 degrees; six teeth, so step 4 equals step 0."""
    s, n = 8, HUB * 8
    frames = []
    for step in range(HUB_STEPS):
        im = Image.new('RGBA', (n, n), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        c, r, q = n / 2, 14.2 * s, 9.1 * s
        d.ellipse([c - r, c - r, c + r, c + r], fill='#F4F6FF')
        d.ellipse([c - q, c - q, c + q, c + q], fill='#0D1426')
        for t in range(6):
            a = np.deg2rad(15 * step + 60 * t)
            d.line([c + np.cos(a) * q * 1.1, c + np.sin(a) * q * 1.1, c + np.cos(a) * q * .5, c + np.sin(a) * q * .5], fill='#F4F6FF', width=int(2.8 * s))
        frames.append(reduce(np.asarray(im).astype(float), s))
    return np.concatenate(frames)


NOTE = '// Generated by tools/gen_soft_assets.py; do not edit by hand.\n'
bg = NOTE + '#include <stdint.h>\n'
for name, grid in GRIDS.items():
    gh, gw, _ = grid.shape
    bg += f'static const uint8_t s_{name}_grid[{gh}][{gw}][3] = {{\n'
    bg += ''.join('    {' + ','.join('{%d,%d,%d}' % tuple(c) for c in row) + '},\n' for row in grid) + '};\n'
(ROOT / 'main/ui/ui_soft_grid.h').write_text(bg, encoding='utf-8', newline='\n')

ICONS = ['clear', 'partly', 'cloudy', 'fog', 'rain', 'snow', 'thunder']
out = NOTE + '#include "apps/home/weather_art.h"\n\n'
for n in ICONS:
    data = indexed(icon(n))
    out += f'static const uint8_t s_{n}[] __attribute__((aligned(4))) = {{\n{rows(data)}}};\n'
out += '#define ART(px) {.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I8, .w = %d, .h = %d, .stride = %d}, .data_size = sizeof(px), .data = px}\n' % (OW, OH, OW)
out += 'static const lv_image_dsc_t s_art[] = {' + ', '.join(f'ART(s_{n})' for n in ICONS) + '};\n\n'
out += '''const lv_image_dsc_t *weather_art(uint16_t code)
{
    // Same WMO grouping as the pixel icons in app_home.cc.
    int i = 2;
    if (code == 0) i = 0;
    else if (code == 1 || code == 2) i = 1;
    else if (code == 45 || code == 48) i = 3;
    else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) i = 4;
    else if ((code >= 71 && code <= 77) || code == 85 || code == 86) i = 5;
    else if (code >= 95) i = 6;
    return &s_art[i];
}
'''
(ROOT / 'main/apps/home/weather_art.c').write_text(out, encoding='utf-8', newline='\n')
orbs = NOTE + '#include "apps/xiaozhi/orb_art.h"\n\n'
for n, size in (('big', 112), ('mini', 30)):
    data = indexed_ball(orb(size))
    orbs += f'static const uint8_t s_{n}[] __attribute__((aligned(4))) = {{\n{rows(data)}}};\n'
    orbs += f'const lv_image_dsc_t xiaozhi_orb_{n} = {{.header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I8, .w = {size}, .h = {size}, .stride = {size}}}, .data_size = sizeof(s_{n}), .data = s_{n}}};\n'
(ROOT / 'main/apps/xiaozhi/orb_art.c').write_text(orbs, encoding='utf-8', newline='\n')
print('grids', sum(g.size for g in GRIDS.values()), 'bytes; icons', len(ICONS) * (1024 + OW * OH), 'bytes')

tape = NOTE + '#include "apps/podcast/tape_art.h"\n\n'
decl = ''
art = {}
for n, args in {'day': (168, 106, True, True, 8), 'night': (168, 106, False, True), 'mini_day': (66, 42, True, False), 'mini_night': (66, 42, False, False)}.items():
    art[n], hubs, cy = cassette(*args)
    decl += f'#define TAPE_{n.upper()}_HUB_LEFT {hubs[0]}\n#define TAPE_{n.upper()}_HUB_RIGHT {hubs[1]}\n#define TAPE_{n.upper()}_HUB_Y {cy}\n' if 'mini' not in n else ''
art['hub'] = hub_strip()
for n, f in art.items():
    h, w, _ = f.shape
    tape += f'static const uint8_t s_{n}[] __attribute__((aligned(4))) = {{\n{rows(indexed_ball(f))}}};\n'
    tape += f'const lv_image_dsc_t tape_{n} = {{.header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_I8, .w = {w}, .h = {h}, .stride = {w}}}, .data_size = sizeof(s_{n}), .data = s_{n}}};\n'
    decl += f'extern const lv_image_dsc_t tape_{n};  // {w}x{h}\n'
(ROOT / 'main/apps/podcast/tape_art.c').write_text(tape, encoding='utf-8', newline='\n')
(ROOT / 'main/apps/podcast/tape_art.h').write_text(NOTE + f'''#pragma once
#include "lvgl.h"
#ifdef __cplusplus
extern "C" {{
#endif
// Podcast cassettes of the soft themes. The large ones have no hubs: draw one
// {HUB}x{HUB} step of tape_hub centred on each hub position.
#define TAPE_HUB_SIZE {HUB}
#define TAPE_HUB_STEPS {HUB_STEPS}
{decl}#ifdef __cplusplus
}}
#endif
''', encoding='utf-8', newline='\n')
