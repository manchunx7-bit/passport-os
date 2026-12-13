"""Always-on Wi-Fi UDP 33333 voice forwarder, PC PTT watcher, RMS visualizer, and 5s loopback check."""

from __future__ import annotations

import asyncio
from collections import deque
import ctypes
from ctypes import wintypes
import json
import math
import os
from pathlib import Path
import platform
import socket
import struct
import sys
import threading
import time
from typing import Any, Callable

from voice_auth import VoiceSession
from voice_dsp import JitterBuffer, SpeechAgc, VoiceConditioner, conceal_blocks

VOICE_UDP_PORT = 33333
TYPE_AUDIO = 0x01
TYPE_EVENT = 0x02
TYPE_BEACON = 0x03
TYPE_PING = 0x04

ADPCM_HEADER_BYTES = 4
ADPCM_BLOCK_SAMPLES = 1600
ADPCM_BLOCK_BYTES = ADPCM_HEADER_BYTES + ADPCM_BLOCK_SAMPLES // 2  # 804
SAMPLE_RATE = 16000
LINK_TIMEOUT_SEC = 6.0
SESSION_GAP_SEC = 1.0      # audio after this much silence counts as a new session
MAX_CONCEAL_BLOCKS = 3     # longer holes are treated as a pause, not filled
WRITE_CHUNK_MS = 10
AUDIO_DEVICE_REFRESH_SEC = 5.0

_K_STEP = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)
_K_INDEX_DELTA = (-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8)
TAP_HOLD_SEC = 0.05  # injected "tap" stays down this long, like a real key press
INJECT_GUARD_SEC = 0.5  # ignore our own injected keys for this long afterwards

KEY_MAP = {
    "right-shift": (0xA1, 0x36, False),
    "left-shift": (0xA0, 0x2A, False),
    "right-ctrl": (0xA3, 0x1D, True),
    "right-alt": (0xA5, 0x38, True),
    "f6": (0x75, 0x40, False),
    "f9": (0x78, 0x43, False),
    "f10": (0x79, 0x44, False),
    "left-ctrl": (0xA2, 0x1D, False),
    "left-alt": (0xA4, 0x38, False),
    "left-win": (0x5B, 0x5B, True),
    "right-win": (0x5C, 0x5C, True),
    "caps": (0x14, 0x3A, False),
    "space": (0x20, 0x39, False),
    "enter": (0x0D, 0x1C, False),
}
for _i, _scan in enumerate([0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58]):
    KEY_MAP[f"f{_i + 1}"] = (0x70 + _i, _scan, False)
for _ch, _scan in zip(
    "qwertyuiopasdfghjklzxcvbnm",
    [0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32],
):
    KEY_MAP[_ch] = (0x41 + ord(_ch) - 97, _scan, False)

_MOD_ALIASES = {"ctrl": "left-ctrl", "alt": "left-alt", "shift": "left-shift", "win": "left-win"}
_MOD_NAMES = {"left-ctrl", "right-ctrl", "left-alt", "right-alt", "left-shift", "right-shift", "left-win", "right-win"}


def resolve_key_spec(spec: str) -> list[tuple[str, int, int, bool]]:
    parts = [p.strip().lower() for p in (spec or "right-shift").split("+") if p.strip()]
    if not parts:
        parts = ["right-shift"]
    out = []
    for i, part in enumerate(parts):
        name = _MOD_ALIASES.get(part, part)
        if name not in KEY_MAP:
            raise ValueError(f"不支持的按键名称: {part}")
        if i < len(parts) - 1 and name not in _MOD_NAMES:
            raise ValueError(f"组合键前缀 {part} 必须是修饰键")
        out.append((name, *KEY_MAP[name]))
    return out


def decode_adpcm_block(data: bytes) -> list[int]:
    """Decode one 804-byte IMA ADPCM block into 1600 signed int16 PCM samples."""
    if len(data) < ADPCM_BLOCK_BYTES:
        return []
    pred = data[0] | (data[1] << 8)
    if pred > 32767:
        pred -= 65536
    idx = max(0, min(88, data[2]))
    out = [pred]
    pos = ADPCM_HEADER_BYTES
    for i in range(1, ADPCM_BLOCK_SAMPLES):
        if i & 1:
            code = data[pos] & 0x0F
        else:
            code = (data[pos] >> 4) & 0x0F
            pos += 1
        step = _K_STEP[idx]
        diffq = step >> 3
        if code & 4:
            diffq += step
        if code & 2:
            diffq += step >> 1
        if code & 1:
            diffq += step >> 2
        pred += -diffq if (code & 8) else diffq
        pred = 32767 if pred > 32767 else (-32768 if pred < -32768 else pred)
        idx = max(0, min(88, idx + _K_INDEX_DELTA[code]))
        out.append(pred)
    return out


def upsample_16k_to_48k(samples: list[int], prev_sample: int = 0) -> tuple[list[int], int]:
    """Smooth 3x linear upsample (16 kHz -> 48 kHz) for low-latency WASAPI CABLE Input."""
    if not samples:
        return [], prev_sample
    out: list[int] = []
    prev = prev_sample
    for cur in samples:
        out.append((2 * prev + cur) // 3)
        out.append((prev + 2 * cur) // 3)
        out.append(cur)
        prev = cur
    return out, prev


def compute_pcm_bars(samples: list[int], num_bars: int = 24) -> tuple[list[float], float]:
    """Compute normalized 0..1 waveform bars and peak dBFS from int16 PCM samples."""
    if not samples:
        return [0.04] * num_bars, -96.0
    step = max(1, len(samples) // num_bars)
    bars: list[float] = []
    peak = 0
    for b in range(num_bars):
        chunk = samples[b * step : (b + 1) * step]
        if not chunk:
            bars.append(0.04)
            continue
        sq = 0.0
        for s in chunk:
            a = -s if s < 0 else s
            if a > peak:
                peak = a
            sq += float(s) * float(s)
        rms = math.sqrt(sq / len(chunk)) / 32768.0
        # Compress mildly so normal human speech spans 0.25..0.95 visually
        bars.append(min(1.0, max(0.05, math.pow(rms * 3.5, 0.72))))
    dbfs = round(20.0 * math.log10(max(1, peak) / 32768.0), 1)
    return bars, dbfs


# ---------------------------------------------------------------------------
# Windows SendInput & Keyboard Poll Helpers
# ---------------------------------------------------------------------------
if platform.system() == "Windows":
    class _KEYBDINPUT(ctypes.Structure):
        _fields_ = [
            ("wVk", wintypes.WORD),
            ("wScan", wintypes.WORD),
            ("dwFlags", wintypes.DWORD),
            ("time", wintypes.DWORD),
            ("dwExtraInfo", ctypes.c_size_t),
        ]

    class _MOUSEINPUT(ctypes.Structure):
        _fields_ = [
            ("dx", wintypes.LONG),
            ("dy", wintypes.LONG),
            ("mouseData", wintypes.DWORD),
            ("dwFlags", wintypes.DWORD),
            ("time", wintypes.DWORD),
            ("dwExtraInfo", ctypes.c_size_t),
        ]

    class _INPUTUNION(ctypes.Union):
        _fields_ = [("ki", _KEYBDINPUT), ("mi", _MOUSEINPUT)]

    class _INPUT(ctypes.Structure):
        _fields_ = [("type", wintypes.DWORD), ("union", _INPUTUNION)]

    _user32 = ctypes.WinDLL("user32", use_last_error=True)
    _user32.SendInput.argtypes = (wintypes.UINT, ctypes.POINTER(_INPUT), ctypes.c_int)
    _user32.SendInput.restype = wintypes.UINT
    _user32.GetAsyncKeyState.argtypes = (ctypes.c_int,)
    _user32.GetAsyncKeyState.restype = wintypes.SHORT

    def _send_key_vk(vk: int, scan: int, extended: bool, up: bool) -> None:
        flags = (0x0001 if extended else 0) | (0x0002 if up else 0)
        inp = _INPUT(
            type=1,
            union=_INPUTUNION(ki=_KEYBDINPUT(wVk=vk, wScan=scan, dwFlags=flags, time=0, dwExtraInfo=0)),
        )
        _user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(_INPUT))

    def _win_key_down(vk: int) -> bool:
        return bool(_user32.GetAsyncKeyState(vk) & 0x8000)
else:
    def _send_key_vk(vk: int, scan: int, extended: bool, up: bool) -> None:
        return

    def _win_key_down(vk: int) -> bool:
        return False


class _KeyInjector:
    def __init__(self, spec: str, mode: str) -> None:
        self._keys = resolve_key_spec(spec)
        self._mode = mode
        self._down = False

    def set_config(self, spec: str, mode: str) -> None:
        if self._down:
            self.stop()
        self._keys = resolve_key_spec(spec)
        self._mode = mode

    def start(self) -> None:
        if self._mode == "tap":
            self._tap_once()
        elif not self._down:
            self._down = True
            for _, vk, scan, ext in self._keys:
                _send_key_vk(vk, scan, ext, False)

    def stop(self) -> None:
        if self._mode == "tap":
            self._tap_once()
        elif self._down:
            self._down = False
            for _, vk, scan, ext in reversed(self._keys):
                _send_key_vk(vk, scan, ext, True)

    def click_enter(self) -> None:
        vk, scan, ext = KEY_MAP["enter"]
        _send_key_vk(vk, scan, ext, False)
        _send_key_vk(vk, scan, ext, True)

    def tap(self) -> None:
        """One short press, independent of the configured mode."""
        self._tap_once()

    def _tap_once(self) -> None:
        # Keep the key held for a few ms. An instantaneous down+up is dropped by
        # some apps' hotkey handlers, which then only ever see the "start" press.
        for _, vk, scan, ext in self._keys:
            _send_key_vk(vk, scan, ext, False)
        time.sleep(TAP_HOLD_SEC)
        for _, vk, scan, ext in reversed(self._keys):
            _send_key_vk(vk, scan, ext, True)


class _PcHotkeyWatcher:
    """Detect holding the configured hotkey cleanly (>=0.2s, no extra key chord)."""

    def __init__(self, spec: str, key_down_fn=_win_key_down) -> None:
        self._key_down = key_down_fn
        self._watch_vks: set[int] = set()
        self.set_spec(spec)
        self._down_since: float | None = None
        self._active = False
        self._aborted = False

    def set_spec(self, spec: str) -> None:
        keys = resolve_key_spec(spec)
        self._watch_vks = {vk for _, vk, _, _ in keys}
        self._down_since = None
        self._active = False
        self._aborted = False

    def reset(self) -> None:
        self._down_since = None
        self._active = False
        self._aborted = False

    def _other_key_down(self) -> bool:
        for vk in range(0x08, 0xDF):
            if vk in self._watch_vks or vk in (0x10, 0x11, 0x12):
                continue
            if self._key_down(vk):
                return True
        return False

    def poll(self, now: float) -> bool | None:
        all_down = all(self._key_down(vk) for vk in self._watch_vks)
        if not all_down:
            was_active = self._active
            self._down_since = None
            self._active = False
            self._aborted = False
            return False if was_active else None
        if self._aborted:
            return None
        if self._down_since is None:
            self._down_since = now
            return None
        if not self._active and self._other_key_down():
            self._aborted = True
            return None
        # Single-key hotkeys need a lower threshold: a quick tap can be shorter
        # than 120 ms, and the poll loop may only sample it once.
        threshold = 0.06 if len(self._watch_vks) <= 1 else 0.12
        if now - self._down_since >= threshold:
            self._active = True
            return True
        return None


# ---------------------------------------------------------------------------
# Virtual Audio Sink (VB-Audio Cable)
# ---------------------------------------------------------------------------
_AUDIO_DEV_CACHE_LOCK = threading.Lock()
_AUDIO_DEV_CACHE_TS = 0.0
_AUDIO_DEV_CACHE: list[dict[str, Any]] = []


def list_output_devices(force_refresh: bool = False) -> list[dict[str, Any]]:
    global _AUDIO_DEV_CACHE_TS, _AUDIO_DEV_CACHE
    now = time.monotonic()
    with _AUDIO_DEV_CACHE_LOCK:
        if not force_refresh and _AUDIO_DEV_CACHE_TS and (now - _AUDIO_DEV_CACHE_TS) < AUDIO_DEVICE_REFRESH_SEC:
            return [dict(item) for item in _AUDIO_DEV_CACHE]
    try:
        import sounddevice as sd
        devices = sd.query_devices()
    except Exception:
        devices = []
    out = []
    for idx, dev in enumerate(devices):
        if dev.get("max_output_channels", 0) > 0:
            name = str(dev.get("name", ""))
            out.append({
                "index": idx,
                "name": name,
                "is_cable": "cable input" in name.lower(),
            })
    with _AUDIO_DEV_CACHE_LOCK:
        _AUDIO_DEV_CACHE = out
        _AUDIO_DEV_CACHE_TS = time.monotonic()
        return [dict(item) for item in _AUDIO_DEV_CACHE]


class _VirtualCableSink:
    """Plays device audio into the virtual cable through a bounded-latency jitter buffer.

    The writer thread feeds the stream 10 ms at a time (silence when idle), so
    Wi-Fi bursts no longer turn into audible gaps that permanently add latency.
    """

    def __init__(self, device_substr: str = "CABLE Input") -> None:
        self._substr = device_substr
        self._stop = threading.Event()
        self._ready = False
        self._error = ""
        self._stream_sr = SAMPLE_RATE
        self._prev_sample = 0
        self._jb = JitterBuffer(SAMPLE_RATE)
        first_attempt = threading.Event()
        self._thread = threading.Thread(target=self._run, args=(first_attempt,), name="voice-cable-sink", daemon=True)
        self._thread.start()
        first_attempt.wait(timeout=2.0)

    def _run(self, first_attempt: threading.Event) -> None:
        while not self._stop.is_set():
            try:
                self._write_to_output(first_attempt)
            except Exception as exc:
                self._error = f"无法连接 {self._substr}：{exc}"
            finally:
                self._ready = False
                first_attempt.set()
            if self._stop.wait(AUDIO_DEVICE_REFRESH_SEC):
                break

    def _write_to_output(self, first_attempt: threading.Event) -> None:
        try:
            import sounddevice as sd
        except Exception as exc:
            self._error = f"sounddevice 不可用: {exc}"
            return

        hostapi_priority = {
            "Windows WASAPI": 0,
            "MME": 1,
            "Windows DirectSound": 2,
            "Windows WDM-KS": 99,
        }
        try:
            hostapis = sd.query_hostapis()
        except Exception:
            hostapis = []

        candidates: list[tuple[int, int, str, int]] = []
        for idx, dev in enumerate(sd.query_devices()):
            if dev.get("max_output_channels", 0) > 0 and self._substr.lower() in str(dev.get("name", "")).lower():
                api_idx = dev.get("hostapi", -1)
                api_name = (
                    str(hostapis[api_idx].get("name", ""))
                    if isinstance(api_idx, int) and 0 <= api_idx < len(hostapis)
                    else ""
                )
                default_sr = int(round(float(dev.get("default_samplerate") or SAMPLE_RATE)))
                if api_name == "Windows WASAPI":
                    if default_sr != 48000:
                        continue
                    target_sr = 48000
                else:
                    target_sr = SAMPLE_RATE
                prio = hostapi_priority.get(api_name, 10)
                candidates.append((prio, idx, api_name, target_sr))
        candidates.sort(key=lambda item: (item[0], item[1]))
        if not candidates:
            self._error = f"未找到 {self._substr} 虚拟声卡"
            return

        for _prio, target_idx, api_name, target_sr in candidates:
            if self._stop.is_set():
                return
            try:
                with sd.RawOutputStream(device=target_idx, samplerate=target_sr, channels=1,
                                        dtype="int16", blocksize=0, latency="low") as stream:
                    self._stream_sr = target_sr
                    self._prev_sample = 0
                    self._jb = JitterBuffer(target_sr)
                    self._ready = True
                    self._error = ""
                    first_attempt.set()
                    frames = target_sr * WRITE_CHUNK_MS // 1000
                    while not self._stop.is_set():
                        stream.write(self._jb.pull(frames).tobytes())
                    return
            except Exception as exc:
                self._ready = False
                self._error = f"{api_name or target_idx}: {exc}"

    @property
    def ready(self) -> bool:
        return self._ready

    @property
    def error(self) -> str:
        return self._error

    def begin_session(self) -> None:
        self._prev_sample = 0
        self._jb.begin_session()

    def end_session(self) -> None:
        self._jb.end_session()

    def write_samples(self, samples: list[int]) -> None:
        if not self._ready or not samples:
            return
        if self._stream_sr == 48000:
            samples_out, self._prev_sample = upsample_16k_to_48k(samples, self._prev_sample)
        else:
            samples_out = samples
        self._jb.push(samples_out)

    def stats(self) -> dict[str, Any]:
        return self._jb.stats()

    def close(self) -> None:
        self._stop.set()


# ---------------------------------------------------------------------------
# VoiceEngine (Background Service + Always-On Auto Reconnect)
# ---------------------------------------------------------------------------
class VoiceEngine:
    """Always-on UDP 33333 Voice studio service with real-time RMS & 5s loopback diagnostic."""

    def __init__(self, output_dir: Path | None = None, *,
                 voice_session: Callable[[], VoiceSession | None] = lambda: None,
                 lease_enabled: Callable[[bool], None] = lambda enabled: None) -> None:
        self._lock = threading.RLock()
        self._voice_session = voice_session
        self._lease_enabled = lease_enabled
        self._session: VoiceSession | None = None
        self._owns_injection = False
        self._injection_released_at = float("-inf")
        # Keys we injected ourselves must never be read back as a user PTT press.
        self._inject_guard_until = 0.0
        # Device decided this gesture was a tap: close the held key and toggle at end.
        self._latch_session = False
        if output_dir is not None:
            self._output_dir = output_dir
        elif getattr(sys, "frozen", False):
            local = os.environ.get("LOCALAPPDATA")
            self._output_dir = (
                Path(local) / "AI Passport" / "output" if local else Path.home() / ".cache" / "ai-passport" / "output"
            )
        else:
            self._output_dir = Path(__file__).resolve().parent.parent / "output"
        self._enabled = True
        self._config = {
            "hotkey_key": "right-shift",
            "hotkey_mode": "hold",
            "pc_ptt": True,
            "inject_enabled": True,
            "voice_mode": "cable",
            "audio_device": "CABLE Input",
            "auto_capsule": True,
            "agc": True,
        }
        self._injector = _KeyInjector(self._config["hotkey_key"], self._config["hotkey_mode"])
        self._pc_watcher = _PcHotkeyWatcher(self._config["hotkey_key"])
        self._sink: _VirtualCableSink | None = None

        self._running = False
        self._thread: threading.Thread | None = None
        self._sock: socket.socket | None = None
        self._bind_error = ""

        self._device_addr: tuple[str, int] | None = None
        self._last_rx_ts = 0.0
        self._recording = False
        self._rec_started_ts = 0.0
        self._record_source = ""
        self._record_peer: tuple[str, int] | None = None
        self._resume_capture: tuple[tuple[str, int], str, bool] | None = None
        self._duration_s = 0.0
        self._packets_rx = 0
        self._packets_missed = 0
        self._device_drops = 0
        self._last_seq: int | None = None
        self._bars = [0.05] * 24
        self._peak_dbfs = -96.0
        self._last_pc_ptt_tx = 0.0
        self._pc_ptt_session = False
        self._pc_ptt_cb: Callable[[bool], None] | None = None

        self._conditioner = VoiceConditioner()
        self._agc = SpeechAgc()
        self._last_block: list[int] | None = None
        self._last_audio_ts = 0.0
        self._concealed_blocks = 0
        self._env: deque[tuple[float, float]] = deque(maxlen=40)  # (play time, 0..1) every 20 ms
        self._late_blocks = 0

        self._loopback_active = False
        self._loopback_session: VoiceSession | None = None
        self._loopback_pcm: list[int] = []
        self._loopback_status = ""
        self._recent_events: deque[dict[str, str]] = deque(maxlen=8)

    def start(self) -> None:
        with self._lock:
            if self._running:
                return
            self._running = True
            self._lease_enabled(self._enabled)
            if self._sink is None:
                self._sink = _VirtualCableSink(self._config["audio_device"])
            self._thread = threading.Thread(target=self._run_thread, name="voice-udp-engine", daemon=True)
            self._thread.start()

    def stop(self) -> None:
        with self._lock:
            self._running = False
            self._lease_enabled(False)
            self._disconnect()
            sock = self._sock
            self._sock = None
            sink = self._sink
            self._sink = None
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass
        if sink is not None:
            sink.close()

    def set_enabled(self, enabled: bool) -> None:
        with self._lock:
            self._enabled = bool(enabled)
            self._lease_enabled(self._enabled)
            if not enabled:
                self._disconnect()

    def receiving_background_mic(self, session: VoiceSession) -> bool:
        with self._lock:
            return self._session is session and self._recording and self._record_source == "bg_mic"

    def _finish_recording(self, reason: str) -> None:
        self._record_peer = None
        self._resume_capture = None
        self._record_source = ""
        if self._owns_injection:
            self._injector.stop()
            self._injection_released_at = time.monotonic()
            self._owns_injection = False
            self._inject_guard_until = time.monotonic() + INJECT_GUARD_SEC
        elif self._latch_session:
            # AUTO short press: the target app was toggled on by a tap, so a second
            # tap is what ends it.
            self._injector.tap()
            self._latch_session = False
            self._inject_guard_until = time.monotonic() + INJECT_GUARD_SEC
        self._pc_ptt_session = False
        if self._recording:
            self._recording = False
            self._duration_s = round(time.monotonic() - self._rec_started_ts, 1)
            if self._sink:
                self._sink.end_session()
            self._recent_events.appendleft({"time": time.strftime("%H:%M:%S"),
                                            "text": f"{reason}（{self._duration_s:.1f}s）"})

    def _disconnect(self) -> None:
        self._finish_recording("语音连接已断开")
        self._release_pc_key()
        self._device_addr = None
        self._last_rx_ts = self._last_audio_ts = 0.0
        self._session = None
        self._env.clear()

    def _sync_session(self, now: float) -> None:
        session = self._voice_session() if self._enabled else None
        if session is not self._session:
            self._disconnect()
            self._session = session
        if self._recording and now - max(self._last_audio_ts, self._rec_started_ts) >= LINK_TIMEOUT_SEC:
            peer = self._record_peer
            source, inject = self._record_source, self._owns_injection
            self._finish_recording("收音超时")
            if peer and session is not None:
                self._resume_capture = (peer, source, inject)
        if self._resume_capture and self._resume_capture[0][1] == VOICE_UDP_PORT:
            if now - self._last_rx_ts >= LINK_TIMEOUT_SEC:
                self._resume_capture = None

    def set_pc_ptt_callback(self, cb: Callable[[bool], None] | None) -> None:
        with self._lock:
            self._pc_ptt_cb = cb

    def send_external_ptt(self, active: bool) -> bool:
        with self._lock:
            peer = self._device_addr
            sock = self._sock
            linked = bool(
                self._enabled
                and peer is not None
                and sock is not None
                and (time.monotonic() - self._last_rx_ts) < LINK_TIMEOUT_SEC
            )
        if not linked or peer is None:
            return False
        return self._send_pc_ptt(peer, active)

    def update_config(self, patch: dict[str, Any]) -> dict[str, Any]:
        with self._lock:
            changed = {k for k, value in patch.items() if self._config.get(k) != value}
            if changed & {"hotkey_key", "hotkey_mode", "inject_enabled", "audio_device", "pc_ptt"}:
                self._finish_recording("语音设置已切换")
            if "voice_mode" in changed:
                self._resume_capture = None
                if self._owns_injection:
                    self._injector.stop()
                    self._owns_injection = False
            for k in ("hotkey_key", "hotkey_mode", "pc_ptt", "inject_enabled", "voice_mode", "audio_device", "auto_capsule", "agc"):
                if k in patch:
                    self._config[k] = patch[k]
            self._agc.enabled = bool(self._config.get("agc", True))
            if changed & {"hotkey_key", "hotkey_mode"}:
                self._injector.set_config(str(self._config["hotkey_key"]), str(self._config["hotkey_mode"]))
            if changed & {"hotkey_key", "pc_ptt"}:
                self._release_pc_key()
                self._latch_session = False
                self._pc_watcher.set_spec(str(self._config["hotkey_key"]))
            if "audio_device" in changed:
                if self._sink is not None:
                    self._sink.close()
                self._sink = _VirtualCableSink(str(self._config["audio_device"]))
            return dict(self._config)

    def start_loopback_check(self, duration_sec: float = 5.0) -> dict[str, Any]:
        with self._lock:
            if self._loopback_active:
                return {"ok": False, "error": "试音回放正在进行中"}
            if not self._enabled or not self._session or self._voice_session() is not self._session:
                return {"ok": False, "error": "voice_pairing_required"}
            self._loopback_session = self._session
            self._loopback_active = True
            self._loopback_pcm = []
            self._loopback_status = f"正在录制 {int(duration_sec)} 秒试音…"

        def _worker():
            time.sleep(duration_sec)
            with self._lock:
                self._loopback_active = False
                samples = list(self._loopback_pcm)
                self._loopback_session = None
                self._loopback_pcm.clear()
            if not samples:
                with self._lock:
                    self._loopback_status = "未收到设备声音，请确认设备在线后重试"
                return
            _, dbfs = compute_pcm_bars(samples)
            # Kept in memory only; played as raw int16 so numpy is not required.
            pcm = struct.pack(f"<{len(samples)}h", *samples)
            secs = len(samples) / SAMPLE_RATE
            with self._lock:
                self._loopback_status = f"试音完成：峰值 {dbfs} dBFS · 正在电脑回放 ({secs:.1f}s)"
            try:
                import sounddevice as sd

                with sd.RawOutputStream(samplerate=SAMPLE_RATE, channels=1, dtype="int16") as stream:
                    stream.write(pcm)
                with self._lock:
                    self._loopback_status = f"试音完成：峰值 {dbfs} dBFS · 已在电脑回放 ({secs:.1f}s)"
            except Exception as exc:
                with self._lock:
                    self._loopback_status = f"试音完成：峰值 {dbfs} dBFS · 电脑回放失败：{exc}"

        threading.Thread(target=_worker, name="voice-loopback", daemon=True).start()
        return {"ok": True}

    def live_level(self) -> tuple[bool, float]:
        """(speaking, 0..1 level) for the desktop pet's lip-sync.

        Plays back the 20 ms envelope ~80 ms behind real time so the mouth follows
        syllables smoothly even though audio arrives in 100 ms blocks.
        """
        recording = self._recording and self._enabled
        if not recording:
            return False, 0.0
        t = time.monotonic() - 0.08
        level = 0.0
        for ts, lv in reversed(self._env):
            if ts <= t:
                level = lv if t - ts < 0.25 else 0.0
                break
        return True, level

    def snapshot(self) -> dict[str, Any]:
        now = time.monotonic()
        with self._lock:
            linked = self._enabled and self._device_addr is not None and (now - self._last_rx_ts) < LINK_TIMEOUT_SEC
            dur = (now - self._rec_started_ts) if self._recording else self._duration_s
            sink_ready = self._sink.ready if self._sink else False
            sink_err = self._sink.error if self._sink else ""
            # Decay bars smoothly while idle
            if not self._recording:
                self._bars = [max(0.05, b * 0.82) for b in self._bars]
            return {
                "enabled": self._enabled,
                "linked": linked,
                "device_ip": self._device_addr[0] if self._device_addr else "",
                "recording": self._recording,
                "ime_mic_settling": self._owns_injection or now - self._injection_released_at < 0.6,
                "duration_s": round(dur, 1),
                "packets_rx": self._packets_rx,
                "packets_missed": self._packets_missed,
                "device_drops": self._device_drops,
                "bars": list(self._bars),
                "peak_dbfs": self._peak_dbfs,
                "cable_ready": sink_ready,
                "cable_error": sink_err,
                "concealed_blocks": self._concealed_blocks,
                "late_blocks": self._late_blocks,
                "pop_muted_ms": round(self._conditioner.pop_muted_ms, 1),
                "agc_gain_db": round(self._agc.gain_db, 1) if self._agc.enabled else None,
                "jitter": self._sink.stats() if self._sink else {},
                "bind_error": self._bind_error,
                "paired_voice": self._session is not None,
                "loopback_active": self._loopback_active and self._loopback_session is self._session,
                "loopback_status": self._loopback_status,
                "config": dict(self._config),
                "events": list(self._recent_events),
            }

    def _build_pc_status_packet(self) -> bytes:
        with self._lock:
            audio_ready = bool(self._sink and self._sink.ready) if self._config["voice_mode"] == "cable" else True
            hotkey_ready = bool(self._injector and self._injector._keys)
        return bytes([TYPE_EVENT]) + (
            json.dumps({"type": "pc.status", "audioReady": audio_ready, "hotkeyReady": hotkey_ready}) + "\n"
        ).encode("utf-8")

    def _run_thread(self) -> None:
        beacon_payload = bytes([TYPE_BEACON]) + json.dumps({"v": 1, "role": "pc", "port": VOICE_UDP_PORT}).encode("utf-8")
        next_beacon = 0.0
        next_status = 0.0

        while self._running and self._thread is threading.current_thread():
            if not self._enabled:
                time.sleep(0.25)
                continue

            if self._sock is None:
                try:
                    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                    if platform.system() != "Windows":
                        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    sock.bind(("0.0.0.0", VOICE_UDP_PORT))
                    sock.settimeout(0.02)
                    with self._lock:
                        if self._thread is not threading.current_thread() or not self._running:
                            sock.close()
                            return
                        self._sock = sock
                    self._bind_error = ""
                except OSError as exc:
                    self._bind_error = f"UDP {VOICE_UDP_PORT} 端口被占用: {exc}"
                    time.sleep(2.0)
                    continue

            sock = self._sock
            if sock is None:
                continue

            now = time.monotonic()
            with self._lock:
                self._sync_session(now)
                session = self._session
                if session and now >= next_beacon:
                    next_beacon = now + 1.0
                    self._send_voice(beacon_payload, (session.ip, VOICE_UDP_PORT))

            # 2. Send 1 Hz pc.status heartbeat when linked
            peer = self._device_addr
            if peer and (now - self._last_rx_ts) < LINK_TIMEOUT_SEC and now >= next_status:
                next_status = now + 1.0
                status_pkt = self._build_pc_status_packet()
                try:
                    self._send_voice(status_pkt, peer)
                except OSError:
                    pass

            # Studio routes the key using device status, including immediately after an app switch.
            if session and self._config["pc_ptt"] and not self._owns_injection:
                self._poll_pc_hotkey(now, peer)

            # 4. Drain incoming packets
            for _ in range(16):
                try:
                    data, src = sock.recvfrom(2048)
                except socket.timeout:
                    break
                except OSError:
                    break
                with self._lock:
                    if not self._running or sock is not self._sock:
                        return
                    self._sync_session(time.monotonic())
                    if self._session:
                        self._receive_voice(data, src)

    def _release_pc_key(self) -> None:
        if self._last_pc_ptt_tx and self._pc_ptt_cb:
            self._pc_ptt_cb(False)
        self._last_pc_ptt_tx = 0.0

    def _poll_pc_hotkey(self, now: float, peer: tuple[str, int] | None) -> None:
        if now < self._inject_guard_until:
            # Our own injected hotkey is still echoing on the keyboard queue.
            self._pc_watcher.reset()
            return
        active = self._pc_watcher.poll(now)
        if active is None or (active and now - self._last_pc_ptt_tx < 0.48):
            return
        self._last_pc_ptt_tx = now if active else 0.0
        if self._pc_ptt_cb is not None:
            self._pc_ptt_cb(active)
        elif peer is not None and now - self._last_rx_ts < LINK_TIMEOUT_SEC:
            self._send_pc_ptt(peer, active)
            if not active:
                self._send_pc_ptt(peer, False)

    def _receive_voice(self, packet: bytes, src: tuple[str, int]) -> None:
        data = self._session.open(src[0], packet) if self._session else b""
        if not data or data[0] not in (TYPE_PING, TYPE_AUDIO, TYPE_EVENT):
            return
        # Only the foreground voice app listens for PC commands. Background
        # capture has an ephemeral source port and is controlled by signed RPC.
        if src[1] == VOICE_UDP_PORT:
            self._device_addr = src
            self._last_rx_ts = time.monotonic()
        if data[0] == TYPE_EVENT:
            self._handle_event(data[1:], src)
        elif data[0] == TYPE_AUDIO:
            self._handle_audio(data[1:], src)

    def _send_voice(self, packet: bytes, peer: tuple[str, int]) -> bool:
        with self._lock:
            session = self._voice_session()
            if not self._enabled or not self._sock or not session or session is not self._session or peer[0] != session.ip:
                return False
            try:
                self._sock.sendto(session.seal(packet), peer)
                return True
            except OSError:
                return False

    def _send_pc_ptt(self, peer: tuple[str, int], active: bool) -> bool:
        pkt = bytes([TYPE_EVENT]) + (json.dumps({"type": "pc.ptt", "active": active}) + "\n").encode("utf-8")
        with self._lock:
            sent = self._send_voice(pkt, peer)
            if sent:
                self._pc_ptt_session = active
            return sent

    def _start_recording(self, peer: tuple[str, int] | None, source: str, inject: bool, message: str) -> None:
        self._resume_capture = None
        self._record_peer = peer
        self._record_source = source
        if not self._recording:
            self._begin_audio_session()
            self._recording = True
            self._rec_started_ts = time.monotonic()
            self._last_audio_ts = 0.0
            self._recent_events.appendleft({"time": time.strftime("%H:%M:%S"), "text": message})
        if inject and self._can_inject_keys() and not self._pc_ptt_session and not self._owns_injection:
            self._owns_injection = True
            self._injector.start()
            self._inject_guard_until = time.monotonic() + INJECT_GUARD_SEC

    def _can_inject_keys(self) -> bool:
        return self._config["voice_mode"] == "cable" and bool(self._config["inject_enabled"])

    def _handle_event(self, payload: bytes, peer_addr: tuple[str, int] | None = None) -> None:
        try:
            text = payload.decode("utf-8", errors="ignore").strip()
            for line in text.splitlines():
                if not line:
                    continue
                ev = json.loads(line)
                etype = ev.get("type") or ev.get("event")
                if etype == "device.hello":
                    with self._lock:
                        self._resume_capture = None
                        self._pc_ptt_session = False
                        peer = self._device_addr
                        sock = self._sock
                    if sock is not None and peer is not None:
                        try:
                            self._send_voice(self._build_pc_status_packet(), peer)
                            time_pkt = bytes([TYPE_EVENT]) + (
                                json.dumps({"type": "time.set", "epoch": int(time.time())}) + "\n"
                            ).encode("utf-8")
                            self._send_voice(time_pkt, peer)
                        except OSError:
                            pass
                elif etype == "voice.start":
                    inject_flag = bool(ev.get("inject", True))
                    source = str(ev.get("source") or "")
                    if source == "bg_mic":
                        ev_text = "无线麦自动后台收音开始"
                    elif source == "hw_ptt":
                        ev_text = f"首页长按说话 ({self._config['hotkey_key']})"
                    else:
                        ev_text = f"设备开始录音 ({self._config['hotkey_key']} · {self._config['hotkey_mode']})"
                    with self._lock:
                        if not self._enabled:
                            continue
                        self._start_recording(peer_addr, source, inject_flag, ev_text)
                elif etype == "voice.latch":
                    # AUTO mode: the device decided this was a short press. Release
                    # the held key now so the target app sees a tap, not a hold.
                    with self._lock:
                        if self._owns_injection:
                            self._injector.stop()
                            self._owns_injection = False
                            self._latch_session = True
                            self._inject_guard_until = time.monotonic() + INJECT_GUARD_SEC
                elif etype == "voice.end":
                    with self._lock:
                        self._finish_recording("语音结束")
                elif etype == "status" and "drop" in ev:
                    with self._lock:
                        self._device_drops = int(ev.get("drop") or 0)
                elif etype == "key.action" and ev.get("action") == "enter":
                    if self._can_inject_keys():
                        self._injector.click_enter()
                        self._inject_guard_until = time.monotonic() + INJECT_GUARD_SEC
        except Exception:
            pass

    def _begin_audio_session(self) -> None:
        """Resets per-session DSP: pop gate, high-pass state, sequence and jitter buffer."""
        with self._lock:
            self._conditioner.reset()
            self._last_seq = None
            self._last_block = None
            sink = self._sink
        if sink:
            sink.begin_session()

    def _handle_audio(self, payload: bytes, peer_addr: tuple[str, int] | None = None) -> None:
        if len(payload) < 2 + ADPCM_BLOCK_BYTES:
            return
        seq = payload[0]
        now = time.monotonic()
        raw = decode_adpcm_block(payload[2 : 2 + ADPCM_BLOCK_BYTES])
        if not raw:
            return
        # A timeout releases the shortcut. Only audio from the source of the
        # authenticated start can re-arm it while that capture is outstanding.
        if self._resume_capture and self._resume_capture[0] == peer_addr:
            _, source, inject = self._resume_capture
            self._start_recording(peer_addr, source, inject, "收音已恢复")
        if self._last_audio_ts and now - self._last_audio_ts > SESSION_GAP_SEC:
            self._begin_audio_session()  # voice.start lost or a new lease after a pause
        self._last_audio_ts = now
        conceal: list[int] = []
        with self._lock:
            if self._last_seq is not None:
                delta = (seq - self._last_seq) & 0xFF
                if delta == 0 or delta >= 128:
                    self._late_blocks += 1  # duplicate or late: its slot was already played
                    return
                miss = delta - 1
                if miss > 0:
                    self._packets_missed += miss
                    if miss <= MAX_CONCEAL_BLOCKS:
                        conceal = conceal_blocks(self._last_block, miss, ADPCM_BLOCK_SAMPLES)
                        self._concealed_blocks += miss
            self._last_seq = seq
            self._packets_rx += 1
            samples = self._agc.process(self._conditioner.process(raw))
            self._last_block = samples
        bars, dbfs = compute_pcm_bars(samples)
        # 20 ms loudness envelope for the pet's mouth (RMS, -55..-18 dBFS -> 0..1)
        base = max(now, self._env[-1][0] + 0.02) if self._env else now
        for i in range(0, len(samples), 320):
            seg = samples[i:i + 320]
            rms = math.sqrt(sum(v * v for v in seg) / max(1, len(seg)))
            db = 20 * math.log10(max(rms, 1) / 32768)
            self._env.append((base + (i // 320) * 0.02, max(0.0, min(1.0, (db + 55) / 37))))
        with self._lock:
            self._bars = bars
            self._peak_dbfs = dbfs
            if self._loopback_active and self._loopback_session is self._session:
                self._loopback_pcm.extend(conceal)
                self._loopback_pcm.extend(samples)
        if self._sink and self._config["voice_mode"] == "cable":
            if conceal:
                self._sink.write_samples(conceal)
            self._sink.write_samples(samples)
