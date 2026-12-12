"""Read-only bridge to OpenLess so the companion never needs to be configured twice.

OpenLess stores its dictation settings in %APPDATA%\\OpenLess\\preferences.json:

    "dictationHotkey": {"modifiers": [], "primary": "F9"}
    "hotkey":          {"keys": null, "mode": "toggle", ...}

We only ever read that file. The user configures OpenLess once; the companion
mirrors the hotkey and the injection strategy on its own.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

_MOD_ORDER = ("win", "ctrl", "alt", "shift")
_MOD_TOKENS = {
    "cmd": "win",
    "win": "win",
    "meta": "win",
    "super": "win",
    "ctrl": "ctrl",
    "control": "ctrl",
    "alt": "alt",
    "option": "alt",
    "opt": "alt",
    "shift": "shift",
}
# primary key -> companion key spec
_PRIMARY = {
    "f1": "f1", "f2": "f2", "f3": "f3", "f4": "f4", "f5": "f5", "f6": "f6",
    "f7": "f7", "f8": "f8", "f9": "f9", "f10": "f10", "f11": "f11", "f12": "f12",
    "space": "space", "enter": "enter", "return": "enter", "capslock": "caps",
    "leftcontrol": "left-ctrl", "rightcontrol": "right-ctrl",
    "leftalt": "left-alt", "rightalt": "right-alt",
    "leftshift": "left-shift", "rightshift": "right-shift",
    "leftmeta": "left-win", "rightmeta": "right-win",
    "leftwin": "left-win", "rightwin": "right-win",
}
# OpenLess uses a sentinel primary for modifier-only chords (Win+Ctrl etc.).
_CHORD_PRIMARY = {"modifierchord", "chord", "modifiers"}


def _mod_name(raw: Any) -> str | None:
    """'cmd-left' / 'ctrl' / 'shift-right' -> 'left-win' / 'left-ctrl' / 'right-shift'."""
    token = str(raw or "").strip().lower()
    side = "left"
    if token.endswith("-right"):
        side, token = "right", token[:-6]
    elif token.endswith("-left"):
        side, token = "left", token[:-5]
    base = _MOD_TOKENS.get(token)
    return f"{side}-{base}" if base else None


# OpenLess recording mode -> companion injection strategy
_MODE = {"toggle": "tap", "hold": "hold", "auto": "hold"}


def preferences_path() -> Path:
    appdata = os.environ.get("APPDATA")
    base = Path(appdata) if appdata else Path.home() / "AppData" / "Roaming"
    return base / "OpenLess" / "preferences.json"


def _key_spec(hotkey: Any) -> str:
    if not isinstance(hotkey, dict):
        return ""
    primary = str(hotkey.get("primary") or "").strip().lower().replace(" ", "")
    mods = hotkey.get("modifiers")
    parts: list[str] = []
    if isinstance(mods, list):
        named = [m for m in (_mod_name(raw) for raw in mods) if m]
        named.sort(key=lambda m: (_MOD_ORDER.index(m.split("-")[1])
                                  if m.split("-")[1] in _MOD_ORDER else 99, m))
        parts = named
    if primary and primary not in _CHORD_PRIMARY:
        key = _PRIMARY.get(primary)
        if not key:
            return ""
        parts.append(key)
    if not parts:
        return ""
    return "+".join(parts)


def read_voice_settings() -> dict[str, Any] | None:
    """{'hotkey_key': str, 'hotkey_mode': str, 'raw_mode': str} or None."""
    path = preferences_path()
    try:
        if not path.is_file():
            return None
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(data, dict):
        return None
    spec = _key_spec(data.get("dictationHotkey"))
    hotkey = data.get("hotkey") if isinstance(data.get("hotkey"), dict) else {}
    raw_mode = str(hotkey.get("mode") or "").strip().lower()
    mode = _MODE.get(raw_mode, "")
    if not spec or not mode:
        return None
    return {"hotkey_key": spec, "hotkey_mode": mode, "raw_mode": raw_mode}
