"""Paints a CatSim frame with GDI+ (pet_gdip). Original ginger-and-white kitten, drawn procedurally."""

from __future__ import annotations

import math

from pet_gdip import Canvas, Path, argb, bezier_pts, tapered
import pet_sim as S

FUR_LIGHT = "#F8C287"
FUR = "#EE9E55"
FUR_DEEP = "#D7803A"
STRIPE = "#C86A27"
OUTLINE = "#A85C22"
WHITE = "#FFF9F2"
WHITE_SHADE = "#F1E2D2"
PINK = "#F5A3AE"
NOSE = "#E5848F"
INK = "#3A2A26"
IRIS_IN = "#E4F9B8"
IRIS_OUT = "#5DBA6E"
PUPIL = "#1C1A1D"
MOUTH = "#7C3240"
TONGUE = "#F28C9C"
MINT = "#4EDCA0"
MINT_HI = "#8AF3C9"
MINT_DEEP = "#1FAE78"
SLATE = "#2E3442"
SLATE_HI = "#3D4456"
KEYCAP = "#F4F6F9"
KEYSIDE = "#C7CED9"


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def round_poly(pts, r: float) -> Path:
    """Closed polygon with rounded corners (quadratic through each vertex)."""
    n = len(pts)
    path = Path()
    for i in range(n):
        p0, p1, p2 = pts[i - 1], pts[i], pts[(i + 1) % n]
        d0 = math.hypot(p1[0] - p0[0], p1[1] - p0[1]) or 1
        d2 = math.hypot(p2[0] - p1[0], p2[1] - p1[1]) or 1
        a = (p1[0] + (p0[0] - p1[0]) * min(0.5, r / d0), p1[1] + (p0[1] - p1[1]) * min(0.5, r / d0))
        b = (p1[0] + (p2[0] - p1[0]) * min(0.5, r / d2), p1[1] + (p2[1] - p1[1]) * min(0.5, r / d2))
        if i == 0:
            path.move(*a)
        else:
            path.line(*a)
        path.quad(p1[0], p1[1], *b)
    return path.close()


class CatPainter:
    def __init__(self, canvas: Canvas, mirror: bool = False) -> None:
        self.cv = canvas
        self.mirror = mirror
        self.k = canvas.w / S.W
        self._kb_cache: Canvas | None = None
        # keyboard bounds in design units (static layer cache)
        self._kb_rect = (S.KB_CX - S.KB_BOT_W / 2 - 22, S.KB_TOP - 14, S.KB_BOT_W + 44, S.KB_BOT - S.KB_TOP + 34)

    # ------------------------------------------------------------------ frame
    def paint(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        cv.clear()
        cv.save()
        cv.scale(self.k, self.k)
        if self.mirror:
            cv.translate(S.W, 0)
            cv.scale(-1, 1)
        cv.save()
        cv.translate(0, sim.rise * 175)
        cv.translate(S.CX, S.GROUND)
        cv.scale(1 + sim.squash, 1 - sim.squash)
        cv.translate(-S.CX, -S.GROUND)
        cv.soft(S.CX + 8, S.GROUND + 2, 86, 8, argb("#1A1410", 0.22 * (1 - sim.rise)))
        spine = self._spine(sim)
        self._tail(sim, now)
        self._feet()
        self._body(sim, spine)
        if sim.listen > 0.02:
            self._mic(sim, now)
        self._head(sim, now, spine)
        if sim.type > 0.02:
            self._keyboard(sim, now)
        self._arms(sim, spine)
        self._fx(sim, now)
        cv.restore()
        if sim.bubble > 0.01 or sim.sending >= 0:
            self._bubble(sim, now)
        cv.restore()
        cv.flush()

    # ------------------------------------------------------------------ rig
    def _spine(self, sim: S.CatSim):
        neck = (S.CX + sim.lean * 0.7, 146 + sim.hunch * 8 + sim.nod * 0.6)
        base = (S.CX, 280.0)
        breath = math.sin(sim.breath)

        def at(t: float) -> tuple[float, float]:
            bend = sim.lean * 0.6 * (1 - t) ** 2
            return (lerp(neck[0], base[0], t) + bend, lerp(neck[1] - breath * 1.2, base[1], t))
        return at

    def _body(self, sim: S.CatSim, spine) -> None:
        cv = self.cv
        slices = [(0.0, 30), (0.16, 36), (0.40, 45), (0.64, 53), (0.86, 57), (1.0, 52)]
        widen = (1 + 0.012 * math.sin(sim.breath)) * (1 + 0.07 * sim.puff)
        left, right = [], []
        for t, hw in slices:
            x, y = spine(t)
            hw *= widen if t > 0.3 else 1
            left.append((x - hw, y))
            right.append((x + hw, y))
        bx, by = spine(1.0)
        pts = left + [(bx - 30, by + 6), (bx + 30, by + 6)] + right[::-1]
        body = Path().smooth(pts, closed=True)
        top = spine(0.0)[1]
        cv.fill(body, cv.linear(0, top, 0, by, argb(FUR_LIGHT), argb(FUR_DEEP)))
        cv.save()
        cv.clip(body)
        # flank stripes
        for side in (-1, 1):
            for j, (t0, t1) in enumerate(((0.35, 0.55), (0.6, 0.8))):
                x0, y0 = spine(t0)
                x1, y1 = spine(t1)
                p = Path().move(x0 + side * 46, y0).quad(x0 + side * 30, (y0 + y1) / 2, x1 + side * 52, y1)
                cv.stroke(p, argb(STRIPE, 0.35), 5)
        # white bib with a fluffy, feathered edge
        cx, cy = spine(0.42)
        bib = Path().ellipse(cx, cy - 2, 32 + 3 * sim.puff, 54)
        cv.fill(bib, cv.radial(bib, argb(WHITE), argb(WHITE, 0.0)))
        cv.ellipse(cx, cy - 6, 20, 38, argb(WHITE, 0.92))
        cv.restore()
        cv.stroke(body, argb(OUTLINE, 0.35), 1.4)

    def _feet(self) -> None:
        cv = self.cv
        for fx, fy in ((S.CX - 38, 280), (S.CX + 36, 281)):
            cv.ellipse(fx, fy, 15, 8.5, argb(WHITE_SHADE))
            cv.ellipse(fx, fy - 1, 14, 7.5, argb(WHITE))

    def _tail(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        sway = math.sin(sim.tail_phase) * sim.tail_energy
        curl = math.sin(sim.tail_phase * 0.5 + 1.3) * 0.5
        p0 = (S.CX + 42, 272)
        p1 = (S.CX + 92, 282)
        p2 = (S.CX + 104 + sway * 8, 228 - sway * 6)
        p3 = (S.CX + 84 + sway * 18 + curl * 6, 192 + abs(sway) * 5)
        pts = bezier_pts(p0, p1, p2, p3, 20)
        path = tapered(cv, pts, 16, 10)
        cv.fill(path, cv.linear(0, 190, 0, 285, argb(FUR), argb(FUR_DEEP)))
        tip = tapered(cv, pts[14:], 11.2, 10)
        cv.fill(tip, argb(STRIPE, 0.75))
        for i in (6, 10):
            x, y = pts[i]
            cv.ellipse(x, y, 6.5, 6.5, argb(STRIPE, 0.28))
        cv.stroke(path, argb(OUTLINE, 0.3), 1.2)

    def _head(self, sim: S.CatSim, now: float, spine) -> None:
        cv = self.cv
        hx = S.CX + sim.lean * 1.15
        hy = S.HEAD_Y + sim.hunch * 9 + sim.nod
        cv.save()
        cv.translate(hx, hy)
        cv.rotate(sim.head_tilt)
        s = 1 + 0.035 * sim.puff
        cv.scale(s, s)
        for side in (-1, 1):
            self._ear(sim, side)
        pts = [(0, -42), (26, -40), (44, -27), (51, -7), (56, 9), (46, 21), (29, 31), (0, 35),
               (-29, 31), (-46, 21), (-56, 9), (-51, -7), (-44, -27), (-26, -40)]
        head = Path().smooth(pts, closed=True)
        cv.fill(head, cv.linear(0, -42, 0, 36, argb(FUR_LIGHT), argb(FUR)))
        sheen = Path().ellipse(-14, -22, 26, 14)
        cv.fill(sheen, cv.radial(sheen, argb("#FFFFFF", 0.35), argb("#FFFFFF", 0.0)))
        cv.save()
        cv.clip(head)
        for x0, x1 in ((-9, -6), (0, 0), (9, 6)):
            cv.stroke(Path().move(x0, -41).quad(x0 * 1.1, -33, x1, -25), argb(STRIPE, 0.55), 3.2)
        for side in (-1, 1):
            cv.stroke(Path().move(side * 50, -8).quad(side * 42, -4, side * 37, -9), argb(STRIPE, 0.4), 3)
        # white blaze + muzzle
        blaze = Path().move(-7, 8).quad(-3, -6, 0, -14).quad(3, -6, 7, 8).close()
        cv.fill(blaze, argb(WHITE, 0.95))
        for mx in (-11, 11):
            m = Path().ellipse(mx, 15, 15.5, 12)
            cv.fill(m, cv.linear(0, 3, 0, 27, argb(WHITE), argb(WHITE_SHADE)))
        cv.ellipse(0, 25, 13, 9, argb(WHITE))
        cv.restore()
        cv.stroke(head, argb(OUTLINE, 0.35), 1.3)
        for side in (-1, 1):
            cv.soft(side * 32, 14, 9, 5.5, argb(PINK, 0.5))
        for side in (-1, 1):
            self._eye(sim, side * 19, -4)
        self._mouth(sim)
        self._whiskers(sim, now)
        cv.restore()

    def _ear(self, sim: S.CatSim, side: int) -> None:
        cv = self.cv
        perk = sim.ear_perk
        tw = sim.ear_twitch * (0.22 if side < 0 else -0.05)
        cv.save()
        cv.translate(side * 28, -30)
        cv.rotate(side * (0.08 * perk) + tw * side)
        outer = (side * 16, 18)
        inner = (side * -16, -6)
        tip = (side * (12 + 3 * perk), -38 - 5 * perk)
        ear = Path().move(*outer).quad(side * 22, -12, *tip).quad(side * -2, -18, *inner).close()
        cv.fill(ear, cv.linear(0, -40, 0, 18, argb(FUR_DEEP), argb(FUR)))
        cv.stroke(ear, argb(OUTLINE, 0.3), 1.2)
        inn = Path().move(side * 9, 10).quad(side * 14, -12, tip[0] * 0.8, tip[1] * 0.8).quad(side * 0, -12, side * -8, -2).close()
        cv.fill(inn, cv.linear(0, -30, 0, 10, argb("#F9C9CF"), argb(PINK)))
        cv.restore()

    def _eye(self, sim: S.CatSim, ex: float, ey: float) -> None:
        cv = self.cv
        if sim.happy > 0.5:
            cv.stroke(Path().move(ex - 9, ey + 3).quad(ex, ey - 7, ex + 9, ey + 3), argb(INK), 2.6)
            return
        rx = 11.5 * (1 + 0.1 * sim.surprise)
        ry = 12.8 * (1 + 0.14 * sim.surprise)
        eye = Path().ellipse(ex, ey, rx, ry)
        cv.fill(eye, cv.radial(eye, argb(IRIS_IN), argb(IRIS_OUT), ex, ey - 2))
        cv.save()
        cv.clip(eye)
        px = ex + sim.look_x * 3.2
        py = ey + sim.look_y * 2.6
        prx = 3.4 + 3.6 * sim.pupil
        pry = 7.5 + 3.5 * sim.pupil
        cv.ellipse(px, py, prx, pry, argb(PUPIL))
        cv.ellipse(px - 3.4, py - 4.6, 3.1, 3.1, argb("#FFFFFF"))
        cv.ellipse(px + 3.2, py + 4.0, 1.5, 1.5, argb("#FFFFFF", 0.9))
        lid = sim.lid
        if lid > 0.02:
            ly = ey - ry + 2 * ry * lid
            cv.fill(Path().poly([(ex - rx - 2, ey - ry - 2), (ex + rx + 2, ey - ry - 2), (ex + rx + 2, ly), (ex - rx - 2, ly)]),
                    argb(FUR))
        cv.restore()
        cv.stroke(eye, argb(INK, 0.85), 1.5)
        if sim.lid > 0.02:
            ly = ey - ry + 2 * ry * sim.lid
            cv.stroke(Path().move(ex - rx * 0.95, ly).quad(ex, ly + 1.8, ex + rx * 0.95, ly), argb(INK), 1.8)

    def _mouth(self, sim: S.CatSim) -> None:
        cv = self.cv
        m = sim.mouth
        if m > 0.04:
            oy = 16 + 3.5 * m
            mouth = Path().ellipse(0, oy, 3.6 + 3.4 * m, 2 + 6.5 * m)
            cv.fill(mouth, argb(MOUTH))
            cv.save()
            cv.clip(mouth)
            cv.ellipse(0, oy + 3.5 + 4 * m, 4 + 2.5 * m, 3 + 3 * m, argb(TONGUE))
            cv.restore()
        nose = Path().move(-4.6, 4.6).quad(0, 3.2, 4.6, 4.6).quad(3, 8.6, 0, 10).quad(-3, 8.6, -4.6, 4.6).close()
        cv.fill(nose, argb(NOSE))
        cv.ellipse(-1.3, 5.6, 1.4, 0.9, argb("#FFFFFF", 0.6))
        lip = Path().move(0, 10).line(0, 12.5)
        cv.stroke(lip, argb(INK, 0.9), 1.4)
        for side in (-1, 1):
            cv.stroke(Path().move(0, 12.5).quad(side * 3.5, 17, side * 7.5, 13.5), argb(INK, 0.9), 1.5)

    def _whiskers(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        for side in (-1, 1):
            for i, (y0, y1) in enumerate(((12, 6), (16, 17), (20, 28))):
                vib = math.sin(now * 42 + i * 1.7 + side) * sim.whisker * 1.8
                x0, x1 = side * 22, side * (56 + i * 2)
                p = Path().move(x0, y0).quad((x0 + x1) / 2, (y0 + y1) / 2 - 3 + vib * 0.5, x1, y1 + vib)
                cv.stroke(p, argb("#6B4A35", 0.18), 2.0)
                cv.stroke(p, argb("#FFFDF8", 0.95), 1.1)

    def _arms(self, sim: S.CatSim, spine) -> None:
        cv = self.cv
        sx, sy = spine(0.24)
        for i, paw in enumerate(sim.paws):
            side = -1 if i == 0 else 1
            shoulder = (sx + side * 26, sy + 6)
            ghosts = paw.trail[1:3] if paw.speed > 260 else []
            for gi, (gx, gy) in enumerate(ghosts):
                cv.save()
                cv.alpha = 0.22 / (gi + 1)
                self._arm(shoulder, (gx, gy), side)
                cv.restore()
            self._arm(shoulder, (paw.x, paw.y), side)

    def _arm(self, shoulder, paw, side: int) -> None:
        cv = self.cv
        sx, sy = shoulder
        px, py = paw
        mx = (sx + px) / 2 + side * 5
        my = (sy + py) / 2
        pts = bezier_pts((sx, sy), (mx, my - 4), (mx, my + 4), (px, py - 2), 12)
        arm = tapered(cv, pts, 19, 14)
        cv.fill(arm, cv.linear(0, sy, 0, py, argb(FUR), argb(FUR_LIGHT)))
        # white sock on the lower third
        sock = tapered(cv, pts[8:], 15.5, 14.2)
        cv.fill(sock, argb(WHITE))
        cv.stroke(arm, argb(OUTLINE, 0.28), 1.1)
        paw_p = Path().ellipse(px, py, 10.5, 8)
        cv.fill(paw_p, cv.linear(0, py - 8, 0, py + 8, argb(WHITE), argb(WHITE_SHADE)))
        cv.stroke(paw_p, argb(OUTLINE, 0.22), 1.0)
        for dx in (-3.6, 0, 3.6):
            cv.stroke(Path().move(px + dx - 1.6, py + 2.5).quad(px + dx, py + 5, px + dx + 1.6, py + 2.5),
                      argb(WHITE_SHADE), 1.2)

    # ------------------------------------------------------------------ props
    def _mic(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        cv.save()
        cv.alpha = min(1.0, sim.listen * 1.2)
        x, y = S.MIC_X, S.MIC_Y
        g = sim.mic_glow
        if g > 0.02:
            cv.soft(x, y, 26 + 26 * g, 26 + 26 * g, argb(MINT, 0.45 * g))
        cv.ellipse(x, S.GROUND - 1, 17, 4.5, argb(SLATE))
        cv.stroke(Path().move(x, S.GROUND - 3).line(x, y + 22), argb(SLATE), 4.2)
        cv.stroke(Path().move(x - 9, y + 12).quad(x, y + 26, x + 9, y + 12), argb(SLATE_HI), 3)
        cap = Path().rrect(x - 11, y - 17, 22, 32, 11)
        cv.fill(cap, cv.linear(x - 11, 0, x + 11, 0, argb(MINT_HI), argb(MINT_DEEP)))
        cv.save()
        cv.clip(cap)
        for gy in range(-13, 12, 4):
            cv.stroke(Path().move(x - 12, y + gy).line(x + 12, y + gy), argb(MINT_DEEP, 0.45), 1.1)
        cv.restore()
        cv.fill(Path().rrect(x - 12, y + 7, 24, 6, 3), argb(SLATE_HI))
        cv.ellipse(x - 4, y - 9, 3.2, 5, argb("#FFFFFF", 0.55))
        for r0 in sim.ripples:
            u = (now - r0) / 0.9
            r = 16 + 46 * u
            cv.stroke(Path().ellipse(x, y - 2, r, r), argb(MINT, 0.55 * (1 - u)), 2.2)
        cv.restore()

    def _keyboard(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        alpha = min(1.0, sim.type * 1.2)
        if alpha >= 0.995:
            # Static case + caps come from a cached layer; only pressed keys are drawn live.
            if self._kb_cache is None:
                x0, y0, w, h = self._kb_rect
                cache = Canvas(int(w * self.k) + 2, int(h * self.k) + 2)
                cache.scale(self.k, self.k)
                cache.translate(-x0, -y0)
                self._draw_keyboard(cache, sim, now, static=True)
                self._kb_cache = cache
            x0, y0, w, h = self._kb_rect
            c = self._kb_cache
            cv.draw_canvas(c, x0, y0, c.w / self.k, c.h / self.k)
            self._draw_keyboard(cv, sim, now, static=False, only_pressed=True)
            return
        cv.save()
        cv.alpha = alpha
        self._draw_keyboard(cv, sim, now, static=False)
        cv.restore()

    def _draw_keyboard(self, cv: Canvas, sim: S.CatSim, now: float, static: bool, only_pressed: bool = False) -> None:
        tl = S.deck_point(0, 0)
        tr = S.deck_point(1, 0)
        br = S.deck_point(1, 1)
        bl = S.deck_point(0, 1)
        m = 8
        corners = [(tl[0] - m, tl[1] - m * 0.7), (tr[0] + m, tr[1] - m * 0.7),
                   (br[0] + m * 1.3, br[1] + m * 0.6), (bl[0] - m * 1.3, bl[1] + m * 0.6)]
        if not only_pressed:
            case = round_poly(corners, 7)
            cv.soft(S.KB_CX, S.KB_BOT + 9, 100, 7, argb("#0F1218", 0.30))
            lip = round_poly([corners[3], corners[2], (corners[2][0] - 2, corners[2][1] + 6),
                              (corners[3][0] + 2, corners[3][1] + 6)], 3)
            cv.fill(lip, argb("#1B1F28"))
            cv.fill(case, cv.linear(0, tl[1] - m, 0, bl[1] + m, argb(SLATE_HI), argb(SLATE)))
            cv.stroke(case, argb("#11141A", 0.6), 1.0)
        for i, k in enumerate(S.KEYS):
            pressed = (i in sim.pressed) and not static
            if only_pressed and not pressed:
                continue
            pu = 1 - min(1.0, (now - sim.pressed[i]) / 0.25) if pressed else 0.0
            dy = 1.6 * pu
            q = [S.deck_point(k["u0"], k["v0"]), S.deck_point(k["u1"], k["v0"]),
                 S.deck_point(k["u1"], k["v1"]), S.deck_point(k["u0"], k["v1"])]
            side = Path().poly([(x, y + 2.4) for x, y in q])
            cv.fill(side, argb(KEYSIDE))
            top = Path().poly([(x, y + dy) for x, y in q])
            col = MINT if k["accent"] else KEYCAP
            if pu > 0:
                col = MINT
            cv.fill(top, argb(col))
            if pu > 0:
                cx_ = sum(x for x, _ in q) / 4
                cy_ = sum(y for _, y in q) / 4
                cv.soft(cx_, cy_, 16, 10, argb(MINT_HI, 0.55 * pu))

    def _fx(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        for p in sim.particles:
            u = (now - p["born"]) / p["life"]
            a = max(0.0, 1 - u)
            if p["kind"] == "spark":
                cv.ellipse(p["x"], p["y"], p["size"], p["size"], argb(MINT, a))
            else:
                self._star(p["x"], p["y"], p["size"] * (1 + u * 0.5), argb("#FFD66B", a))

    def _star(self, x: float, y: float, r: float, color: int) -> None:
        pts = []
        for i in range(8):
            ang = i * math.pi / 4 - math.pi / 2
            rr = r if i % 2 == 0 else r * 0.38
            pts.append((x + math.cos(ang) * rr, y + math.sin(ang) * rr))
        self.cv.fill(Path().poly(pts), color)

    # ------------------------------------------------------------------ bubble
    def _bubble(self, sim: S.CatSim, now: float) -> None:
        cv = self.cv
        sp = sim.send_progress(now)
        open_ = S.back_out(min(1.0, sim.bubble)) if sp < 0 else 1.0
        h = sim.bubble_height()
        bx, by, bw = S.BUBBLE_X, S.BUBBLE_Y, S.BUBBLE_W
        ax, ay = bx + bw - 20, by + h + 10  # tail tip, the scale anchor
        cv.save()
        if sp >= 0:
            e = S.ease_out(max(0.0, (sp - 0.32) / 0.68))
            cv.alpha = 1 - e
            cv.translate(-46 * e, -34 * e)
            sc = 1 - 0.55 * e
        else:
            cv.alpha = min(1.0, sim.bubble * 1.4)
            sc = max(0.05, open_)
        cv.translate(ax, ay)
        cv.scale(sc, sc)
        cv.translate(-ax, -ay)
        cv.soft(bx + bw / 2, by + h + 6, bw * 0.48, 7, argb("#101420", 0.18))
        body = Path().rrect(bx, by, bw, h, 14)
        tail = Path().move(bx + bw - 34, by + h - 2).quad(bx + bw - 22, by + h + 4, ax + 10, ay + 6) \
            .quad(bx + bw - 16, by + h + 2, bx + bw - 14, by + h - 2).close()
        cv.fill(tail, argb("#FFFFFF", 0.97))
        cv.fill(body, cv.linear(0, by, 0, by + h, argb("#FFFFFF", 0.98), argb("#F3F6FA", 0.98)))
        cv.stroke(body, argb("#D9DFE8"), 1.0)
        cv.save()
        cv.clip(Path().rrect(bx + 4, by + 4, bw - 8, h - 8, 10))
        tones = ("#3C4150", "#5B6170", "#7B8191")
        for wd in sim.words:
            x, y, s = sim.word_pos(wd, now)
            if now - wd.born < 0.42:
                continue  # in flight: drawn outside the clip below
            row = wd.line - sim.scroll
            fade = max(0.0, min(1.0, row + 1.0))
            fresh = max(0.0, 1 - (now - wd.born - 0.42) / 0.5)
            col = argb(MINT_DEEP, fade) if fresh > 0.05 else argb(tones[wd.tone], 0.88 * fade)
            w = wd.w * s
            cv.fill(Path().rrect(x - w / 2, y - S.WORD_H / 2 * s, w, S.WORD_H * s, S.WORD_H / 2 * s), col)
        if sim.thinking > 0.05:
            tx = bx + S.BUBBLE_PAD + sim.line_x + 4 if sim.line_x < bw - 50 else bx + S.BUBBLE_PAD + 4
            ty = by + S.BUBBLE_PAD + (sim.line - sim.scroll) * S.LINE_H + S.WORD_H / 2
            for i in range(3):
                b = 0.5 + 0.5 * math.sin(now * 7 - i * 0.9)
                cv.ellipse(tx + i * 8, ty - b * 2, 2.4, 2.4, argb("#8A90A0", sim.thinking * (0.45 + 0.55 * b)))
        cv.restore()
        if sp >= 0:
            pu = S.back_out(min(1.0, sp / 0.3))
            cx_, cy_ = bx + bw - 6, by + 4
            cv.ellipse(cx_, cy_, 10 * pu, 10 * pu, argb("#22C383"))
            if pu > 0.4:
                cv.stroke(Path().move(cx_ - 4.5, cy_).line(cx_ - 1.2, cy_ + 3.4).line(cx_ + 4.8, cy_ - 3.6), argb("#FFFFFF"), 2.2)
        cv.restore()
        # words still flying from the mic (not clipped by the bubble)
        for wd in sim.words:
            if now - wd.born >= 0.42 or sp >= 0:
                continue
            x, y, s = sim.word_pos(wd, now)
            w = wd.w * s
            cv.soft(x, y, w * 0.75, S.WORD_H * 1.4 * s, argb(MINT, 0.35))
            cv.fill(Path().rrect(x - w / 2, y - S.WORD_H / 2 * s, w, S.WORD_H * s, S.WORD_H / 2 * s), argb(MINT))
