"""Rongrong (绒绒): a small desktop kitten that pops up while you talk into AI Passport or type.

* The kitten is drawn live every frame (pet_sim.CatSim physics + pet_paint.CatPainter on
  Windows GDI+): an original ginger-and-white kitten with a spine-based body, spring paws
  and a swaying tail. Voice is the highlight - see pet_sim for the speech-bubble effect.
* PetBrain is a pure state machine (no OS calls) deciding when to show which mood.
* DesktopPet (Windows) owns a per-pixel-alpha, click-through, top-most, non-activating
  layered window. Its 3D keyboard uses transient virtual-key events for keycap animation.
  The GDI+ fallback uses only press timing.
"""

from __future__ import annotations

from collections import deque
import json
import math
import os
import queue
from pathlib import Path
import random
import subprocess
import sys
import threading
import time
from typing import Any, Callable

from pet_sim import CatSim


def _overlay_command(page_url: str) -> list[str] | None:
    if getattr(sys, "frozen", False):
        return [sys.executable, "--pet-overlay", "--url", page_url]
    overlay_script = Path(__file__).resolve().parent / "pet_overlay.py"
    if not overlay_script.is_file():
        return None
    return [sys.executable, str(overlay_script), "--url", page_url]


# ----------------------------------------------------------------------------- brain

class PetBrain:
    """Decides visibility and pose from voice activity and key-press timing. Pure / testable."""

    ENTER_S = 0.55
    BYE_S = 1.25
    TYPE_START_KEYS = 3          # presses within TYPE_WINDOW_S to pop up for typing
    TYPE_WINDOW_S = 1.5
    TYPE_LINGER_S = 3.5
    VOICE_LINGER_S = 1.2

    def __init__(self, on_voice: bool = True, on_typing: bool = True, seed: int | None = None) -> None:
        self.on_voice = on_voice
        self.on_typing = on_typing
        self.phase = "hidden"  # hidden | enter | active | bye
        self.mode = "idle"
        self._phase_t = 0.0
        self._keys: deque[float] = deque(maxlen=64)
        self._last_key = -1e9
        self._last_voice = -1e9
        self._level = 0.0
        self._paw = 1
        self._key_idx = -1
        self._rng = random.Random(seed)
        self._next_blink = 0.0
        self._blink_t = -1.0
        self._next_twitch = 3.0
        self._twitch_t = -1.0
        self._bye_kb = 0

    def key_pressed(self, now: float) -> None:
        self._keys.append(now)
        self._last_key = now
        self._paw = 2 if self._paw == 1 else 1
        self._key_idx = self._rng.randrange(12)

    def _typing_burst(self, now: float) -> bool:
        return sum(1 for t in self._keys if now - t <= self.TYPE_WINDOW_S) >= self.TYPE_START_KEYS

    def tick(self, now: float, voice_active: bool, voice_level: float) -> dict[str, Any] | None:
        """Returns frame parameters, or None while hidden."""
        voice_active = voice_active and self.on_voice
        if voice_active:
            self._last_voice = now
        target = (voice_level if voice_active else 0.0)
        self._level += (target - self._level) * (0.6 if target > self._level else 0.25)

        voice_want = now - self._last_voice <= self.VOICE_LINGER_S
        typing_want = self.on_typing and (now - self._last_key <= self.TYPE_LINGER_S)
        typing_start = self.on_typing and self._typing_burst(now)
        if voice_want:
            want_mode = "listen"
        elif typing_want and (self.phase in ("enter", "active") or typing_start):
            want_mode = "type"
        else:
            want_mode = None

        if self.phase == "hidden":
            if want_mode:
                self.phase, self._phase_t, self.mode = "enter", now, want_mode
            else:
                return None
        elif self.phase == "bye":
            if want_mode:
                self.phase, self._phase_t, self.mode = "enter", now, want_mode
            elif now - self._phase_t >= self.BYE_S:
                self.phase = "hidden"
                return None
        else:
            if want_mode:
                self.mode = want_mode
            else:
                self._bye_kb = 1 if self.mode == "type" else 0
                self.phase, self._phase_t, self.mode = "bye", now, "bye"
        if self.phase == "enter" and now - self._phase_t >= self.ENTER_S:
            self.phase = "active"

        # appear / leave scale with a little overshoot
        pop = 10
        if self.phase == "enter":
            x = min(1.0, (now - self._phase_t) / self.ENTER_S)
            pop = int(round(10 * min(1.0, x * 1.15 if x < 0.8 else 1.0)))
            pop = max(1, pop)
        elif self.phase == "bye":
            x = (now - self._phase_t) / self.BYE_S
            pop = 10 if x < 0.65 else max(0, int(round(10 * (1 - (x - 0.65) / 0.35))))

        # blinking
        if now >= self._next_blink:
            self._blink_t = now
            self._next_blink = now + self._rng.uniform(2.2, 5.0)
        bt = now - self._blink_t
        blink = 0
        if 0 <= bt < 0.16:
            blink = [1, 2, 3, 3, 2, 1][min(5, int(bt / 0.027))]

        mode = self.mode
        mouth = 0
        waves = 0
        paws = 0
        key = -1
        if mode == "listen":
            lvl = self._level
            mouth = 0 if lvl < 0.08 else min(4, 1 + int(lvl * 4))
            waves = 0 if lvl < 0.05 else min(3, 1 + int(lvl * 3))
        elif mode == "type":
            recent = now - self._last_key < 0.12
            paws = self._paw if recent else 0
            key = self._key_idx if recent else -1
            blink = blink if not recent else 0
        if mode == "bye":
            blink = 3 if (now - self._phase_t) % 0.5 < 0.25 else blink  # happy squint while waving

        # ear flick now and then
        if now >= self._next_twitch:
            self._twitch_t = now
            self._next_twitch = now + self._rng.uniform(3.5, 8.0)
        twitch = 1 if 0 <= now - self._twitch_t < 0.18 else 0

        bob = int(round(2.0 * math.sin(now * 2 * math.pi / 2.4)))
        period = 1.1 if mode == "listen" else 2.2
        tail = int(round(2 + 2 * math.sin(now * 2 * math.pi / period) * (1.0 if mode != "listen" else 0.6 + self._level * 0.4)))
        tail = max(0, min(4, tail))
        wave_hand = int(round(2 * math.sin(now * 2 * math.pi / 0.45))) if mode == "bye" else 0
        return {"mode": mode, "pop": pop, "bob": bob, "blink": blink, "mouth": mouth, "paws": paws,
                "tail": tail, "waves": waves, "key": key, "wave_hand": wave_hand, "twitch": twitch,
                "keyboard": self._bye_kb if mode == "bye" else 0}


def level_from_dbfs(dbfs: float) -> float:
    """Maps a block peak (dBFS) to 0..1 for the mouth: -55 dBFS silent .. -12 dBFS loud."""
    return max(0.0, min(1.0, (dbfs + 55.0) / 43.0))


def extract_hardware_mood(device_snap: dict[str, Any] | None) -> dict[str, Any]:
    """Maps a DeviceClient.snapshot() into a lightweight pet hardware-mood state."""
    if not isinstance(device_snap, dict) or not device_snap.get("online"):
        return {"online": False, "hw_mode": "offline", "app_id": -1, "battery": -1, "charging": False}

    st = device_snap.get("status") if isinstance(device_snap.get("status"), dict) else {}
    app_id = int(st.get("app", -1)) if str(st.get("app", "")).lstrip("-").isdigit() else -1
    battery = int(st.get("battery", -1)) if str(st.get("battery", "")).lstrip("-").isdigit() else -1
    charging = bool(st.get("charging", False))

    if app_id in (1, 13, 16, 17):  # radio / netease / podcast / audiobook
        hw_mode = "media"
    elif app_id == 12:  # pomodoro
        hw_mode = "pomodoro"
    elif 0 <= battery <= 20 and not charging:
        hw_mode = "low_battery"
    elif charging:
        hw_mode = "charging"
    else:
        hw_mode = "normal"

    return {
        "online": True,
        "hw_mode": hw_mode,
        "app_id": app_id,
        "battery": battery,
        "charging": charging,
    }


# ----------------------------------------------------------------------------- Windows window

CHARACTER_SKINS: dict[str, tuple[str, ...]] = {
    "rongrong": ("calico", "ginger", "blue", "ragdoll"),
    "shiba": ("red", "black", "cream", "sesame"),
    "rabbit": ("cream", "cocoa", "mist", "peach"),
    "penguin": ("midnight", "ice", "plum", "silver"),
    "xiaozhi": ("cyber", "snow", "amber", "sakura"),
    "redpanda": ("maple", "cream", "matcha", "berry"),
    "duck": ("snow", "butter", "peach", "mallard"),
    "ghost": ("milk", "taro", "soda", "peach"),
}

DEFAULT_PET_NAMES: dict[str, str] = {
    "rongrong": "绒绒",
    "shiba": "豆柴",
    "rabbit": "棉棉",
    "penguin": "极光",
    "xiaozhi": "小智",
    "redpanda": "团团",
    "duck": "啵啵",
    "ghost": "云团",
}


TREAT_EVERY_KEYS = 300   # real key presses per treat in the jar
TREAT_MAX = 9
HOTKEY_LABEL = "Ctrl+Alt+P"
_SHELL_WINDOW_CLASSES = ("Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd")


def covers_monitor(win: tuple[int, int, int, int], mon: tuple[int, int, int, int]) -> bool:
    """True if window rect (l, t, r, b) fully covers the monitor rect."""
    return win[0] <= mon[0] and win[1] <= mon[1] and win[2] >= mon[2] and win[3] >= mon[3]


def is_fullscreen_app(win: tuple[int, int, int, int], mon: tuple[int, int, int, int],
                      class_name: str, maximized_with_caption: bool) -> bool:
    """A game / F11 browser / video player covering the whole screen (not the desktop, not a plain
    maximized window on an auto-hide taskbar)."""
    if class_name in _SHELL_WINDOW_CLASSES or maximized_with_caption:
        return False
    return covers_monitor(win, mon)


def _sanitize_pet_name(raw: Any) -> str:
    txt = str(raw or "")
    txt = "".join(ch for ch in txt if ord(ch) >= 32 and ord(ch) != 127)
    return txt.strip()[:16]


class DesktopPet:
    """Owns the pet thread. voice_source() -> (active: bool, level 0..1)."""

    def __init__(
        self,
        voice_source: Callable[[], tuple[bool, float]],
        config: dict[str, Any] | None = None,
        device_source: Callable[[], dict[str, Any]] | None = None,
        on_config_change: Callable[[dict[str, Any]], None] | None = None,
        page_url: str = "",
        on_open_settings: Callable[[], None] | None = None,
    ) -> None:
        self._voice_source = voice_source
        self._device_source = device_source
        self._on_config_change = on_config_change
        self._on_open_settings = on_open_settings
        self._page_url = page_url
        self.config: dict[str, Any] = {
            "enabled": True,
            "on_voice": True,
            "on_typing": True,
            "corner": "right",
            "character": "rongrong",
            "cat_skin": "calico",
            "skins": {k: v[0] for k, v in CHARACTER_SKINS.items()},
            "pet_names": {},
            "display_mode": "always",
            "scale": 1.0,
            "sound": True,
            "idle_fidgets": True,
            "click_through": False,
            "hardware_sync": True,
            "hotkey": True,
            "privacy_guard": True,
            "fullscreen_hide": True,
            "treats": 0,
            "double_click_action": "trick",
            "custom_pos": None,
        }
        self.brain = PetBrain(self.config["on_voice"], self.config["on_typing"])
        self.sim = CatSim()
        self._thread: threading.Thread | None = None
        self._stop = threading.Event()
        self._preview_until = 0.0
        self._pending_keys = 0
        self._pending_vk_events: deque[dict[str, Any]] = deque(maxlen=32)
        self._pending_actions: deque[str] = deque(maxlen=16)
        self._lock = threading.Lock()
        self._was_online: bool | None = None
        self._treat_keys = 0
        self._notify_pending = False
        self.privacy = False        # focus is in a password field: cover eyes, forward no keys
        self.fullscreen = False     # a fullscreen app/game is in front: hide and unhook
        self.hotkey_ok: bool | None = None
        self.renderer_mode = "gdip"
        self.error = ""
        self.supported = sys.platform == "win32"
        if config:
            self.update_config(config, notify=False)

    def set_page_url(self, url: str) -> None:
        self._page_url = str(url or "")

    def set_open_settings_cb(self, cb: Callable[[], None] | None) -> None:
        self._on_open_settings = cb

    def update_config(self, patch: dict[str, Any], notify: bool = False) -> dict[str, Any]:
        with self._lock:
            for k in ("enabled", "on_voice", "on_typing", "sound", "idle_fidgets", "click_through", "hardware_sync",
                      "hotkey", "privacy_guard", "fullscreen_hide"):
                if k in patch:
                    self.config[k] = bool(patch[k])
            if not self.config["enabled"] or not self.config["on_typing"]:
                self._pending_vk_events.clear()
                self._pending_keys = 0
            if not self.config["privacy_guard"]:
                self.privacy = False
        if "treats" in patch:
            try:
                self.config["treats"] = max(0, min(TREAT_MAX, int(patch["treats"])))
            except (TypeError, ValueError):
                pass
        if not self.config.get("fullscreen_hide", True):
            self.fullscreen = False
        if patch.get("corner") in ("right", "left"):
            self.config["corner"] = patch["corner"]
            if "custom_pos" not in patch:
                self.config["custom_pos"] = None
        if patch.get("character") in CHARACTER_SKINS:
            self.config["character"] = patch["character"]
        elif patch.get("character") is not None and self.config.get("character") not in CHARACTER_SKINS:
            self.config["character"] = "rongrong"
        if self.config.get("character") not in CHARACTER_SKINS:
            self.config["character"] = "rongrong"
        cur_char = str(self.config.get("character") or "rongrong")
        skins = dict(self.config.get("skins") or {k: v[0] for k, v in CHARACTER_SKINS.items()})
        if isinstance(patch.get("skins"), dict):
            for cid, sid in patch["skins"].items():
                if cid in CHARACTER_SKINS and sid in CHARACTER_SKINS[cid]:
                    skins[cid] = sid
        if patch.get("cat_skin") in CHARACTER_SKINS["rongrong"]:
            skins["rongrong"] = patch["cat_skin"]
        if patch.get("skin") in CHARACTER_SKINS.get(cur_char, ()):
            skins[cur_char] = patch["skin"]
        self.config["skins"] = skins
        self.config["cat_skin"] = skins.get("rongrong", "calico")

        pet_names = dict(self.config.get("pet_names") or {})
        if isinstance(patch.get("pet_names"), dict):
            for cid, raw_name in patch["pet_names"].items():
                if cid in CHARACTER_SKINS:
                    clean = _sanitize_pet_name(raw_name)
                    if clean:
                        pet_names[cid] = clean
                    else:
                        pet_names.pop(cid, None)
        if "pet_name" in patch:
            clean = _sanitize_pet_name(patch["pet_name"])
            if clean:
                pet_names[cur_char] = clean
            else:
                pet_names.pop(cur_char, None)
        self.config["pet_names"] = pet_names
        if patch.get("display_mode") in ("always", "peek", "smart"):
            self.config["display_mode"] = patch["display_mode"]
        if patch.get("double_click_action") in ("trick", "feed", "peek", "pet"):
            self.config["double_click_action"] = patch["double_click_action"]
        if "scale" in patch:
            try:
                sc = float(patch["scale"])
                self.config["scale"] = round(max(0.7, min(1.4, sc)), 2)
            except (TypeError, ValueError):
                pass
        if "custom_pos" in patch:
            cp = patch["custom_pos"]
            if cp is None:
                self.config["custom_pos"] = None
            elif isinstance(cp, (list, tuple)) and len(cp) == 2:
                try:
                    self.config["custom_pos"] = [int(cp[0]), int(cp[1])]
                except (TypeError, ValueError):
                    pass
        self.brain.on_voice = self.config["on_voice"]
        self.brain.on_typing = self.config["on_typing"]
        if notify and self._on_config_change is not None:
            try:
                self._on_config_change(dict(self.config))
            except Exception:
                pass
        return dict(self.config)

    def start(self) -> None:
        if not self.supported or (self._thread and self._thread.is_alive()):
            return
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="desktop-pet", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()

    def snapshot(self) -> dict[str, Any]:
        return {
            "supported": self.supported,
            "config": dict(self.config),
            "visible": self.brain.phase != "hidden" or (self.config.get("enabled") and self.config.get("display_mode") != "smart"),
            "mode": self.brain.mode,
            "renderer": self.renderer_mode,
            "error": self.error,
            "treats": int(self.config.get("treats", 0)),
            "treat_every": TREAT_EVERY_KEYS,
            "treat_left": self.treat_keys_left(),
            "privacy": self.privacy,
            "fullscreen_paused": self.fullscreen,
            "hotkey": HOTKEY_LABEL,
            "hotkey_ok": self.hotkey_ok,
        }

    def toggle_enabled(self) -> bool:
        """Show/hide the pet (global hotkey, tray menu). Persisted like any other setting."""
        nxt = not self.config.get("enabled", True)
        self.update_config({"enabled": nxt}, notify=True)
        return nxt

    def treat_keys_left(self) -> int:
        return max(1, TREAT_EVERY_KEYS - self._treat_keys)

    def _count_treat_key_locked(self) -> None:
        if int(self.config.get("treats", 0)) >= TREAT_MAX:
            self._treat_keys = 0
            return
        self._treat_keys += 1
        if self._treat_keys >= TREAT_EVERY_KEYS:
            # Runs inside the LL keyboard hook: no disk I/O here, the pet loop persists it.
            self._treat_keys = 0
            self.config["treats"] = int(self.config.get("treats", 0)) + 1
            self._pending_actions.append("treat_earned")
            self._notify_pending = True

    def _flush_notify(self) -> None:
        if self._notify_pending:
            self._notify_pending = False
            self.update_config({}, notify=True)

    def feed(self) -> bool:
        """Takes one treat out of the jar and lets the pet eat it."""
        with self._lock:
            have = int(self.config.get("treats", 0))
            if have <= 0:
                return False
            self.config["treats"] = have - 1
            self._pending_actions.append("eat")
        self.update_config({}, notify=True)
        return True

    def set_privacy(self, on: bool) -> None:
        with self._lock:
            self.privacy = bool(on) and bool(self.config.get("privacy_guard", True))
            if self.privacy:
                self._pending_vk_events.clear()
                self._pending_keys = 0

    def trigger_action(self, action: str) -> bool:
        act = str(action or "").strip().lower()
        if act not in ("pet", "happy", "laugh", "boop", "curious", "sleep", "dizzy", "angry", "preview", "feed", "signature", "trick", "firefly"):
            return False
        if act in ("signature", "trick", "firefly") and (not self.config.get("enabled") or self.renderer_mode != "3d" or self.fullscreen or self.privacy):
            return False
        if act == "preview":
            self.preview()
            return True
        if act == "feed":
            return self.feed()
        with self._lock:
            self._pending_actions.append(act)
        return True

    # -- preview script: talk, pause ("..."), talk, then type, then leave
    PREVIEW_S = 9.0

    def preview(self, seconds: float | None = None) -> None:
        self._preview_until = time.monotonic() + (seconds or self.PREVIEW_S)

    def _preview_input(self, now: float) -> tuple[bool, float] | None:
        left = self._preview_until - now
        if left <= 0:
            return None
        e = self.PREVIEW_S - left
        if e < 5.0:
            talking = e < 1.6 or e >= 2.6
            syllable = max(0.0, math.sin(e * 2 * math.pi * 4.2)) ** 0.7
            return True, (0.22 + 0.68 * syllable) if talking else 0.0
        if left > 0.6 and now - getattr(self, "_preview_key", 0.0) > 0.13:
            self._preview_key = now
            demo_vks = (0x46, 0x4A, 0x44, 0x4B, 0x53, 0x4C, 0x20, 0x0D)
            idx = int(getattr(self, "_preview_idx", 0))
            self._preview_idx = idx + 1
            vk = demo_vks[idx % len(demo_vks)]
            self.on_key(now, vk=vk, down=True)
            self.on_key(now, vk=vk, down=False)
        return False, 0.0

    def on_key(self, now: float, vk: int = 0, down: bool = True, *,
               shift: bool = False, caps: bool = False, shortcut: bool = False) -> None:
        """Drive the paws and local keycap labels from the physical key event."""
        with self._lock:
            if self.privacy or self.fullscreen or not self.config["enabled"] or not self.config["on_typing"]:
                return
            if down:
                self.brain.key_pressed(now)
                self.sim.key(now)
                if not self._preview_until or now >= self._preview_until:
                    self._count_treat_key_locked()
                self._pending_keys = min(8, self._pending_keys + 1)
            if vk:
                event = {"vk": int(vk), "down": down}
                if down and shortcut:
                    event["shortcut"] = True
                elif down:
                    if shift:
                        event["shift"] = True
                    if caps:
                        event["caps"] = True
                self._pending_vk_events.append(event)

    def _pop_inputs(self) -> tuple[int, list[str]]:
        with self._lock:
            keys = self._pending_keys
            self._pending_keys = 0
            acts = list(self._pending_actions)
            self._pending_actions.clear()
        return keys, acts

    def _pop_vk_events(self) -> list[dict[str, Any]]:
        with self._lock:
            evts = list(self._pending_vk_events)
            self._pending_vk_events.clear()
        return evts

    def _hw_mood(self) -> str:
        if not self.config.get("hardware_sync", True) or self._device_source is None:
            return "normal"
        try:
            snap = self._device_source()
        except Exception:
            return "normal"
        info = extract_hardware_mood(snap)
        online = bool(info["online"])
        if self._was_online is False and online:
            self._was_online = True
            return "online_greet"
        self._was_online = online
        return str(info["hw_mode"])

    def _run(self) -> None:
        if self._page_url:
            try:
                if _Win3DOverlayBridge(self).run():
                    return
            except Exception as exc:
                self.error = f"3D fallback ({type(exc).__name__}): {exc}"
        try:
            self.renderer_mode = "gdip"
            _WinLayeredPet(self).loop()
        except Exception as exc:  # never take Studio down because of the pet
            self.error = f"{type(exc).__name__}: {exc}"


class _Win32PetControls:
    """Global show/hide hotkey (Ctrl+Alt+P) and fullscreen-app detection for the pet thread.

    RegisterHotKey(NULL, ...) posts WM_HOTKEY to the calling thread's queue, so the owning loop
    must call handle_msg() on each message it peeks.
    """

    WM_HOTKEY = 0x0312
    HOTKEY_ID = 0x5051
    MOD_ALT, MOD_CONTROL, MOD_NOREPEAT = 0x0001, 0x0002, 0x4000
    VK_P = 0x50

    def __init__(self, owner: DesktopPet) -> None:
        import ctypes
        from ctypes import wintypes

        self.o = owner
        self.ct = ctypes
        self.wt = wintypes
        u = ctypes.WinDLL("user32", use_last_error=True)
        self.u = u

        class MONITORINFO(ctypes.Structure):
            _fields_ = [("cbSize", wintypes.DWORD), ("rcMonitor", wintypes.RECT), ("rcWork", wintypes.RECT),
                        ("dwFlags", wintypes.DWORD)]

        self.MONITORINFO = MONITORINFO
        u.RegisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.UINT, wintypes.UINT]
        u.UnregisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int]
        u.GetForegroundWindow.restype = wintypes.HWND
        u.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        u.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
        u.MonitorFromWindow.restype = wintypes.HMONITOR
        u.MonitorFromWindow.argtypes = [wintypes.HWND, wintypes.DWORD]
        u.GetMonitorInfoW.argtypes = [wintypes.HMONITOR, ctypes.POINTER(MONITORINFO)]
        u.IsZoomed.argtypes = [wintypes.HWND]
        u.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
        u.GetWindowLongW.restype = ctypes.c_long
        self.registered = False
        self._last_fs_t = 0.0

    def sync_hotkey(self) -> None:
        want = bool(self.o.config.get("hotkey", True))
        if want and not self.registered:
            mods = self.MOD_CONTROL | self.MOD_ALT | self.MOD_NOREPEAT
            self.registered = bool(self.u.RegisterHotKey(None, self.HOTKEY_ID, mods, self.VK_P))
            self.o.hotkey_ok = self.registered  # False: another app already owns Ctrl+Alt+P
        elif not want and self.registered:
            self.u.UnregisterHotKey(None, self.HOTKEY_ID)
            self.registered = False
            self.o.hotkey_ok = None
        elif not want:
            self.o.hotkey_ok = None

    def handle_msg(self, msg: Any) -> bool:
        """Returns True if the message was our hotkey (already handled)."""
        if msg.message == self.WM_HOTKEY and msg.wParam == self.HOTKEY_ID:
            self.o.toggle_enabled()
            return True
        return False

    def poll_fullscreen(self, now: float) -> None:
        if now - self._last_fs_t < 1.0:
            return
        self._last_fs_t = now
        if not self.o.config.get("fullscreen_hide", True):
            self.o.fullscreen = False
            return
        ct, wt, u = self.ct, self.wt, self.u
        try:
            hwnd = u.GetForegroundWindow()
            if not hwnd:
                self.o.fullscreen = False
                return
            buf = ct.create_unicode_buffer(64)
            u.GetClassNameW(hwnd, buf, 64)
            rc = wt.RECT()
            u.GetWindowRect(hwnd, ct.byref(rc))
            mi = self.MONITORINFO()
            mi.cbSize = ct.sizeof(self.MONITORINFO)
            u.GetMonitorInfoW(u.MonitorFromWindow(hwnd, 2), ct.byref(mi))
            m = mi.rcMonitor
            caption = (u.GetWindowLongW(hwnd, -16) & 0x00C00000) == 0x00C00000  # WS_CAPTION
            self.o.fullscreen = is_fullscreen_app(
                (rc.left, rc.top, rc.right, rc.bottom), (m.left, m.top, m.right, m.bottom),
                buf.value, bool(u.IsZoomed(hwnd)) and caption,
            )
        except Exception:
            self.o.fullscreen = False

    def close(self) -> None:
        if self.registered:
            self.u.UnregisterHotKey(None, self.HOTKEY_ID)
            self.registered = False


class _Win3DOverlayBridge:
    """Runs the Win32 LL keyboard hook + spawns pet_overlay.py for WebView2 3D rendering."""

    def __init__(self, owner: DesktopPet) -> None:
        self.o = owner
        self.proc: subprocess.Popen[str] | None = None
        self.ready = False
        self.overlay_failed = False
        self.overlay_error = ""
        self._visible = False
        self._last_sent_cfg: dict[str, Any] = {}
        # stdin writes happen on a dedicated thread so a hung overlay never blocks
        # the thread that owns the LL keyboard hook.
        self._out_q: queue.Queue[str | None] = queue.Queue(maxsize=256)
        self._writer: threading.Thread | None = None
        self._writer_dead = False

    def _send(self, payload: dict[str, Any]) -> None:
        if self._writer_dead or not (self.proc and self.proc.stdin and self.proc.poll() is None):
            return
        try:
            self._out_q.put_nowait(json.dumps(payload, ensure_ascii=True) + "\n")
        except queue.Full:
            pass  # overlay not draining: drop rather than stall the hook thread

    def _write_stdin(self) -> None:
        proc = self.proc
        try:
            while True:
                line = self._out_q.get()
                if line is None or proc is None or proc.stdin is None or proc.poll() is not None:
                    break
                proc.stdin.write(line)
                proc.stdin.flush()
        except Exception:
            pass
        finally:
            self._writer_dead = True

    def _stop_writer(self, timeout: float = 1.0) -> None:
        try:
            self._out_q.put_nowait(None)
        except queue.Full:
            # Writer is stuck on a hung overlay; drain so the sentinel fits.
            try:
                while True:
                    self._out_q.get_nowait()
            except queue.Empty:
                pass
            self._out_q.put_nowait(None)
        if self._writer is not None:
            self._writer.join(timeout)

    def _read_stdout(self) -> None:
        assert self.proc is not None and self.proc.stdout is not None
        try:
            for line in self.proc.stdout:
                line = line.strip()
                if not line:
                    continue
                try:
                    msg = json.loads(line)
                except Exception:
                    continue
                kind = msg.get("type")
                if kind == "ready":
                    self.ready = True
                elif kind == "error":
                    self.overlay_error = str(msg.get("error") or "overlay_error")
                    self.overlay_failed = True
                elif kind == "config_patch" and isinstance(msg.get("patch"), dict):
                    self.o.update_config(msg["patch"], notify=True)
                elif kind == "privacy":
                    self.o.set_privacy(bool(msg.get("on")))
                elif kind == "feed":
                    self.o.feed()
                elif kind == "signature":
                    self.o.trigger_action("signature")
                elif kind == "open_settings" and self.o._on_open_settings is not None:
                    try:
                        self.o._on_open_settings()
                    except Exception:
                        pass
        except Exception:
            pass

    def run(self) -> bool:
        cmd = _overlay_command(self.o._page_url)
        if not cmd:
            return False

        creation_flags = getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
            errors="replace",
            creationflags=creation_flags,
        )
        threading.Thread(target=self._read_stdout, name="pet-overlay-out", daemon=True).start()
        self._writer = threading.Thread(target=self._write_stdin, name="pet-overlay-in", daemon=True)
        self._writer.start()

        # Wait briefly for WebView2 readiness before committing; fallback to GDI+ if it errors out
        t_wait = time.monotonic()
        while not self.ready and not self.overlay_failed and (time.monotonic() - t_wait) < 12.0:
            if self.proc.poll() is not None or self.o._stop.is_set():
                break
            time.sleep(0.05)

        if self.overlay_failed or self.proc.poll() is not None or not self.ready:
            err = self.overlay_error or f"exit={self.proc.poll()}"
            self.o.error = f"3D unavailable ({err}), using 2D fallback"
            try:
                self.proc.kill()
            except Exception:
                pass
            self._stop_writer(0.2)
            return False

        self.o.renderer_mode = "3d"
        self.o.error = ""

        # Physical keycaps only. Composed text and the active application's input are never read.
        u = None
        hook = None
        controls = None
        try:
            import ctypes
            from ctypes import wintypes

            u = ctypes.WinDLL("user32", use_last_error=True)
            k = ctypes.WinDLL("kernel32", use_last_error=True)
            LRESULT = ctypes.c_ssize_t
            HOOKPROC = ctypes.WINFUNCTYPE(LRESULT, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM)

            class KBDLLHOOKSTRUCT(ctypes.Structure):
                _fields_ = [
                    ("vkCode", wintypes.DWORD), ("scanCode", wintypes.DWORD), ("flags", wintypes.DWORD),
                    ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.c_size_t),
                ]

            u.SetWindowsHookExW.restype = wintypes.HHOOK
            u.SetWindowsHookExW.argtypes = [ctypes.c_int, HOOKPROC, wintypes.HINSTANCE, wintypes.DWORD]
            u.CallNextHookEx.restype = LRESULT
            u.CallNextHookEx.argtypes = [wintypes.HHOOK, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM]
            u.UnhookWindowsHookEx.argtypes = [wintypes.HHOOK]
            u.GetAsyncKeyState.argtypes = [ctypes.c_int]
            u.GetAsyncKeyState.restype = ctypes.c_short
            u.GetKeyState.argtypes = [ctypes.c_int]
            u.GetKeyState.restype = ctypes.c_short
            u.MsgWaitForMultipleObjects.argtypes = [wintypes.DWORD, ctypes.c_void_p, wintypes.BOOL,
                                                    wintypes.DWORD, wintypes.DWORD]
            k.GetModuleHandleW.restype = wintypes.HMODULE

            def hook_proc(code: int, wparam: int, lparam: int) -> int:
                if code == 0 and wparam in (0x0100, 0x0101, 0x0104, 0x0105):
                    info = ctypes.cast(lparam, ctypes.POINTER(KBDLLHOOKSTRUCT)).contents
                    injected = info.flags & 0x10
                    modifier = info.vkCode in (0x10, 0x11, 0x12, 0x14, 0x5B, 0x5C, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5)
                    if not injected and not modifier and not self.o.privacy:
                        down = wparam in (0x0100, 0x0104)
                        # Low-level hook callbacks run before this key updates async state.
                        # Query only the modifiers already held when the non-modifier key arrives.
                        shortcut = down and (bool(info.flags & 0x20) or any(
                            u.GetAsyncKeyState(mod_vk) & 0x8000 for mod_vk in (0x11, 0x12, 0x5B, 0x5C)
                        ))
                        self.o.on_key(time.monotonic(), vk=int(info.vkCode), down=down, shortcut=shortcut,
                                      shift=down and bool(u.GetAsyncKeyState(0x10) & 0x8000),
                                      caps=down and bool(u.GetKeyState(0x14) & 1))
                return u.CallNextHookEx(None, code, wparam, lparam)

            cb = HOOKPROC(hook_proc)
            hinst = k.GetModuleHandleW(None)
            msg = wintypes.MSG()
            last_hw_t = 0.0
            hw_mode = "normal"
            controls = _Win32PetControls(self.o)
            was_enabled = bool(self.o.config.get("enabled", True))
            bye_until = 0.0
            signature_until = 0.0
            greet_pending = False

            def pump() -> None:
                while u.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
                    if controls.handle_msg(msg):
                        continue
                    u.TranslateMessage(ctypes.byref(msg))
                    u.DispatchMessageW(ctypes.byref(msg))

            while not self.o._stop.is_set() and self.proc.poll() is None:
                if controls is not None:
                    controls.sync_hotkey()
                pump()

                now = time.monotonic()
                controls.poll_fullscreen(now)
                self.o._flush_notify()
                enabled = bool(self.o.config.get("enabled", True))
                if enabled != was_enabled:
                    was_enabled = enabled
                    if not enabled and self._visible:
                        bye_until = now + 1.1  # wave goodbye before the window disappears
                        self._send({"type": "action", "action": "bye"})
                    elif enabled:
                        bye_until = 0.0
                        greet_pending = True

                want_hook = bool(enabled and self.o.config.get("on_typing", True) and not self.o.fullscreen)
                if want_hook and not hook:
                    hook = u.SetWindowsHookExW(13, cb, hinst, 0)
                elif not want_hook and hook:
                    u.UnhookWindowsHookEx(hook)
                    hook = None

                now = time.monotonic()
                fake = self.o._preview_input(now)
                if fake is not None:
                    active, level = fake
                elif self.o.config.get("enabled", True):
                    try:
                        active, level = self.o._voice_source()
                    except Exception:
                        active, level = False, 0.0
                else:
                    active, level = False, 0.0

                params = self.o.brain.tick(now, active, level)
                key_pulse, actions = self.o._pop_inputs()
                if "signature" in actions:
                    signature_until = now + 2.4
                dmode = self.o.config.get("display_mode", "always")
                want_visible = bool(
                    fake is not None
                    or now < bye_until
                    or (enabled and not self.o.fullscreen and (dmode != "smart" or params is not None or now < signature_until))
                )
                if want_visible != self._visible:
                    self._visible = want_visible
                    self._send({"type": "show", "visible": want_visible})
                if greet_pending and self._visible:
                    greet_pending = False
                    actions.append("greet")

                if now - last_hw_t >= 1.0:
                    last_hw_t = now
                    hw_mode = self.o._hw_mood()

                vk_events = self.o._pop_vk_events()
                if not want_visible or self.o.fullscreen:
                    vk_events = []
                    key_pulse = 0
                cfg_now = dict(self.o.config)
                cfg_changed = cfg_now != self._last_sent_cfg
                if cfg_changed:
                    self._last_sent_cfg = cfg_now

                if want_visible or cfg_changed or key_pulse or vk_events or actions:
                    self._send({
                        "type": "state",
                        "voice_active": bool(active and self.o.config.get("on_voice", True)),
                        "voice_level": float(level),
                        "key_pulse": int(key_pulse if self.o.config.get("on_typing", True) else 0),
                        "keys": vk_events,
                        "hw_mode": hw_mode,
                        "treat_left": self.o.treat_keys_left(),
                        "config": cfg_now if cfg_changed else None,
                    })
                    for act in actions:
                        self._send({"type": "action", "action": act})

                # Wait for the next tick while still pumping messages, so LL hook
                # callbacks (every system keystroke) are serviced immediately.
                deadline = time.monotonic() + (0.020 if want_visible else 0.08)
                while not self.o._stop.is_set():
                    remaining_ms = int((deadline - time.monotonic()) * 1000)
                    if remaining_ms <= 0:
                        break
                    u.MsgWaitForMultipleObjects(0, None, False, remaining_ms, 0x04FF)  # QS_ALLINPUT
                    pump()
        finally:
            if controls is not None:
                controls.close()
            if hook and u is not None:
                u.UnhookWindowsHookEx(hook)
            self._send({"type": "quit"})
            self._stop_writer(1.0)
            try:
                self.proc.wait(timeout=1.5)
            except Exception:
                try:
                    self.proc.kill()
                except Exception:
                    pass
        return True


class _WinLayeredPet:
    FPS = 25

    def __init__(self, owner: DesktopPet) -> None:
        import ctypes
        from ctypes import wintypes

        self.o = owner
        self.ct = ctypes
        self.wt = wintypes
        self.user32 = ctypes.WinDLL("user32", use_last_error=True)
        self.gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
        self.kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self._setup_api()
        self.hwnd = None
        self.hook = None
        self.painter = None
        self.w = self.h = 0
        self._shown = False

    def _setup_api(self) -> None:
        ct, wt, u, g, k = self.ct, self.wt, self.user32, self.gdi32, self.kernel32
        self.LRESULT = ct.c_ssize_t
        self.WNDPROC = ct.WINFUNCTYPE(self.LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
        self.HOOKPROC = ct.WINFUNCTYPE(self.LRESULT, ct.c_int, wt.WPARAM, wt.LPARAM)

        class WNDCLASSEXW(ct.Structure):
            _fields_ = [("cbSize", wt.UINT), ("style", wt.UINT), ("lpfnWndProc", self.WNDPROC),
                        ("cbClsExtra", ct.c_int), ("cbWndExtra", ct.c_int), ("hInstance", wt.HINSTANCE),
                        ("hIcon", wt.HICON), ("hCursor", wt.HANDLE), ("hbrBackground", wt.HBRUSH),
                        ("lpszMenuName", wt.LPCWSTR), ("lpszClassName", wt.LPCWSTR), ("hIconSm", wt.HICON)]

        class BLENDFUNCTION(ct.Structure):
            _fields_ = [("BlendOp", ct.c_byte), ("BlendFlags", ct.c_byte),
                        ("SourceConstantAlpha", ct.c_ubyte), ("AlphaFormat", ct.c_byte)]

        class BITMAPINFOHEADER(ct.Structure):
            _fields_ = [("biSize", wt.DWORD), ("biWidth", ct.c_long), ("biHeight", ct.c_long),
                        ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                        ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ct.c_long), ("biYPelsPerMeter", ct.c_long),
                        ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]

        class KBDLLHOOKSTRUCT(ct.Structure):
            _fields_ = [("vkCode", wt.DWORD), ("scanCode", wt.DWORD), ("flags", wt.DWORD),
                        ("time", wt.DWORD), ("dwExtraInfo", ct.c_size_t)]

        class MONITORINFO(ct.Structure):
            _fields_ = [("cbSize", wt.DWORD), ("rcMonitor", wt.RECT), ("rcWork", wt.RECT), ("dwFlags", wt.DWORD)]

        self.WNDCLASSEXW, self.BLENDFUNCTION, self.BITMAPINFOHEADER = WNDCLASSEXW, BLENDFUNCTION, BITMAPINFOHEADER
        self.KBDLLHOOKSTRUCT, self.MONITORINFO = KBDLLHOOKSTRUCT, MONITORINFO
        u.DefWindowProcW.restype = self.LRESULT
        u.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
        u.CreateWindowExW.restype = wt.HWND
        u.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ct.c_int, ct.c_int, ct.c_int,
                                      ct.c_int, wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID]
        u.UpdateLayeredWindow.argtypes = [wt.HWND, wt.HDC, ct.POINTER(wt.POINT), ct.POINTER(wt.SIZE), wt.HDC,
                                          ct.POINTER(wt.POINT), wt.DWORD, ct.POINTER(BLENDFUNCTION), wt.DWORD]
        u.SetWindowsHookExW.restype = wt.HHOOK
        u.SetWindowsHookExW.argtypes = [ct.c_int, self.HOOKPROC, wt.HINSTANCE, wt.DWORD]
        u.CallNextHookEx.restype = self.LRESULT
        u.CallNextHookEx.argtypes = [wt.HHOOK, ct.c_int, wt.WPARAM, wt.LPARAM]
        u.UnhookWindowsHookEx.argtypes = [wt.HHOOK]
        u.GetDC.restype = wt.HDC
        u.GetDC.argtypes = [wt.HWND]
        u.MonitorFromPoint.restype = wt.HMONITOR
        u.MonitorFromPoint.argtypes = [wt.POINT, wt.DWORD]
        u.GetMonitorInfoW.argtypes = [wt.HMONITOR, ct.POINTER(MONITORINFO)]
        u.MsgWaitForMultipleObjects.argtypes = [wt.DWORD, ct.c_void_p, wt.BOOL, wt.DWORD, wt.DWORD]
        u.ShowWindow.argtypes = [wt.HWND, ct.c_int]
        u.DestroyWindow.argtypes = [wt.HWND]
        u.GetDpiForWindow.argtypes = [wt.HWND]
        g.CreateCompatibleDC.restype = wt.HDC
        g.CreateCompatibleDC.argtypes = [wt.HDC]
        g.CreateDIBSection.restype = wt.HBITMAP
        g.CreateDIBSection.argtypes = [wt.HDC, ct.c_void_p, wt.UINT, ct.POINTER(ct.c_void_p), wt.HANDLE, wt.DWORD]
        g.SelectObject.restype = wt.HGDIOBJ
        g.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
        g.DeleteObject.argtypes = [wt.HGDIOBJ]
        g.DeleteDC.argtypes = [wt.HDC]
        k.GetModuleHandleW.restype = wt.HMODULE

    # -- window ---------------------------------------------------------------
    def _create(self) -> None:
        ct, wt, u, g, k = self.ct, self.wt, self.user32, self.gdi32, self.kernel32
        self._wndproc = self.WNDPROC(lambda h, m, w, l: u.DefWindowProcW(h, m, w, l))
        hinst = k.GetModuleHandleW(None)
        wc = self.WNDCLASSEXW()
        wc.cbSize = ct.sizeof(self.WNDCLASSEXW)
        wc.lpfnWndProc = self._wndproc
        wc.hInstance = hinst
        wc.lpszClassName = "PassportStudioPet"
        u.RegisterClassExW(ct.byref(wc))
        ex = 0x00080000 | 0x00000020 | 0x00000008 | 0x00000080 | 0x08000000  # LAYERED|TRANSPARENT|TOPMOST|TOOLWINDOW|NOACTIVATE
        self.hwnd = u.CreateWindowExW(ex, "PassportStudioPet", "绒绒", 0x80000000, 0, 0, 10, 10, None, None, hinst, None)
        if not self.hwnd:
            raise OSError(f"CreateWindowEx failed: {ct.get_last_error()}")
        dpi = 96
        try:
            dpi = u.GetDpiForWindow(self.hwnd) or 96
        except Exception:
            pass
        import pet_sim
        from pet_gdip import Canvas
        from pet_paint import CatPainter

        scale = dpi / 96
        self.w, self.h = int(round(pet_sim.W * scale)), int(round(pet_sim.H * scale))
        self.screen_dc = u.GetDC(None)
        self.mem_dc = g.CreateCompatibleDC(self.screen_dc)
        bmi = self.BITMAPINFOHEADER(ct.sizeof(self.BITMAPINFOHEADER), self.w, -self.h, 1, 32, 0, 0, 0, 0, 0, 0)
        self.bits = ct.c_void_p()
        self.hbmp = g.CreateDIBSection(self.screen_dc, ct.byref(bmi), 0, ct.byref(self.bits), None, 0)
        g.SelectObject(self.mem_dc, self.hbmp)
        # GDI+ paints straight into the DIB (premultiplied BGRA = what UpdateLayeredWindow wants)
        self.canvas = Canvas(self.w, self.h, scan0=self.bits.value)
        self.painter = CatPainter(self.canvas)
        self.blend = self.BLENDFUNCTION(0, 0, 255, 1)

        def hook_proc(code: int, wparam: int, lparam: int) -> int:
            if code == 0 and wparam in (0x0100, 0x0104):  # WM_KEYDOWN / WM_SYSKEYDOWN
                info = ct.cast(lparam, ct.POINTER(self.KBDLLHOOKSTRUCT)).contents
                injected = info.flags & 0x10
                modifier = info.vkCode in (0x10, 0x11, 0x12, 0x14, 0x5B, 0x5C, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5)
                if not injected and not modifier:
                    self.o.on_key(time.monotonic())  # only the timing, never the key
            return u.CallNextHookEx(None, code, wparam, lparam)

        self._hook_proc = self.HOOKPROC(hook_proc)
        self._hinst = hinst

    def _sync_hook(self) -> None:
        """Global keyboard hook only while the pet is on and allowed to react to typing."""
        want = bool(self.o.config.get("enabled", True) and self.o.config.get("on_typing", True) and not self.o.fullscreen)
        if want and not self.hook:
            self.hook = self.user32.SetWindowsHookExW(13, self._hook_proc, self._hinst, 0)  # WH_KEYBOARD_LL
        elif not want and self.hook:
            self.user32.UnhookWindowsHookEx(self.hook)
            self.hook = None

    def _anchor(self) -> tuple[int, int]:
        ct, wt, u = self.ct, self.wt, self.user32
        pt = wt.POINT()
        u.GetCursorPos(ct.byref(pt))
        mon = u.MonitorFromPoint(pt, 2)  # nearest monitor to the cursor
        mi = self.MONITORINFO()
        mi.cbSize = ct.sizeof(self.MONITORINFO)
        u.GetMonitorInfoW(mon, ct.byref(mi))
        wa = mi.rcWork
        margin = int(self.w * 0.02)
        y = wa.bottom - self.h
        x = wa.left + margin if self.o.config.get("corner") == "left" else wa.right - self.w - margin
        return x, y

    def _present(self) -> None:
        ct, wt, u = self.ct, self.wt, self.user32
        x, y = self._pos
        u.UpdateLayeredWindow(self.hwnd, self.screen_dc, ct.byref(wt.POINT(x, y)), ct.byref(wt.SIZE(self.w, self.h)),
                              self.mem_dc, ct.byref(wt.POINT(0, 0)), 0, ct.byref(self.blend), 2)
        if not self._shown:
            u.ShowWindow(self.hwnd, 4)  # SW_SHOWNOACTIVATE
            self._shown = True

    def _hide(self) -> None:
        if self._shown:
            self.user32.ShowWindow(self.hwnd, 0)
            self._shown = False

    def loop(self) -> None:
        ct, wt, u = self.ct, self.wt, self.user32
        try:  # crisp on scaled displays, without touching the Studio window's DPI mode
            u.SetThreadDpiAwarenessContext.restype = ct.c_void_p
            u.SetThreadDpiAwarenessContext.argtypes = [ct.c_void_p]
            u.SetThreadDpiAwarenessContext(ct.c_void_p(-4))  # PER_MONITOR_AWARE_V2
        except Exception:
            pass
        self._create()
        msg = wt.MSG()
        frame_dt = 1.0 / self.FPS
        self._pos = (0, 0)
        last = time.monotonic()
        controls = _Win32PetControls(self.o)
        try:
            while not self.o._stop.is_set():
                controls.sync_hotkey()
                while u.PeekMessageW(ct.byref(msg), None, 0, 0, 1):
                    if controls.handle_msg(msg):
                        continue
                    u.TranslateMessage(ct.byref(msg))
                    u.DispatchMessageW(ct.byref(msg))
                self._sync_hook()
                now = time.monotonic()
                controls.poll_fullscreen(now)
                self.o._flush_notify()
                params = None
                fake = self.o._preview_input(now)  # preview works even while the pet is off
                if fake is None and self.o.fullscreen:
                    self.o.brain.tick(now, False, 0.0)
                elif fake is not None or self.o.config.get("enabled", True) or self.o.brain.phase != "hidden":
                    if fake is not None:
                        active, level = fake
                    elif self.o.config.get("enabled", True):
                        try:
                            active, level = self.o._voice_source()
                        except Exception:
                            active, level = False, 0.0
                    else:
                        active, level = False, 0.0
                    params = self.o.brain.tick(now, active, level)
                dt, last = now - last, now
                brain = self.o.brain
                if params is None:
                    self.o.sim.update(now, dt, "hidden", "idle", now, 0.0)
                    self._hide()
                    # Idle: wake on input messages (the keyboard hook) or every 100 ms.
                    u.MsgWaitForMultipleObjects(0, None, False, 100, 0x04FF)
                    last = time.monotonic()
                    continue
                if not self._shown:
                    self._pos = self._anchor()
                self.o.sim.update(now, dt, brain.phase, brain.mode, brain._phase_t, level)
                self.painter.mirror = self.o.config.get("corner") == "left"
                self.painter.paint(self.o.sim, now)
                self._present()
                spent = time.monotonic() - now
                time.sleep(max(0.0, frame_dt - spent))
        finally:
            controls.close()
            if self.hook:
                u.UnhookWindowsHookEx(self.hook)
            self._hide()
            self.painter = None
            self.canvas = None
            u.DestroyWindow(self.hwnd)
            self.gdi32.DeleteObject(self.hbmp)
            self.gdi32.DeleteDC(self.mem_dc)
