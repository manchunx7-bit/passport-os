"""Convert logo_master.png into squircle-masked PNG, multi-size ICO, and taskbar preview."""

from __future__ import annotations

from pathlib import Path
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = Path(__file__).resolve().parent / "ui" / "assets"
OUTPUT_DIR = ROOT / "output"

LOGO_MASTER = ASSETS_DIR / "logo_master.png"
LOGO_PNG = ASSETS_DIR / "logo.png"
LOGO_ICO = ASSETS_DIR / "logo.ico"
PREVIEW_PNG = OUTPUT_DIR / "logo-preview.png"

ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]


def build_squircle_mask(size: int = 1024, half_extent: float = 440.0, power: float = 5.0) -> Image.Image:
    """Create an anti-aliased continuous-curvature macOS squircle L mask."""
    half = size // 2
    cx = (size - 1) / 2.0
    inv_r = 1.0 / half_extent
    inv_p = 1.0 / power
    q = bytearray(half * half)
    idx = 0
    for y in range(half):
        dy_n = (abs(y - cx) * inv_r) ** power
        for x in range(half):
            d = (dy_n + (abs(x - cx) * inv_r) ** power) ** inv_p
            sd = half_extent * (1.0 - d)
            if sd >= 0.75:
                q[idx] = 255
            elif sd <= -0.75:
                q[idx] = 0
            else:
                q[idx] = max(0, min(255, int(((sd + 0.75) / 1.5) * 255.0 + 0.5)))
            idx += 1

    tl = Image.frombytes("L", (half, half), bytes(q))
    mask = Image.new("L", (size, size), 0)
    mask.paste(tl, (0, 0))
    mask.paste(tl.transpose(Image.Transpose.FLIP_LEFT_RIGHT), (half, 0))
    mask.paste(tl.transpose(Image.Transpose.FLIP_TOP_BOTTOM), (0, half))
    mask.paste(tl.transpose(Image.Transpose.ROTATE_180), (half, half))
    return mask


def _center_crop_square(img: Image.Image) -> Image.Image:
    w, h = img.size
    if w == h:
        return img
    side = min(w, h)
    left = (w - side) // 2
    top = (h - side) // 2
    return img.crop((left, top, left + side, top + side))


def _compose_master_badge(master_src: Image.Image, size: int = 1024) -> Image.Image:
    sq = _center_crop_square(master_src.convert("RGBA")).resize((size, size), Image.Resampling.LANCZOS)
    outer_mask = build_squircle_mask(size=size, half_extent=440.0, power=5.0)
    inner_mask = build_squircle_mask(size=size, half_extent=437.0, power=5.0)

    # Subtle ambient drop shadow under the squircle
    shadow_alpha = Image.new("L", (size, size), 0)
    shadow_alpha.paste(outer_mask, (0, 14))
    shadow_alpha = shadow_alpha.filter(ImageFilter.GaussianBlur(radius=14))
    shadow_alpha = shadow_alpha.point(lambda a: int(a * 0.34))
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    shadow_layer = Image.new("RGBA", (size, size), (4, 8, 18, 255))
    shadow_layer.putalpha(shadow_alpha)
    canvas.alpha_composite(shadow_layer)

    # Apply squircle mask to master artwork
    badge = sq.copy()
    badge.putalpha(outer_mask)
    canvas.alpha_composite(badge)

    # Optical top-left glass specular inner rim
    ring_alpha = ImageChops.subtract(outer_mask, inner_mask)
    grad = Image.new("L", (size, size), 0)
    gd = ImageDraw.Draw(grad)
    # Linear vertical-diagonal fade from top-left specular to subtle bottom rim
    for y in range(size):
        alpha_val = max(24, min(120, int(120 - (y / size) * 86)))
        gd.line([(0, y), (size - 1, y)], fill=alpha_val)
    rim_alpha = ImageChops.multiply(ring_alpha, grad)
    rim_layer = Image.new("RGBA", (size, size), (255, 255, 255, 255))
    rim_layer.putalpha(rim_alpha)
    canvas.alpha_composite(rim_layer)
    return canvas


def _save_preview_sheet(master_rgba: Image.Image, out_path: Path) -> None:
    """Generate light + dark Windows 11 taskbar background QA contact sheet."""
    sheet_w, sheet_h = 840, 380
    sheet = Image.new("RGBA", (sheet_w, sheet_h), (236, 239, 244, 255))
    d = ImageDraw.Draw(sheet)
    d.rectangle([0, sheet_h // 2, sheet_w, sheet_h], fill=(28, 31, 38, 255))
    d.line([0, sheet_h // 2, sheet_w, sheet_h // 2], fill=(120, 130, 145, 90), width=1)

    display_sizes = [128, 64, 48, 32, 24, 16]
    for strip_idx, y_center in enumerate((sheet_h // 4, (sheet_h * 3) // 4)):
        x = 56
        for sz in display_sizes:
            icon = master_rgba.resize((sz, sz), Image.Resampling.LANCZOS)
            if sz <= 32:
                icon = icon.filter(ImageFilter.UnsharpMask(radius=0.6, percent=85, threshold=2))
            sheet.alpha_composite(icon, (x, y_center - sz // 2))
            label_col = (40, 46, 56, 220) if strip_idx == 0 else (226, 232, 240, 220)
            d.text((x, y_center + max(sz // 2, 24) + 12), f"{sz}px", fill=label_col)
            x += max(sz, 48) + 46
    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path, format="PNG")


def build_logo() -> None:
    if not LOGO_MASTER.is_file():
        raise FileNotFoundError(f"Master artwork missing: {LOGO_MASTER}")
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)

    with Image.open(LOGO_MASTER) as src:
        master_1024 = _compose_master_badge(src, size=1024)

    png_512 = master_1024.resize((512, 512), Image.Resampling.LANCZOS)
    png_512.save(LOGO_PNG, format="PNG")

    frames: list[Image.Image] = []
    for sz in sorted(ICO_SIZES, reverse=True):
        frame = master_1024.resize((sz, sz), Image.Resampling.LANCZOS)
        if sz <= 32:
            frame = frame.filter(ImageFilter.UnsharpMask(radius=0.6, percent=85, threshold=2))
        frames.append(frame)

    frames[0].save(LOGO_ICO, format="ICO", append_images=frames[1:])
    _save_preview_sheet(master_1024, PREVIEW_PNG)

    with Image.open(LOGO_ICO) as ico_check:
        stored_sizes = sorted(ico_check.info.get("sizes", set()))
    print(f"LOGO_BUILD: OK png={LOGO_PNG.stat().st_size}B ico={LOGO_ICO.stat().st_size}B sizes={stored_sizes}")


if __name__ == "__main__":
    try:
        build_logo()
    except Exception as exc:
        print(f"LOGO_BUILD: FAILED {exc}", file=sys.stderr)
        raise
