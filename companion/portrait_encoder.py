"""Pixel-faithful PT37 (RGB565) and PT35 (4-tone mono) portrait encoder for Passport OS."""

from __future__ import annotations

import io
import math
from typing import Literal

from PIL import Image, ImageDraw

PORTRAIT_W = 96
PORTRAIT_H = 138
PORTRAIT_PIXELS = PORTRAIT_W * PORTRAIT_H
MASK_BYTES = PORTRAIT_PIXELS // 8  # 1656 bytes (1bpp MSB-first)

# 4x4 Bayer ordered dithering threshold matrix (normalized to 0..15)
_BAYER4 = (
    (0, 8, 2, 10),
    (12, 4, 14, 6),
    (3, 11, 1, 9),
    (15, 7, 13, 5),
)

_STYLE_TO_PRESET = {
    "dither": 1,       # dots
    "flat": 2,         # flat 4-tone
    "flat_dither": 3,  # hybrid
}


def render_preset_image(preset: str = "cat", size: int = 256) -> Image.Image:
    """Render one of the built-in illustrated portrait presets as an RGB Pillow Image."""
    img = Image.new("RGB", (size, size), (15, 23, 42))
    draw = ImageDraw.Draw(img)
    s = size / 96.0

    if preset == "silhouette":
        for y in range(size):
            t = y / max(1, size - 1)
            r = int(39 + (16 - 39) * t)
            g = int(60 + (24 - 60) * t)
            b = int(44 + (18 - 44) * t)
            draw.line([(0, y), (size, y)], fill=(r, g, b))
        draw.ellipse([30 * s, 22 * s, 66 * s, 58 * s], fill=(243, 210, 179))
        draw.chord([29 * s, 15 * s, 67 * s, 53 * s], 180, 360, fill=(31, 41, 55))
        draw.chord([18 * s, 62 * s, 78 * s, 122 * s], 180, 360, fill=(59, 130, 246))
        return img

    if preset == "astro":
        for y in range(size):
            t = y / max(1, size - 1)
            r = int(17 + (49 - 17) * t)
            g = int(24 + (46 - 24) * t)
            b = int(39 + (129 - 39) * t)
            draw.line([(0, y), (size, y)], fill=(r, g, b))
        draw.ellipse([23 * s, 21 * s, 73 * s, 71 * s], fill=(248, 250, 252))
        draw.ellipse([31 * s, 34 * s, 65 * s, 60 * s], fill=(245, 158, 11))
        draw.ellipse([36 * s, 38 * s, 46 * s, 44 * s], fill=(255, 243, 204))
        draw.rectangle([26 * s, 70 * s, 70 * s, 96 * s], fill=(226, 232, 240))
        return img

    # Default: pixel cat
    for y in range(size):
        t = y / max(1, size - 1)
        r = int(30 + (15 - 30) * t)
        g = int(41 + (23 - 41) * t)
        b = int(59 + (42 - 59) * t)
        draw.line([(0, y), (size, y)], fill=(r, g, b))
    draw.polygon([(22 * s, 42 * s), (26 * s, 18 * s), (42 * s, 32 * s)], fill=(249, 115, 22))
    draw.polygon([(74 * s, 42 * s), (70 * s, 18 * s), (54 * s, 32 * s)], fill=(249, 115, 22))
    draw.ellipse([22 * s, 26 * s, 74 * s, 78 * s], fill=(251, 146, 60))
    draw.rectangle([28 * s, 43 * s, 45 * s, 53 * s], fill=(14, 165, 233))
    draw.rectangle([51 * s, 43 * s, 68 * s, 53 * s], fill=(14, 165, 233))
    draw.rectangle([30 * s, 45 * s, 35 * s, 48 * s], fill=(224, 242, 254))
    draw.rectangle([53 * s, 45 * s, 58 * s, 48 * s], fill=(224, 242, 254))
    draw.rectangle([45 * s, 58 * s, 51 * s, 62 * s], fill=(124, 45, 18))
    draw.rectangle([34 * s, 76 * s, 62 * s, 96 * s], fill=(124, 45, 18))
    return img


def prepare_portrait_crop(
    source: Image.Image,
    zoom_pct: float = 100.0,
    pan_x_pct: float = 0.0,
    pan_y_pct: float = 0.0,
) -> Image.Image:
    """Crop/zoom source image into exact 96x138 RGB matching Home screen portrait frame."""
    rgb = source.convert("RGB")
    sw, sh = rgb.size
    zoom = max(1.0, min(3.0, float(zoom_pct) / 100.0))
    scale = max(PORTRAIT_W / sw, PORTRAIT_H / sh) * zoom
    dw = max(1, int(round(sw * scale)))
    dh = max(1, int(round(sh * scale)))
    resized = rgb.resize((dw, dh), Image.Resampling.LANCZOS)

    cx = (dw - PORTRAIT_W) / 2.0 - (float(pan_x_pct) / 100.0) * PORTRAIT_W
    cy = (dh - PORTRAIT_H) / 2.0 - (float(pan_y_pct) / 100.0) * PORTRAIT_H

    canvas = Image.new("RGB", (PORTRAIT_W, PORTRAIT_H), (16, 20, 24))
    canvas.paste(resized, (-int(round(cx)), -int(round(cy))))
    return canvas


def encode_pt37_rgb565(
    source: Image.Image,
    zoom_pct: float = 100.0,
    pan_x_pct: float = 0.0,
    pan_y_pct: float = 0.0,
    retention: int = 100,
) -> bytes:
    """Encode image to exact 28,160-byte PT37 true-color RGB565 payload."""
    cropped = prepare_portrait_crop(source, zoom_pct, pan_x_pct, pan_y_pct)
    ret = max(0, min(100, int(retention)))
    out = bytearray(8 + PORTRAIT_PIXELS * 2 + MASK_BYTES)
    out[0:4] = b"PT37"
    out[4] = 0
    out[5] = ret
    out[6] = 0
    out[7] = 0

    raw_px = cropped.get_flattened_data() if hasattr(cropped, "get_flattened_data") else cropped.getdata()
    pixels = [(raw_px[i], raw_px[i + 1], raw_px[i + 2]) for i in range(0, len(raw_px), 3)] if isinstance(raw_px[0], int) else list(raw_px)
    w_off = 8
    for r, g, b in pixels:
        val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        out[w_off] = val & 0xFF
        out[w_off + 1] = (val >> 8) & 0xFF
        w_off += 2

    # Full opaque visibility mask (MSB-first 1bpp)
    mask_start = 8 + PORTRAIT_PIXELS * 2
    out[mask_start:] = b"\xFF" * MASK_BYTES
    return bytes(out)


def encode_pt35_mono(
    source: Image.Image,
    style: Literal["dither", "flat", "flat_dither"] = "dither",
    zoom_pct: float = 100.0,
    pan_x_pct: float = 0.0,
    pan_y_pct: float = 0.0,
) -> bytes:
    """Encode image to exact 4,976-byte PT35 2bpp theme-monochrome payload."""
    preset = _STYLE_TO_PRESET.get(style, 1)
    cropped = prepare_portrait_crop(source, zoom_pct, pan_x_pct, pan_y_pct)
    raw_px = cropped.get_flattened_data() if hasattr(cropped, "get_flattened_data") else cropped.getdata()
    pixels = [(raw_px[i], raw_px[i + 1], raw_px[i + 2]) for i in range(0, len(raw_px), 3)] if isinstance(raw_px[0], int) else list(raw_px)

    tone_bytes = bytearray(PORTRAIT_PIXELS // 4)
    for idx, (r, g, b) in enumerate(pixels):
        row = idx // PORTRAIT_W
        col = idx % PORTRAIT_W
        lum = (0.299 * r + 0.587 * g + 0.114 * b) / 255.0
        if preset == 2:  # flat
            tone = 0 if lum < 0.25 else (1 if lum < 0.52 else (2 if lum < 0.78 else 3))
        elif preset == 1:  # dither
            thresh = (_BAYER4[row & 3][col & 3] + 0.5) / 16.0
            scaled = lum * 3.0
            base = int(math.floor(scaled))
            tone = min(3, base + (1 if (scaled - base) > thresh else 0))
        else:  # hybrid flat + dither
            thresh = (_BAYER4[row & 3][col & 3] + 0.5) / 16.0
            poster = round(lum * 5.0) / 5.0
            scaled = poster * 3.0
            base = int(math.floor(scaled))
            tone = min(3, base + (1 if (scaled - base) > thresh else 0))

        shift = 6 - 2 * (idx & 3)
        tone_bytes[idx >> 2] |= (tone & 3) << shift

    header = bytes([ord("P"), ord("T"), ord("3"), ord("5"), preset, 0, 0, 0])
    mask = b"\xFF" * MASK_BYTES
    return header + bytes(tone_bytes) + mask


def load_image_from_bytes(raw: bytes) -> Image.Image:
    """Load an uploaded user image from bytes."""
    return Image.open(io.BytesIO(raw))


def _rgb565_to_rgb(val: int) -> tuple[int, int, int]:
    r = ((val >> 11) & 0x1F) * 255 // 31
    g = ((val >> 5) & 0x3F) * 255 // 63
    b = (val & 0x1F) * 255 // 31
    return (r, g, b)


def decode_portrait_to_png(blob: bytes) -> bytes:
    """Decode PT37 (RGB565), PT36 (15-color), or PT35 (4-tone mono) portrait blob to 96x138 PNG."""
    if len(blob) < 8:
        raise ValueError("portrait too short")
    magic = blob[:4]
    img = Image.new("RGBA", (PORTRAIT_W, PORTRAIT_H), (16, 20, 24, 255))
    px = img.load()

    if magic == b"PT37" and len(blob) >= 8 + PORTRAIT_PIXELS * 2 + MASK_BYTES:
        pix_off = 8
        mask_off = 8 + PORTRAIT_PIXELS * 2
        for i in range(PORTRAIT_PIXELS):
            visible = bool(blob[mask_off + (i >> 3)] & (128 >> (i & 7)))
            if not visible:
                px[i % PORTRAIT_W, i // PORTRAIT_W] = (16, 20, 24, 255)
                continue
            val = blob[pix_off + i * 2] | (blob[pix_off + i * 2 + 1] << 8)
            r, g, b = _rgb565_to_rgb(val)
            px[i % PORTRAIT_W, i // PORTRAIT_W] = (r, g, b, 255)
    elif magic == b"PT36" and len(blob) >= 8 + 32 + PORTRAIT_PIXELS // 2:
        palette = [(16, 20, 24)]
        for c_idx in range(1, 16):
            val = blob[8 + c_idx * 2] | (blob[8 + c_idx * 2 + 1] << 8)
            palette.append(_rgb565_to_rgb(val))
        idx_off = 40
        for i in range(PORTRAIT_PIXELS):
            c = (blob[idx_off + (i >> 1)] >> (0 if (i & 1) else 4)) & 0x0F
            r, g, b = palette[c]
            px[i % PORTRAIT_W, i // PORTRAIT_W] = (r, g, b, 255)
    elif magic == b"PT35" and len(blob) >= 8 + PORTRAIT_PIXELS // 4 + MASK_BYTES:
        tones = ((10, 18, 13), (29, 71, 43), (74, 156, 98), (216, 245, 224))
        tone_off = 8
        mask_off = 8 + PORTRAIT_PIXELS // 4
        for i in range(PORTRAIT_PIXELS):
            visible = bool(blob[mask_off + (i >> 3)] & (128 >> (i & 7)))
            if not visible:
                px[i % PORTRAIT_W, i // PORTRAIT_W] = tones[0] + (255,)
                continue
            lvl = (blob[tone_off + (i >> 2)] >> (6 - 2 * (i & 3))) & 3
            r, g, b = tones[lvl]
            px[i % PORTRAIT_W, i // PORTRAIT_W] = (r, g, b, 255)
    else:
        raise ValueError("unsupported portrait format")

    buf = io.BytesIO()
    img.convert("RGB").save(buf, format="PNG")
    return buf.getvalue()
