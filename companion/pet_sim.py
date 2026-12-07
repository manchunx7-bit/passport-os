"""Physics / behaviour simulation for the desktop kitten (pure Python, no OS calls).

Design space is a W x H logical canvas laid out for the bottom-right corner (the
painter mirrors it for the left corner). Everything is continuous: springs for the
paws, eased scalars for posture, particles for effects - like a hand-animated 2D rig.

Voice is the star: while you talk a speech bubble opens next to the kitten, every
syllable shoots a "word" capsule out of the microphone into the bubble where the
capsules line up like text; pauses show a thinking "..."; when you finish the bubble
gets a check mark and flies off like a sent message. The kitten lip-syncs to the
level, perks its ears, nods on syllables and puffs up when you get loud.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
import random
from typing import Any

W, H = 340.0, 300.0
CX, GROUND = 236.0, 284.0
HEAD_Y = 128.0
MIC_X, MIC_Y = 186.0, 206.0          # mic capsule centre (listen mode)
KB_CX, KB_TOP, KB_BOT = 236.0, 240.0, 280.0
KB_TOP_W, KB_BOT_W = 150.0, 190.0
BUBBLE_X, BUBBLE_Y, BUBBLE_W = 12.0, 14.0, 160.0
LINE_H, WORD_H, WORD_GAP, BUBBLE_PAD = 15.0, 7.0, 5.0, 12.0
MAX_LINES = 3


def approach(cur: float, target: float, rate: float, dt: float) -> float:
    """Exponential ease toward target; rate in 1/s."""
    return target + (cur - target) * math.exp(-rate * dt)


def ease_out(u: float) -> float:
    u = max(0.0, min(1.0, u))
    return 1 - (1 - u) ** 3


def back_out(u: float) -> float:
    u = max(0.0, min(1.0, u))
    c = 1.70158
    return 1 + (c + 1) * (u - 1) ** 3 + c * (u - 1) ** 2


@dataclass
class Spring2:
    x: float
    y: float
    vx: float = 0.0
    vy: float = 0.0
    tx: float = 0.0
    ty: float = 0.0
    trail: list = field(default_factory=list)

    def step(self, dt: float, k: float = 520.0, zeta: float = 0.62) -> None:
        c = 2 * math.sqrt(k) * zeta
        ax = k * (self.tx - self.x) - c * self.vx
        ay = k * (self.ty - self.y) - c * self.vy
        self.vx += ax * dt
        self.vy += ay * dt
        self.x += self.vx * dt
        self.y += self.vy * dt
        self.trail.insert(0, (self.x, self.y))
        del self.trail[4:]

    @property
    def speed(self) -> float:
        return math.hypot(self.vx, self.vy)


def key_layout() -> list[dict[str, Any]]:
    """Key cells on the keyboard deck: (u0, v0, u1, v1) in 0..1 deck coordinates."""
    rows = [(10, 0.08, 0.30), (10, 0.34, 0.56), (9, 0.60, 0.82)]
    keys = []
    for r, (n, v0, v1) in enumerate(rows):
        m = 0.05 + r * 0.02
        w = (1 - 2 * m) / n
        for i in range(n):
            keys.append({"u0": m + i * w + w * 0.09, "u1": m + (i + 1) * w - w * 0.09, "v0": v0, "v1": v1,
                         "row": r, "accent": (r == 0 and i == n - 1) or (r == 1 and i == n - 1)})
    keys.append({"u0": 0.30, "u1": 0.70, "v0": 0.86, "v1": 0.97, "row": 3, "accent": False})  # space
    return keys


KEYS = key_layout()


def deck_point(u: float, v: float) -> tuple[float, float]:
    y = KB_TOP + (KB_BOT - KB_TOP) * v
    half = (KB_TOP_W + (KB_BOT_W - KB_TOP_W) * v) / 2
    return KB_CX - half + 2 * half * u, y


def key_center(i: int) -> tuple[float, float]:
    k = KEYS[i]
    return deck_point((k["u0"] + k["u1"]) / 2, (k["v0"] + k["v1"]) / 2)


@dataclass
class Word:
    w: float
    line: int
    x: float
    born: float
    tone: int
    sx: float = MIC_X
    sy: float = MIC_Y - 12


class CatSim:
    """Holds the whole animated state. Call update() every frame; painter reads attributes."""

    ENTER_S = 0.55
    BYE_S = 1.25
    SEND_S = 1.0

    def __init__(self, seed: int | None = None) -> None:
        self.rng = random.Random(seed)
        self.t = 0.0
        self.phase = "hidden"   # hidden | enter | active | bye
        self.mode = "idle"      # listen | type | idle
        self.phase_t = 0.0
        # posture (continuous)
        self.rise = 1.0         # 1 = fully below the screen edge, 0 = sitting
        self.squash = 0.0
        self.listen = 0.0       # 0..1 blend of the listening pose
        self.type = 0.0         # 0..1 blend of the typing pose
        self.lean = 0.0
        self.hunch = 0.0
        self.head_tilt = 0.0
        self.nod = 0.0
        self.nod_v = 0.0
        self.breath = 0.0
        self.mouth = 0.0
        self.ear_perk = 0.0
        self.ear_twitch = 0.0
        self.pupil = 0.6
        self.look_x = 0.0
        self.look_y = 0.0
        self.lid = 0.0          # 0 open .. 1 closed
        self.happy = 0.0        # happy squint
        self.surprise = 0.0
        self.puff = 0.0
        self.whisker = 0.0
        self.tail_phase = 0.0
        self.tail_energy = 0.3
        self.wave = 0.0         # bye wave blend
        # voice
        self.level = 0.0
        self.slow_level = 0.0
        self.loud_t = 0.0
        self.quiet_t = 0.0
        self.last_onset = -9.0
        self.last_word = -9.0
        self.mic_glow = 0.0
        self.ripples: list[float] = []
        # typing
        self.key_times: list[float] = []
        self.energy = 0.0
        self.pressed: dict[int, float] = {}
        self.paw_turn = 0
        self.last_key_paw = -1
        self.last_key_t = -9.0
        # paws: [left, right]
        self.paws = [Spring2(CX - 22, GROUND - 6), Spring2(CX + 22, GROUND - 6)]
        # bubble
        self.words: list[Word] = []
        self.line = 0
        self.line_x = 0.0
        self.scroll = 0.0
        self.scroll_target = 0.0
        self.bubble = 0.0       # open amount
        self.sending = -1.0     # send animation start time (or -1)
        self.thinking = 0.0
        # fx
        self.particles: list[dict[str, Any]] = []
        self._next_blink = 1.5
        self._blink_t = -9.0
        self._next_twitch = 3.0
        self._next_idle = 6.0

    # ------------------------------------------------------------------ inputs
    def key(self, now: float) -> None:
        self.key_times.append(now)
        self.key_times = [t for t in self.key_times if now - t < 2.0]
        if self.mode != "type" or self.phase not in ("enter", "active"):
            return
        paw = self.paw_turn
        self.paw_turn ^= 1
        half = [i for i, k in enumerate(KEYS) if k["row"] < 3 and ((key_center(i)[0] < KB_CX) == (paw == 0))]
        if self.rng.random() < 0.12:
            half = [len(KEYS) - 1]  # space bar now and then
        idx = self.rng.choice(half)
        self.pressed[idx] = now
        self.last_key_paw = paw
        self.last_key_t = now
        kx, ky = key_center(idx)
        self.paws[paw].tx, self.paws[paw].ty = kx, ky - 3
        self.paws[paw].vy += 140  # strike
        for _ in range(3):
            a = self.rng.uniform(-2.6, -0.5)
            sp = self.rng.uniform(35, 70)
            self.particles.append({"kind": "spark", "x": kx, "y": ky - 4, "vx": math.cos(a) * sp, "vy": math.sin(a) * sp,
                                   "born": now, "life": 0.35, "size": self.rng.uniform(1.6, 2.6)})

    # ------------------------------------------------------------------ helpers
    def _spawn_word(self, now: float) -> None:
        width = self.rng.choice([14, 18, 22, 26, 30, 34])
        inner = BUBBLE_W - 2 * BUBBLE_PAD
        if self.line_x + width > inner and self.line_x > 0:
            self.line += 1
            self.line_x = 0.0
        if self.line >= MAX_LINES + int(self.scroll_target):
            self.scroll_target += 1
        self.words.append(Word(width, self.line, self.line_x, now, self.rng.randrange(3)))
        self.line_x += width + WORD_GAP
        self.last_word = now

    def word_pos(self, wd: Word, now: float) -> tuple[float, float, float]:
        """Current (x, y, scale) of a word capsule; flies along an arc from the mic into its slot."""
        tx = BUBBLE_X + BUBBLE_PAD + wd.x + wd.w / 2
        ty = BUBBLE_Y + BUBBLE_PAD + (wd.line - self.scroll) * LINE_H + WORD_H / 2
        u = (now - wd.born) / 0.42
        if u >= 1:
            pop = back_out(min(1.0, (now - wd.born - 0.42) / 0.18 + 0.75)) if now - wd.born < 0.6 else 1.0
            return tx, ty, pop
        e = ease_out(u)
        cx_, cy_ = (wd.sx + tx) / 2, min(wd.sy, ty) - 46
        x = (1 - e) ** 2 * wd.sx + 2 * (1 - e) * e * cx_ + e * e * tx
        y = (1 - e) ** 2 * wd.sy + 2 * (1 - e) * e * cy_ + e * e * ty
        return x, y, 0.45 + 0.55 * e

    def bubble_height(self) -> float:
        lines = min(MAX_LINES, max(1, self.line + 1 - int(self.scroll_target)))
        return BUBBLE_PAD * 2 + lines * LINE_H - (LINE_H - WORD_H)

    # ------------------------------------------------------------------ main update
    def update(self, now: float, dt: float, phase: str, mode: str, phase_t: float, voice_level: float) -> None:
        dt = max(1e-3, min(0.05, dt))
        prev_mode = self.mode
        self.t = now
        self.phase, self.phase_t = phase, phase_t
        if mode in ("listen", "type", "idle"):
            self.mode = mode
        if prev_mode == "listen" and self.mode != "listen" and self.words and self.sending < 0:
            self.sending = now
        if phase == "hidden":
            self._reset_hidden()
            return

        # entrance / exit
        if phase == "enter":
            u = (now - phase_t) / self.ENTER_S
            self.rise = 1 - back_out(u)
            self.squash = max(0.0, math.sin(min(1.0, u) * math.pi)) * 0.10
        elif phase == "bye":
            u = (now - phase_t) / self.BYE_S
            self.wave = approach(self.wave, 1.0 if u < 0.7 else 0.0, 10, dt)
            self.rise = 0.0 if u < 0.68 else ease_out((u - 0.68) / 0.32) * 1.05
            self.happy = approach(self.happy, 1.0, 12, dt)
        else:
            self.rise = approach(self.rise, 0.0, 14, dt)
            self.squash = approach(self.squash, 0.0, 10, dt)
            self.wave = approach(self.wave, 0.0, 10, dt)
            self.happy = approach(self.happy, 0.0, 6, dt)

        listen_t = 1.0 if self.mode == "listen" and phase != "bye" else 0.0
        type_t = 1.0 if self.mode == "type" or (phase == "bye" and prev_mode == "type") else 0.0
        if phase == "bye" and self.type > 0.5:
            type_t = 1.0
        self.listen = approach(self.listen, listen_t, 9, dt)
        self.type = approach(self.type, type_t, 9, dt)

        self._voice(now, dt, voice_level if self.mode == "listen" else 0.0)
        self._typing(now, dt)
        self._face(now, dt)
        self._paws(now, dt)
        self._bubble(now, dt)
        self._fx(now, dt)
        self.breath += dt * 2 * math.pi / 2.6
        tail_speed = 2 * math.pi / (2.4 - 1.1 * max(self.energy / 8, self.level))
        self.tail_phase += dt * tail_speed
        self.tail_energy = approach(self.tail_energy, 0.25 + 0.75 * max(min(1, self.energy / 6), self.level), 4, dt)

    def _reset_hidden(self) -> None:
        self.rise = 1.0
        self.listen = self.type = self.wave = 0.0
        self.words.clear()
        self.line = 0
        self.line_x = 0.0
        self.scroll = self.scroll_target = 0.0
        self.bubble = 0.0
        self.sending = -1.0
        self.particles.clear()
        self.pressed.clear()
        self.ripples.clear()
        for i, p in enumerate(self.paws):
            p.x, p.y = CX + (-22 if i == 0 else 22), GROUND - 6
            p.vx = p.vy = 0
            p.trail.clear()

    def _voice(self, now: float, dt: float, level: float) -> None:
        self.level = approach(self.level, level, 30 if level > self.level else 14, dt)
        self.slow_level = approach(self.slow_level, self.level, 3.0, dt)
        talking = self.level > 0.14
        if self.mode == "listen" and self.phase != "bye":
            onset = (self.level - self.slow_level > 0.10 and self.level > 0.2 and now - self.last_onset > 0.17)
            if onset:
                self.last_onset = now
                self.nod_v += 46
                self.ripples.append(now)
                self.ear_twitch = 1.0
            if (onset or (talking and now - self.last_word > 0.46)) and now - self.last_word > 0.12:
                self._spawn_word(now)
            self.quiet_t = 0.0 if talking else self.quiet_t + dt
        else:
            self.quiet_t = 0.0
        self.loud_t = self.loud_t + dt if self.level > 0.82 else 0.0
        self.surprise = approach(self.surprise, 1.0 if self.loud_t > 0.25 else 0.0, 10 if self.loud_t > 0.25 else 3, dt)
        self.puff = approach(self.puff, self.surprise, 8, dt)
        self.mouth = approach(self.mouth, max(0.0, (self.level - 0.06) / 0.94), 28, dt)
        self.mic_glow = approach(self.mic_glow, self.level * self.listen, 18, dt)
        self.whisker = self.level
        self.ripples = [r for r in self.ripples if now - r < 0.9]

    def _typing(self, now: float, dt: float) -> None:
        rate = sum(1 for t in self.key_times if now - t < 1.0)
        self.energy = approach(self.energy, rate, 6, dt)
        self.hunch = approach(self.hunch, min(1.0, self.energy / 6) * self.type, 5, dt)
        for k, t in list(self.pressed.items()):
            if now - t > 0.25:
                del self.pressed[k]

    def _face(self, now: float, dt: float) -> None:
        # nod spring (syllables / key strikes)
        self.nod_v += (-160 * self.nod - 14 * self.nod_v) * dt
        self.nod += self.nod_v * dt
        target_lean = -9 * self.listen + 4 * self.type * self.hunch
        self.lean = approach(self.lean, target_lean, 5, dt)
        self.head_tilt = approach(self.head_tilt, -0.10 * self.listen + 0.05 * math.sin(now * 0.7) * (1 - self.listen), 4, dt)
        self.ear_perk = approach(self.ear_perk, max(self.listen * (0.35 + 0.65 * self.level), self.surprise), 8, dt)
        self.ear_twitch = approach(self.ear_twitch, 0.0, 9, dt)
        self.pupil = approach(self.pupil, 0.55 + 0.35 * self.level - 0.3 * self.surprise, 6, dt)
        lx = -0.6 * self.listen
        ly = 0.8 * self.type - 0.2 * self.listen
        if self.mode == "type" and self.pressed:
            idx = max(self.pressed, key=self.pressed.get)
            kx, _ = key_center(idx)
            lx = max(-1.0, min(1.0, (kx - KB_CX) / 60))
        self.look_x = approach(self.look_x, lx, 8, dt)
        self.look_y = approach(self.look_y, ly, 8, dt)
        # blinking + idle ear flicks
        if now >= self._next_blink:
            self._blink_t = now
            self._next_blink = now + self.rng.uniform(2.4, 5.5)
        bt = now - self._blink_t
        blink = math.sin(min(1.0, bt / 0.16) * math.pi) if bt < 0.16 else 0.0
        self.lid = max(blink, self.happy * 0.0)
        if now >= self._next_twitch:
            self.ear_twitch = 1.0
            self._next_twitch = now + self.rng.uniform(3.5, 8.0)

    def _paws(self, now: float, dt: float) -> None:
        left, right = self.paws
        # rest on the floor (idle) / on the mic stand + floor (listen) / hover over keys (type)
        rest_l = (CX - 22, GROUND - 6)
        rest_r = (CX + 22, GROUND - 6)
        mic_l = (MIC_X + 14, MIC_Y + 34)
        beat = math.sin(now * 9) * 2.5 * self.level
        mic_r = (CX + 24, GROUND - 8 - beat)
        home_l = key_center(12)
        home_r = key_center(17)
        targets = []
        for i, (rest, mic, home) in enumerate(((rest_l, mic_l, home_l), (rest_r, mic_r, home_r))):
            hx, hy = home
            hover = (hx, hy - 10 - (5 if self.last_key_paw == (1 - i) and now - self.last_key_t < 0.12 else 0))
            pressing = self.last_key_paw == i and now - self.last_key_t < 0.09
            tx = rest[0] * (1 - self.listen - self.type) + mic[0] * self.listen + hover[0] * self.type
            ty = rest[1] * (1 - self.listen - self.type) + mic[1] * self.listen + hover[1] * self.type
            if pressing and self.mode == "type":
                p = self.paws[i]
                tx, ty = p.tx, p.ty
            targets.append((tx, ty))
        if self.wave > 0.02:
            wx = CX + 62
            wy = HEAD_Y + 8 + math.sin(now * 13) * 9
            targets[1] = (targets[1][0] + (wx - targets[1][0]) * self.wave, targets[1][1] + (wy - targets[1][1]) * self.wave)
        for p, (tx, ty) in zip(self.paws, targets):
            p.tx, p.ty = tx, ty
            p.step(dt, k=640 if self.mode == "type" else 300, zeta=0.55)

    def _bubble(self, now: float, dt: float) -> None:
        want = 1.0 if (self.mode == "listen" and self.phase != "bye" and self.listen > 0.3) or self.sending >= 0 else 0.0
        self.bubble = approach(self.bubble, want, 12 if want else 8, dt)
        self.scroll = approach(self.scroll, self.scroll_target, 10, dt)
        self.thinking = approach(self.thinking, 1.0 if (self.quiet_t > 0.7 and self.mode == "listen") else 0.0, 8, dt)
        if self.sending >= 0 and now - self.sending > self.SEND_S:
            for _ in range(6):
                a = self.rng.uniform(0, 2 * math.pi)
                self.particles.append({"kind": "star", "x": BUBBLE_X + 30, "y": BUBBLE_Y + 8,
                                       "vx": math.cos(a) * 40, "vy": math.sin(a) * 40 - 20,
                                       "born": now, "life": 0.6, "size": self.rng.uniform(2.5, 4.0)})
            self.words.clear()
            self.line = 0
            self.line_x = 0.0
            self.scroll = self.scroll_target = 0.0
            self.sending = -1.0
            self.bubble = 0.0 if self.mode != "listen" else self.bubble

    def send_progress(self, now: float) -> float:
        return -1.0 if self.sending < 0 else min(1.0, (now - self.sending) / self.SEND_S)

    def _fx(self, now: float, dt: float) -> None:
        alive = []
        for p in self.particles:
            if now - p["born"] > p["life"]:
                continue
            p["vy"] += 160 * dt if p["kind"] == "spark" else 20 * dt
            p["x"] += p["vx"] * dt
            p["y"] += p["vy"] * dt
            alive.append(p)
        self.particles = alive[-80:]
