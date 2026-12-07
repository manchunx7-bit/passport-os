"""Voice stream conditioning for the wireless mic: start-pop gate, DC/rumble high-pass,
speech-gated AGC, loss concealment and a bounded-latency jitter buffer.

Measured on the device (2026-11-29, 5/5 cold starts): every capture start pins the
ADC at full scale for ~36 ms, then the DC offset decays for 270-380 ms. Uplink
packets nominally arrive every 100 ms but bunch up (gaps up to ~270 ms). The
idle noise floor (~-45 dBFS) is room rumble: ~70% of its energy is below 120 Hz,
3-8 kHz sits ~35 dB lower, so the mic/ADC self-noise is not the limit.
"""

from __future__ import annotations

from array import array
import math
import threading

SR_IN = 16000
CLIP_LEVEL = 30000


def _clamp16(v: float) -> int:
    if v >= 32767:
        return 32767
    if v <= -32768:
        return -32768
    return int(round(v))


class VoiceConditioner:
    """Per-session cleanup of 16 kHz PCM: mutes the codec power-up pop and removes DC/rumble.

    The gate only engages when the first ``scan_ms`` actually clip, so a session
    without a pop (codec already running) keeps every sample of speech.
    """

    def __init__(self, hpf_hz: float = 120.0, scan_ms: int = 150, guard_ms: int = 15, fade_ms: int = 20) -> None:
        # 2nd-order Butterworth high-pass (RBJ cookbook): removes DC drift and
        # room rumble; -0.1 dB at 300 Hz, so speech is untouched.
        w0 = 2.0 * math.pi * hpf_hz / SR_IN
        cw, alpha = math.cos(w0), math.sin(w0) / (2.0 * math.sqrt(0.5))
        a0 = 1.0 + alpha
        self._b0 = (1.0 + cw) / 2.0 / a0
        self._b1 = -(1.0 + cw) / a0
        self._b2 = self._b0
        self._a1 = -2.0 * cw / a0
        self._a2 = (1.0 - alpha) / a0
        self._scan_n = SR_IN * scan_ms // 1000
        self._guard_n = SR_IN * guard_ms // 1000
        self._fade_n = max(1, SR_IN * fade_ms // 1000)
        self.reset()

    def reset(self) -> None:
        self._x1: float | None = None
        self._x2 = 0.0
        self._y1 = 0.0
        self._y2 = 0.0
        self._pos = 0
        self._mute_until = -1
        self.pop_muted_ms = 0.0

    def process(self, samples: list[int]) -> list[int]:
        if not samples:
            return []
        pos = self._pos
        if pos < self._scan_n:
            window = min(len(samples), self._scan_n - pos)
            last_clip = -1
            for i in range(window - 1, -1, -1):
                v = samples[i]
                if v >= CLIP_LEVEL or v <= -CLIP_LEVEL:
                    last_clip = i
                    break
            if last_clip >= 0:
                self._mute_until = max(self._mute_until, pos + last_clip + self._guard_n)
                self.pop_muted_ms = self._mute_until / (SR_IN / 1000.0)

        b0, b1, b2, a1, a2 = self._b0, self._b1, self._b2, self._a1, self._a2
        if self._x1 is None:  # start as if the first sample had always been there: no step
            self._x1 = self._x2 = float(samples[0])
        x1, x2, y1, y2 = self._x1, self._x2, self._y1, self._y2
        mute_until = self._mute_until
        fade_end = mute_until + self._fade_n if mute_until >= 0 else -1
        fade_n = self._fade_n
        out: list[int] = []
        for i, x in enumerate(samples):
            y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
            x2, x1 = x1, x
            y2, y1 = y1, y
            n = pos + i
            if n < fade_end:
                if n <= mute_until:
                    out.append(0)
                    continue
                y *= (n - mute_until) / fade_n
            out.append(_clamp16(y))
        self._x1, self._x2, self._y1, self._y2 = x1, x2, y1, y2
        self._pos = pos + len(samples)
        return out


class SpeechAgc:
    """Slow, speech-gated automatic gain for distant talkers.

    Works on 10 ms frames. A minimum-tracking noise floor decides which frames
    are speech (>= 9 dB above it); only those move the gain, so pauses between
    words keep the current gain instead of pumping the room noise up. Gain rises
    at 6 dB/s and falls at 20 dB/s, ramped per sample, then a soft limiter keeps
    peaks below full scale. Gain is kept across sessions (same talker, same desk).
    """

    FRAME = 160

    def __init__(self, target_dbfs: float = -24.0, max_gain_db: float = 15.0, min_gain_db: float = -6.0) -> None:
        self.target_dbfs = target_dbfs
        self.max_gain_db = max_gain_db
        self.min_gain_db = min_gain_db
        self.enabled = True
        self.gain_db = 0.0
        self.noise_db: float | None = None
        self.level_db: float | None = None
        self._frames_seen = 0
        self._pending: list[int] = []

    def process(self, samples: list[int]) -> list[int]:
        if not self.enabled:
            return list(samples)
        buf = self._pending + list(samples)
        n_full = len(buf) - len(buf) % self.FRAME
        out: list[int] = []
        for start in range(0, n_full, self.FRAME):
            out.extend(self._frame(buf[start : start + self.FRAME]))
        self._pending = buf[n_full:]
        # Keep output length equal to input length: pass the tail through at the current gain.
        if self._pending:
            g = 10 ** (self.gain_db / 20.0)
            out.extend(self._limit(v * g) for v in self._pending)
            self._pending = []
        return out

    def _frame(self, frame: list[int]) -> list[int]:
        energy = sum(v * v for v in frame) / len(frame)
        db = 10.0 * math.log10(energy / (32768.0 * 32768.0)) if energy > 0 else -120.0
        prev_gain = self.gain_db
        if db > -90.0:  # muted/pop-gated frames say nothing about the room
            self._frames_seen += 1
            rise = 0.06 if self._frames_seen < 200 else 0.01  # 6 dB/s while learning, then 1 dB/s
            if self.noise_db is None or db < self.noise_db:
                self.noise_db = db
            else:
                self.noise_db += rise
            if db > self.noise_db + 9.0 and db > -65.0:
                if self.level_db is None:
                    self.level_db = db
                else:
                    k = 0.3 if db > self.level_db else 0.02
                    self.level_db += (db - self.level_db) * k
                want = max(self.min_gain_db, min(self.max_gain_db, self.target_dbfs - self.level_db))
                step = want - self.gain_db
                self.gain_db += max(-0.2, min(0.06, step))
        g0 = 10 ** (prev_gain / 20.0)
        g1 = 10 ** (self.gain_db / 20.0)
        n = len(frame)
        return [self._limit(v * (g0 + (g1 - g0) * (i / n))) for i, v in enumerate(frame)]

    @staticmethod
    def _limit(y: float) -> int:
        knee = 24000.0
        a = abs(y)
        if a > knee:  # soft knee: compress the top 3 dB instead of hard clipping
            a = knee + (a - knee) / (1.0 + (a - knee) / (32767.0 - knee))
            y = a if y > 0 else -a
        return _clamp16(y)


def conceal_blocks(last_block: list[int] | None, missing: int, block_len: int) -> list[int]:
    """Fills ``missing`` lost blocks: first a fading copy of the last block, then silence."""
    if missing <= 0:
        return []
    out: list[int] = []
    if last_block:
        n = len(last_block)
        out.extend(int(s * (1.0 - i / n)) for i, s in enumerate(last_block))
    out.extend([0] * (block_len * missing - len(out)))
    return out


class JitterBuffer:
    """Output-rate sample FIFO with prebuffering, adaptive target and latency bound.

    * push() is called from the network thread, pull() from the audio writer.
    * Before playing (and after an underrun) it waits for ``target_ms`` of audio.
    * An underrun raises the target (+40 ms, max ``max_target_ms``); it is lowered
      again (-10 ms per 10 s, min ``min_target_ms``) only while the buffer kept
      more than 40 ms of slack during that window.
    * Below target - 20 ms playback runs 1% slow (slow device clock). When the
      backlog exceeds target + ``soft_ms`` quiet 10 ms chunks are skipped first,
      otherwise playback runs 1% fast (3% beyond 300 ms of backlog); only above
      target + ``hard_ms`` (2 s) is old audio dropped outright. Latency can no longer ratchet up with Wi-Fi bursts or
      clock drift.
    """

    def __init__(self, rate: int, min_target_ms: int = 120, max_target_ms: int = 300,
                 soft_ms: int = 60, hard_ms: int = 2000, silence_rms: int = 330) -> None:
        self.rate = rate
        self._ms = rate / 1000.0
        self._lock = threading.Lock()
        self._buf = array("h")
        self._min_t = int(min_target_ms * self._ms)
        self._max_t = int(max_target_ms * self._ms)
        self._soft = int(soft_ms * self._ms)
        self._hard = int(hard_ms * self._ms)
        self._target = self._min_t
        self._waiting = True
        self._in_session = False
        self._since_underrun = 0
        self._window_min = None  # lowest depth seen in the current 10 s window
        self._slack = int(40 * self._ms)
        self._low_margin = int(20 * self._ms)
        self._fast_excess = int(300 * self._ms)
        self._silence_sq = silence_rms * silence_rms  # ~ -40 dBFS: below speech, above the HPF'd noise floor
        self.underruns = 0
        self.skipped_silence = 0
        # An empty buffer only counts as an underrun if audio resumes afterwards;
        # running dry because the device stopped (voice.end still in flight) is not.
        self._pending_underrun = False
        self._last_out = array("h")  # last emitted chunk, faded out if the buffer runs dry
        self._fade_in = False
        self.dropped_samples = 0
        self.stretched_samples = 0
        self.max_depth = 0

    # ---- producer side ----

    def begin_session(self) -> None:
        with self._lock:
            self._pending_underrun = False
            del self._buf[:]
            self._waiting = True
            self._in_session = True

    def end_session(self) -> None:
        with self._lock:
            self._pending_underrun = False
            self._in_session = False
            self._waiting = False  # play out the tail without waiting for more

    def push(self, samples) -> None:
        if not samples:
            return
        with self._lock:
            if not self._in_session and not self._buf:
                # Audio without a voice.start (event lost): start a session implicitly.
                self._in_session = True
                self._waiting = True
            if self._pending_underrun:
                self._pending_underrun = False
                self.underruns += 1
                self._since_underrun = 0
                self._target = min(self._max_t, self._target + int(40 * self._ms))
            self._buf.extend(samples)
            depth = len(self._buf)
            if depth > self.max_depth:
                self.max_depth = depth
            limit = self._target + self._hard
            if depth > limit:
                drop = depth - (self._target + self._soft)
                del self._buf[:drop]
                self.dropped_samples += drop

    # ---- consumer side ----

    def pull(self, n: int) -> array:
        with self._lock:
            depth = len(self._buf)
            if self._waiting:
                if self._in_session and depth < self._target:
                    return self._silence_after_fade(n)
                self._waiting = False
                self._fade_in = True
            if depth == 0:
                if self._in_session:
                    self._pending_underrun = True
                    self._waiting = True
                return self._silence_after_fade(n)

            # Backlog: first skip quiet 10 ms chunks (pauses between words cost nothing).
            if self._in_session:
                while depth - n > self._target + self._soft:
                    head = self._buf[:n]
                    if sum(v * v for v in head) > self._silence_sq * n:
                        break
                    del self._buf[:n]
                    depth -= n
                    self.skipped_silence += n

            take = n
            if self._in_session and depth > self._target + self._soft:
                excess = depth - self._target
                # 1% faster for small backlogs, 3% after a long Wi-Fi stall (> 300 ms).
                take = n + max(1, n // (33 if excess > self._fast_excess else 100))
            elif self._in_session and depth < self._target - self._low_margin:
                take = n - max(1, n // 100)  # consume 1% slower
            take = min(take, depth)
            chunk = self._buf[:take]
            del self._buf[:take]
            if take > n:
                # Drop evenly spaced samples (inaudible 1% speed-up for speech).
                step = take / float(take - n)
                skip = {int(i * step) for i in range(take - n)}
                chunk = array("h", (s for i, s in enumerate(chunk) if i not in skip))
                self.stretched_samples += take - n
            elif self._in_session and n - max(1, n // 100) == take < n:
                # Repeat evenly spaced samples (1% slow-down) to fill n.
                extra = n - take
                step = take / float(extra)
                dup = {int(i * step) for i in range(extra)}
                out = array("h")
                for i, s in enumerate(chunk):
                    out.append(s)
                    if i in dup:
                        out.append(s)
                chunk = out
                self.stretched_samples += extra
            if len(chunk) < n:
                if self._in_session:
                    self._pending_underrun = True
                    self._waiting = True
                # Ramp from the last real sample to zero instead of a hard cut.
                pad = n - len(chunk)
                last = chunk[-1] if chunk else 0
                chunk.extend(int(last * (1.0 - (i + 1) / pad)) for i in range(pad))
            if self._fade_in:
                self._fade_in = False
                for i in range(len(chunk)):
                    chunk[i] = int(chunk[i] * (i / len(chunk)))
            self._last_out = chunk

            # Lower the target only when the last 10 s never came close to empty.
            left = len(self._buf)
            if self._in_session:
                self._window_min = left if self._window_min is None else min(self._window_min, left)
            self._since_underrun += n
            if self._since_underrun >= 10 * self.rate:
                spare = (self._window_min or 0) - self._slack
                if spare > 0 and self._target > self._min_t:
                    self._target = max(self._min_t, self._target - min(int(10 * self._ms), spare))
                self._since_underrun = 0
                self._window_min = None
            if not self._in_session and not self._buf:
                self._waiting = True
            return chunk

    def _silence_after_fade(self, n: int) -> array:
        """Silence, but the first silent chunk after audio fades the last one out (no click)."""
        last = self._last_out
        self._last_out = array("h")
        if last and any(last):
            m = len(last)
            out = array("h", (int(last[i] * (1.0 - (i + 1) / m)) for i in range(m)))
            if len(out) >= n:
                return out[:n]
            out.extend([0] * (n - len(out)))
            return out
        return array("h", bytes(2 * n))

    def stats(self) -> dict:
        with self._lock:
            return {
                "depth_ms": round(len(self._buf) / self._ms, 1),
                "target_ms": round(self._target / self._ms, 1),
                "underruns": self.underruns,
                "dropped_ms": round(self.dropped_samples / self._ms, 1),
                "stretched_ms": round(self.stretched_samples / self._ms, 1),
                "skipped_silence_ms": round(self.skipped_silence / self._ms, 1),
                "max_depth_ms": round(self.max_depth / self._ms, 1),
            }
