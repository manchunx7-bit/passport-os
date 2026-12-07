"""Tiny Canvas-like wrapper over Windows GDI+ (gdiplus.dll, part of Windows) via ctypes.

Draws anti-aliased bezier paths, gradients and round-capped strokes straight into a
32-bit premultiplied ARGB buffer - the exact format UpdateLayeredWindow wants - so the
desktop pet needs no extra Python dependency. Windows only.
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import math
from typing import Iterable, Sequence

_gp = None
_token = ctypes.c_size_t()
_f = ctypes.c_float


class _StartupInput(ctypes.Structure):
    _fields_ = [("GdiplusVersion", ctypes.c_uint32), ("DebugEventCallback", ctypes.c_void_p),
                ("SuppressBackgroundThread", wintypes.BOOL), ("SuppressExternalCodecs", wintypes.BOOL)]


class PointF(ctypes.Structure):
    _fields_ = [("X", ctypes.c_float), ("Y", ctypes.c_float)]


def _lib():
    global _gp
    if _gp is None:
        _gp = ctypes.WinDLL("gdiplus")
        st = _gp.GdiplusStartup(ctypes.byref(_token), ctypes.byref(_StartupInput(1, None, False, False)), None)
        if st != 0:
            raise OSError(f"GdiplusStartup failed: {st}")
    return _gp


def argb(rgb: int | str, alpha: float = 1.0) -> int:
    """'#RRGGBB' or 0xRRGGBB plus 0..1 alpha -> 0xAARRGGBB."""
    if isinstance(rgb, str):
        rgb = int(rgb.lstrip("#"), 16)
    a = max(0, min(255, int(round(alpha * 255))))
    return (a << 24) | (rgb & 0xFFFFFF)


def mix(c1: str, c2: str, t: float) -> str:
    a = int(c1.lstrip("#"), 16)
    b = int(c2.lstrip("#"), 16)
    out = 0
    for sh in (16, 8, 0):
        x = (a >> sh) & 255
        y = (b >> sh) & 255
        out |= int(round(x + (y - x) * t)) << sh
    return f"#{out:06X}"


class Path:
    """Path builder; coordinates are floats in the current world transform."""

    def __init__(self) -> None:
        self.h = ctypes.c_void_p()
        _lib().GdipCreatePath(1, ctypes.byref(self.h))  # FillModeWinding
        self._x = 0.0
        self._y = 0.0

    def move(self, x: float, y: float) -> "Path":
        _gp.GdipStartPathFigure(self.h)
        self._x, self._y = x, y
        return self

    def line(self, x: float, y: float) -> "Path":
        _gp.GdipAddPathLine(self.h, _f(self._x), _f(self._y), _f(x), _f(y))
        self._x, self._y = x, y
        return self

    def cubic(self, c1x: float, c1y: float, c2x: float, c2y: float, x: float, y: float) -> "Path":
        _gp.GdipAddPathBezier(self.h, _f(self._x), _f(self._y), _f(c1x), _f(c1y), _f(c2x), _f(c2y), _f(x), _f(y))
        self._x, self._y = x, y
        return self

    def quad(self, cx: float, cy: float, x: float, y: float) -> "Path":
        x0, y0 = self._x, self._y
        return self.cubic(x0 + (cx - x0) * 2 / 3, y0 + (cy - y0) * 2 / 3, x + (cx - x) * 2 / 3, y + (cy - y) * 2 / 3, x, y)

    def smooth(self, pts: Sequence[tuple[float, float]], closed: bool = True) -> "Path":
        """Smooth curve through points using midpoint quadratics (like KuroCat's silhouettes)."""
        n = len(pts)
        if n < 3:
            return self
        if closed:
            mx, my = (pts[-1][0] + pts[0][0]) / 2, (pts[-1][1] + pts[0][1]) / 2
            self.move(mx, my)
            for i in range(n):
                p = pts[i]
                q = pts[(i + 1) % n]
                self.quad(p[0], p[1], (p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
            self.close()
        else:
            self.move(*pts[0])
            for i in range(1, n - 1):
                p, q = pts[i], pts[i + 1]
                self.quad(p[0], p[1], (p[0] + q[0]) / 2, (p[1] + q[1]) / 2)
            self.line(*pts[-1])
        return self

    def ellipse(self, cx: float, cy: float, rx: float, ry: float) -> "Path":
        _gp.GdipAddPathEllipse(self.h, _f(cx - rx), _f(cy - ry), _f(2 * rx), _f(2 * ry))
        return self

    def rrect(self, x: float, y: float, w: float, h: float, r: float) -> "Path":
        r = max(0.1, min(r, w / 2, h / 2))
        k = 0.5523 * r
        self.move(x + r, y).line(x + w - r, y)
        self.cubic(x + w - r + k, y, x + w, y + r - k, x + w, y + r).line(x + w, y + h - r)
        self.cubic(x + w, y + h - r + k, x + w - r + k, y + h, x + w - r, y + h).line(x + r, y + h)
        self.cubic(x + r - k, y + h, x, y + h - r + k, x, y + h - r).line(x, y + r)
        self.cubic(x, y + r - k, x + r - k, y, x + r, y)
        return self.close()

    def poly(self, pts: Iterable[tuple[float, float]]) -> "Path":
        pts = list(pts)
        if pts:
            self.move(*pts[0])
            for p in pts[1:]:
                self.line(*p)
            self.close()
        return self

    def close(self) -> "Path":
        _gp.GdipClosePathFigure(self.h)
        return self

    def __del__(self) -> None:
        if _gp is not None and self.h:
            _gp.GdipDeletePath(self.h)
            self.h = ctypes.c_void_p()


class Canvas:
    """Owns a PARGB bitmap over a caller-provided pixel buffer (e.g. a DIB section)."""

    def __init__(self, width: int, height: int, scan0: int | None = None) -> None:
        gp = _lib()
        self.w, self.h = width, height
        if scan0 is None:
            self._buf = (ctypes.c_ubyte * (width * height * 4))()
            scan0 = ctypes.addressof(self._buf)
        self.bitmap = ctypes.c_void_p()
        st = gp.GdipCreateBitmapFromScan0(width, height, width * 4, 0xE200B, ctypes.c_void_p(scan0), ctypes.byref(self.bitmap))
        if st != 0:
            raise OSError(f"GdipCreateBitmapFromScan0 failed: {st}")
        self.g = ctypes.c_void_p()
        gp.GdipGetImageGraphicsContext(self.bitmap, ctypes.byref(self.g))
        gp.GdipSetSmoothingMode(self.g, 4)       # AntiAlias 8x4
        gp.GdipSetPixelOffsetMode(self.g, 4)     # Half
        gp.GdipSetCompositingQuality(self.g, 0)  # default: HighQuality (gamma) costs ~4 ms/frame for no visible gain
        self._stack: list[int] = []
        self.alpha = 1.0

    # -- state
    def clear(self) -> None:
        _gp.GdipGraphicsClear(self.g, 0)

    def save(self) -> None:
        st = ctypes.c_uint()
        _gp.GdipSaveGraphics(self.g, ctypes.byref(st))
        self._stack.append((st.value, self.alpha))

    def restore(self) -> None:
        st, self.alpha = self._stack.pop()
        _gp.GdipRestoreGraphics(self.g, ctypes.c_uint(st))

    def translate(self, x: float, y: float) -> None:
        _gp.GdipTranslateWorldTransform(self.g, _f(x), _f(y), 0)

    def rotate(self, rad: float) -> None:
        _gp.GdipRotateWorldTransform(self.g, _f(math.degrees(rad)), 0)

    def scale(self, sx: float, sy: float) -> None:
        _gp.GdipScaleWorldTransform(self.g, _f(sx), _f(sy), 0)

    def draw_canvas(self, other: "Canvas", x: float, y: float, w: float, h: float) -> None:
        """Blit another canvas (e.g. a cached static layer) into the rect, in world units."""
        other.flush()
        _gp.GdipDrawImageRect(self.g, other.bitmap, _f(x), _f(y), _f(w), _f(h))

    def clip(self, path: Path) -> None:
        _gp.GdipSetClipPath(self.g, path.h, 1)  # Intersect

    def flush(self) -> None:
        _gp.GdipFlush(self.g, 0)

    # -- brushes
    def _a(self, color: int) -> int:
        if self.alpha >= 0.999:
            return color
        a = int(((color >> 24) & 255) * self.alpha)
        return (a << 24) | (color & 0xFFFFFF)

    def solid(self, color: int) -> ctypes.c_void_p:
        b = ctypes.c_void_p()
        _gp.GdipCreateSolidFill(self._a(color), ctypes.byref(b))
        return b

    def linear(self, x0: float, y0: float, x1: float, y1: float, c0: int, c1: int) -> ctypes.c_void_p:
        b = ctypes.c_void_p()
        _gp.GdipCreateLineBrush(ctypes.byref(PointF(x0, y0)), ctypes.byref(PointF(x1, y1)),
                                self._a(c0), self._a(c1), 3, ctypes.byref(b))  # WrapModeTileFlipXY
        return b

    def radial(self, path: Path, center: int, edge: int, cx: float | None = None, cy: float | None = None) -> ctypes.c_void_p:
        b = ctypes.c_void_p()
        _gp.GdipCreatePathGradientFromPath(path.h, ctypes.byref(b))
        _gp.GdipSetPathGradientCenterColor(b, self._a(center))
        arr = (ctypes.c_uint32 * 1)(self._a(edge))
        n = ctypes.c_int(1)
        _gp.GdipSetPathGradientSurroundColorsWithCount(b, arr, ctypes.byref(n))
        if cx is not None:
            _gp.GdipSetPathGradientCenterPoint(b, ctypes.byref(PointF(cx, cy)))
        return b

    # -- drawing
    def fill(self, path: Path, brush: ctypes.c_void_p | int) -> None:
        own = isinstance(brush, int)
        b = self.solid(brush) if own else brush
        _gp.GdipFillPath(self.g, b, path.h)
        _gp.GdipDeleteBrush(b)

    def stroke(self, path: Path, color: int, width: float, cap: int = 2) -> None:
        pen = ctypes.c_void_p()
        _gp.GdipCreatePen1(self._a(color), _f(width), 2, ctypes.byref(pen))
        _gp.GdipSetPenStartCap(pen, cap)
        _gp.GdipSetPenEndCap(pen, cap)
        _gp.GdipSetPenLineJoin(pen, 2)
        _gp.GdipDrawPath(self.g, pen, path.h)
        _gp.GdipDeletePen(pen)

    def ellipse(self, cx: float, cy: float, rx: float, ry: float, color: int | ctypes.c_void_p) -> None:
        self.fill(Path().ellipse(cx, cy, rx, ry), color)

    def soft(self, cx: float, cy: float, rx: float, ry: float, color: int) -> None:
        """Feathered blob (shadows, glows, blush)."""
        p = Path().ellipse(cx, cy, rx, ry)
        self.fill(p, self.radial(p, color, color & 0x00FFFFFF))

    def __del__(self) -> None:
        if _gp is not None:
            if getattr(self, "g", None):
                _gp.GdipDeleteGraphics(self.g)
            if getattr(self, "bitmap", None):
                _gp.GdipDisposeImage(self.bitmap)

    def to_pil(self):
        """Copy to a straight-alpha PIL image (tests / previews)."""
        from PIL import Image

        if not hasattr(self, "_buf"):
            raise ValueError("to_pil needs an owned buffer")
        self.flush()
        bgra = Image.frombuffer("RGBA", (self.w, self.h), bytes(self._buf), "raw", "BGRA", 0, 1)
        return Image.frombytes("RGBa", (self.w, self.h), bgra.tobytes()).convert("RGBA")


def tapered(cv: Canvas, pts: Sequence[tuple[float, float]], w0: float, w1: float) -> Path:
    """Closed outline of a stroke along pts whose width tapers from w0 to w1 (tails, plump arms)."""
    left, right = [], []
    n = len(pts)
    for i, (x, y) in enumerate(pts):
        a = pts[max(0, i - 1)]
        b = pts[min(n - 1, i + 1)]
        dx, dy = b[0] - a[0], b[1] - a[1]
        ln = math.hypot(dx, dy) or 1.0
        nx, ny = -dy / ln, dx / ln
        w = (w0 + (w1 - w0) * (i / max(1, n - 1))) / 2
        left.append((x + nx * w, y + ny * w))
        right.append((x - nx * w, y - ny * w))
    p = Path()
    p.move(*left[0])
    for q in left[1:]:
        p.line(*q)
    # round tip
    ex, ey = pts[-1]
    tip_r = w1 / 2
    dx, dy = pts[-1][0] - pts[-2][0], pts[-1][1] - pts[-2][1]
    ln = math.hypot(dx, dy) or 1.0
    ux, uy = dx / ln, dy / ln
    p.cubic(left[-1][0] + ux * tip_r * 1.3, left[-1][1] + uy * tip_r * 1.3,
            right[-1][0] + ux * tip_r * 1.3, right[-1][1] + uy * tip_r * 1.3, *right[-1])
    for q in reversed(right[:-1]):
        p.line(*q)
    sx, sy = pts[0]
    p.close()
    return p


def bezier_pts(p0, p1, p2, p3, n: int = 18) -> list[tuple[float, float]]:
    out = []
    for i in range(n + 1):
        t = i / n
        u = 1 - t
        out.append((u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0],
                    u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1]))
    return out
