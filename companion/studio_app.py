"""AI Passport Studio — Desktop companion HTTP backend, pywebview window, and pystray tray."""

from __future__ import annotations

import argparse
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
import platform
from pathlib import Path
import sys
import tempfile
import threading
import time
from typing import Any, Callable
from urllib.parse import parse_qs, urlparse
import webbrowser

from PIL import Image, ImageDraw

from device_client import DeviceClient, capture_serial_screenshot
from firmware_flasher import FirmwareFlasher, inspect_firmware_image, list_serial_ports
from mic_monitor import WindowsMicMonitor, list_capture_devices, set_default_capture_device
from pairing import PairingStore
from qqmusic_device import open_music_page
from telemetry import DeviceTelemetry
from firmware_update import LOCALES
from update_center import UpdateCenter, STUDIO_VERSION
from desktop_pet import DesktopPet
from muse_hub import (
    MuseProxyMonitor,
    diagnose_muse_link,
    discover_lan_adapters,
    probe_local_proxy_ports,
)
from portrait_encoder import (
    encode_pt35_mono,
    encode_pt37_rgb565,
    load_image_from_bytes,
    render_preset_image,
)
from voice_engine import VoiceEngine, list_output_devices, resolve_key_spec

APP_NAMES = {
    0: "应用抽屉",
    1: "收音机",
    2: "随身语音",
    3: "小智",
    4: "手机设置",
    5: "设置",
    6: "首页",
    7: "像素游戏",
    8: "俄罗斯方块",
    9: "秒表",
    10: "声音跳一跳",
    11: "Muse",
    12: "番茄时钟",
    13: "网易云音乐",
    14: "备忘提醒",
    15: "文字清单",
    16: "播客",
    17: "听书",
    18: "QQ 音乐",
}

def _bundle_dir() -> Path:
    base = getattr(sys, "_MEIPASS", "")
    return Path(base) if base else Path(__file__).resolve().parent


ASSETS_DIR = _bundle_dir() / "ui" / "assets"
LOGO_SVG_PATH = ASSETS_DIR / "logo.svg"
LOGO_PNG_PATH = ASSETS_DIR / "logo.png"
LOGO_ICO_PATH = ASSETS_DIR / "logo.ico"
HOME_BAND_PATH = ASSETS_DIR / "home_band.png"


_CONFIG_LOCK = threading.RLock()
IS_MAC = sys.platform == "darwin"
_STUDIO_VOICE_ROUTE = {"voice_mode": "cable", "audio_device": "CABLE Input"}
if IS_MAC:
    _STUDIO_VOICE_ROUTE.update(audio_device="BlackHole 2ch", pc_ptt=False,
                               inject_enabled=False, auto_virtual_mic=False)


def _log_warning(msg: str) -> None:
    try:
        print(f"[studio] WARNING: {msg}", file=sys.stderr)
    except Exception:
        pass


def _config_path() -> Path:
    if IS_MAC:
        return Path.home() / "Library/Application Support/AI Passport/studio-config.json"
    appdata = os.environ.get("APPDATA")
    base = Path(appdata) / "AI Passport" if appdata else Path.home() / ".config" / "ai-passport"
    return base / "studio-config.json"


def _load_config() -> dict[str, Any]:
    path = _config_path()
    defaults: dict[str, Any] = {
        "lan_ip": "",
        "upstream_port": 7897,
        "monitor_port": 17897,
        "muse_use_monitor": True,
        "muse_auto_push": True,
        "voice": {
            "hotkey_key": "right-shift",
            "hotkey_mode": "hold",
            "pc_ptt": True,
            "inject_enabled": True,
            "auto_capsule": True,
            "auto_virtual_mic": True,
            "ignore_system_settings": True,
            **_STUDIO_VOICE_ROUTE,
        },
    }
    with _CONFIG_LOCK:
        raw = _read_config_file(path)
    try:
        if raw is not None:
            if isinstance(raw, dict):
                voice_raw = raw.get("voice")
                if isinstance(voice_raw, dict):
                    defaults["voice"].update(voice_raw)
                    defaults["voice"].update(_STUDIO_VOICE_ROUTE)
                for k in ("lan_ip", "upstream_port", "monitor_port", "muse_use_monitor", "muse_auto_push_explicit"):
                    if k in raw:
                        defaults[k] = raw[k]
                for k in ("companion_auth", "alerts", "pet"):
                    if isinstance(raw.get(k), dict):
                        defaults[k] = raw[k]
                if "muse_auto_push" in raw and raw.get("muse_auto_push_explicit"):
                    defaults["muse_auto_push"] = bool(raw["muse_auto_push"])
    except Exception as exc:
        _log_warning(f"config merge failed, using defaults: {exc}")
    return defaults


def _read_config_file(path: Path) -> Any:
    """Parsed config JSON, or None. A corrupt file is renamed aside, never overwritten."""
    try:
        if not path.is_file():
            return None
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        _log_warning(f"cannot read config {path}: {exc}")
        return None
    try:
        raw = json.loads(text)
        if isinstance(raw, dict):
            return raw
        err = f"top-level {type(raw).__name__}, expected object"
    except ValueError as exc:
        err = str(exc)
    backup = path.with_name(f"{path.name}.corrupt-{time.strftime('%Y%m%d-%H%M%S')}")
    n = 1
    while backup.exists():
        backup = path.with_name(f"{path.name}.corrupt-{time.strftime('%Y%m%d-%H%M%S')}-{n}")
        n += 1
    try:
        os.replace(path, backup)
        _log_warning(f"config {path} is corrupt ({err}); moved to {backup.name}, using defaults")
    except OSError as exc:
        _log_warning(f"config {path} is corrupt ({err}) and could not be moved aside: {exc}")
    return None


def _telemetry_path() -> Path:
    return _config_path().with_name("telemetry.jsonl")


def _save_config(cfg: dict[str, Any]) -> bool:
    path = _config_path()
    with _CONFIG_LOCK:
        tmp: Path | None = None
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            data = json.dumps(cfg, ensure_ascii=False, indent=2)
            fd, tmp_name = tempfile.mkstemp(prefix=f".{path.name}.", suffix=".tmp", dir=str(path.parent))
            tmp = Path(tmp_name)
            with os.fdopen(fd, "w", encoding="utf-8") as fh:
                fh.write(data)
                fh.flush()
                os.fsync(fh.fileno())
            os.replace(tmp, path)
            tmp = None
            return True
        except Exception as exc:
            _log_warning(f"saving config {path} failed: {exc}")
            return False
        finally:
            if tmp is not None:
                try:
                    tmp.unlink()
                except OSError:
                    pass


def build_tray_icon_image(size: int = 64) -> Image.Image:
    """Load the Passport Studio PNG emblem (or procedural fallback) for the system tray."""
    if LOGO_PNG_PATH.is_file():
        try:
            with Image.open(LOGO_PNG_PATH) as src:
                return src.convert("RGBA").resize((size, size), Image.Resampling.LANCZOS)
        except Exception:
            pass
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pad = 4
    d.rounded_rectangle([pad, pad, size - pad, size - pad], radius=14, fill=(18, 22, 27, 255), outline=(56, 189, 248, 210), width=2)
    d.rounded_rectangle([16, 14, size - 16, size - 20], radius=6, fill=(16, 48, 30, 255), outline=(52, 199, 89, 255), width=2)
    # Mini waveform bars inside miniature screen
    bars = [(22, 34, 25, 42), (28, 27, 31, 42), (34, 22, 37, 42), (40, 29, 43, 42)]
    for x0, y0, x1, y1 in bars:
        d.rectangle([x0, y0, x1, y1], fill=(52, 199, 89, 255))
    d.ellipse([29, 49, 35, 55], fill=(229, 231, 235, 255))
    return img


class StudioBackend:
    """Owns device sync client, voice engine, Muse proxy monitor, and config persistence."""

    def __init__(self, start_background: bool = True) -> None:
        self.cfg = _load_config()
        # Tests build throw-away backends: never write the user's real config from them.
        self.pairing = PairingStore(self.cfg, save_cb=(lambda: _save_config(self.cfg)) if start_background else None)
        self.device = DeviceClient(pairing=self.pairing)
        self.device.set_voice_realtime(bool(self.cfg["voice"].get("pc_ptt", True) or
                                           self.cfg["voice"].get("auto_virtual_mic", True)))
        self._volume_lock = threading.Lock()
        self._audible_volume: dict[str, int] = {}
        self.notify_cb = None  # set by the tray: callable(title, message)
        self.tray_refresh_cb = None  # set by the tray: re-reads pet toggle / treat count
        self.telemetry = DeviceTelemetry(
            path=_telemetry_path() if start_background else None,
            notifier=self._notify,
            config=self.cfg.get("alerts") if isinstance(self.cfg.get("alerts"), dict) else None,
        )
        self.device.status_listener = self.telemetry.record
        self.pet = DesktopPet(
            lambda: self.voice.live_level(),
            self.cfg.get("pet") if isinstance(self.cfg.get("pet"), dict) else None,
            device_source=self.device.snapshot,
            on_config_change=self._on_pet_config_from_overlay,
        )
        self._start_background = start_background
        self._voice_config_lock = threading.Lock()
        self.voice = VoiceEngine(voice_session=self.device.voice_session,
                                 lease_enabled=self.device.set_voice_enabled)
        self.voice.update_config(self.cfg["voice"])
        self._auto_wake = threading.Event()
        self.mic_monitor = WindowsMicMonitor(
            ignore_system_settings=bool(self.cfg["voice"].get("ignore_system_settings", True)),
            on_change=lambda _apps: self._auto_wake.set(),
            poll_interval=0.06,
        )
        self.muse_monitor = MuseProxyMonitor(
            listen_port=int(self.cfg.get("monitor_port") or 17897),
            upstream_port=int(self.cfg.get("upstream_port") or 7897),
        )
        self.flasher = FirmwareFlasher()
        self.updates = UpdateCenter(self.device, self.flasher)
        self._last_auto_ip = ""
        self._auto_lock = threading.Lock()
        self._auto_stop = False
        self._auto_thread: threading.Thread | None = None
        self._muse_sync_stop = threading.Event()
        self._muse_sync_thread: threading.Thread | None = None
        self._bg_hotkey_held = False
        self._bg_hotkey_ts = 0.0
        self._mic_route_lock = threading.Lock()
        self._manual_session = None
        self._owned_mode = ""
        self._owned_session = None
        self._mic_retry_route = ""
        self._mic_next_command = 0.0
        self._last_capture_ts = 0.0
        self._windows_mic_blocked = False
        self._auto_mic_state: dict[str, Any] = {
            "active": False,
            "mode": "idle",
            "reason": "",
            "trigger_apps": [],
            "last_error": "",
            "manual_active": False,
        }
        self._muse_lock = threading.Lock()
        self._muse_diag: dict[str, Any] = {}
        self._muse_auto_sync: dict[str, Any] = {
            "status": "ready_waiting_device",
            "synced_target": "",
            "last_error": "",
            "updated_at": 0,
        }
        self._muse_diag_running = False
        self._last_muse_sync_attempt = 0.0
        self.voice.set_pc_ptt_callback(self._on_pc_hotkey_ptt)

        if start_background:
            self.device.start()
            self.voice.start()
            self.mic_monitor.start()
            try:
                actual_port = self.muse_monitor.start()
                self.cfg["monitor_port"] = actual_port
            except OSError:
                # Fallback to ephemeral port if 17897 is taken
                actual_port = self.muse_monitor.start(0)
                self.cfg["monitor_port"] = actual_port
            threading.Thread(target=self._init_network_defaults, name="studio-net-init", daemon=True).start()
            self._auto_thread = threading.Thread(target=self._auto_mic_loop, name="studio-auto-mic", daemon=True)
            self._auto_thread.start()
            self._muse_sync_thread = threading.Thread(target=self._muse_sync_loop, name="studio-muse-sync", daemon=True)
            self._muse_sync_thread.start()

    def _on_pet_config_from_overlay(self, cfg: dict[str, Any]) -> None:
        self.cfg["pet"] = cfg
        if self._start_background:
            _save_config(self.cfg)
        self._refresh_tray()

    def _refresh_tray(self) -> None:
        cb = self.tray_refresh_cb
        if cb:
            try:
                cb()
            except Exception:
                pass

    def attach_http_base(self, base_url: str) -> None:
        self.pet.set_page_url(base_url.rstrip("/") + "/pet")
        if self._start_background:
            self.pet.start()

    def _notify(self, title: str, message: str) -> None:
        cb = self.notify_cb
        if cb:
            try:
                cb(title, message)
            except Exception:
                pass

    def save_pet_config(self, patch: dict[str, Any]) -> dict[str, Any]:
        cfg = self.pet.update_config(patch)
        self.cfg["pet"] = cfg
        _save_config(self.cfg)
        self._refresh_tray()
        return {"ok": True, "config": cfg}

    def save_alert_config(self, patch: dict[str, Any]) -> dict[str, Any]:
        cfg = self.telemetry.update_config(patch)
        self.cfg["alerts"] = cfg
        _save_config(self.cfg)
        return {"ok": True, "config": cfg}

    def _select_best_lan_ip(self, adapters: list[dict[str, Any]], device_ip: str = "") -> str:
        if not adapters:
            return str(self.cfg.get("lan_ip") or "")
        valid_ips = [str(a.get("ip") or "") for a in adapters if a.get("ip")]
        cur_ip = str(self.cfg.get("lan_ip") or "").strip()
        if device_ip and "." in device_ip:
            dev_prefix = device_ip.rsplit(".", 1)[0]
            same_subnet = next((ip for ip in valid_ips if ip.rsplit(".", 1)[0] == dev_prefix), "")
            if same_subnet and (cur_ip not in valid_ips or cur_ip.rsplit(".", 1)[0] != dev_prefix):
                self.cfg["lan_ip"] = same_subnet
                return same_subnet
        if not cur_ip or cur_ip not in valid_ips:
            self.cfg["lan_ip"] = valid_ips[0]
        return str(self.cfg["lan_ip"])

    def refresh_muse_diagnostics_async(self) -> None:
        with self._muse_lock:
            if self._muse_diag_running:
                return
            self._muse_diag_running = True

        def _worker() -> None:
            try:
                adapters = discover_lan_adapters()
                lan_ip = self._select_best_lan_ip(adapters, str((self.device.snapshot() or {}).get("ip") or ""))
                res = diagnose_muse_link(
                    lan_ip,
                    int(self.cfg.get("upstream_port") or 0),
                    int(self.cfg.get("monitor_port") or 0),
                    use_monitor=bool(self.cfg.get("muse_use_monitor", True)),
                )
                with self._muse_lock:
                    self._muse_diag = res
            except Exception:
                pass
            finally:
                with self._muse_lock:
                    self._muse_diag_running = False

        threading.Thread(target=_worker, name="muse-diag-bg", daemon=True).start()

    def _init_network_defaults(self) -> None:
        try:
            adapters = discover_lan_adapters(force_refresh=True)
            self._select_best_lan_ip(adapters)
            cur_up = int(self.cfg.get("upstream_port") or 0)
            detected_ports = probe_local_proxy_ports(cur_up or 7897, force_refresh=True)
            if detected_ports and cur_up not in detected_ports:
                self.cfg["upstream_port"] = detected_ports[0]
                self.muse_monitor.set_upstream(self.cfg["upstream_port"])
            self.refresh_muse_diagnostics_async()
        except Exception:
            pass

    @staticmethod
    def _port_listening(port: int) -> bool:
        return bool(port and port in probe_local_proxy_ports(port))

    def stop(self) -> None:
        self.updates.stop.set()
        self.updates.wake.set()
        self._auto_stop = True
        self._auto_wake.set()
        self._muse_sync_stop.set()
        if self._auto_thread is not None and self._auto_thread.is_alive():
            self._auto_thread.join(timeout=1.5)
        with self._mic_route_lock:
            self._release_mic(self.device.voice_session())
            self._manual_session = None
        if self._muse_sync_thread is not None:
            self._muse_sync_thread.join(timeout=1.5)
        self.mic_monitor.stop()
        self.device.stop()
        self.voice.stop()
        self.muse_monitor.stop()
        self.telemetry.flush()
        self.flasher.shutdown()
        self.pet.stop()

    def _on_pc_hotkey_ptt(self, active: bool) -> None:
        with self._auto_lock:
            self._bg_hotkey_held = bool(active)
            self._bg_hotkey_ts = time.monotonic() if active else 0.0
        self._auto_wake.set()

    def auto_mic_snapshot(self) -> dict[str, Any]:
        with self._auto_lock:
            return dict(self._auto_mic_state)

    def set_manual_bg_mic(self, active: bool) -> dict[str, Any]:
        with self._mic_route_lock:
            session = self.device.voice_session()
            self._manual_session = session if active else None
            state = self._sync_pc_mic(manual_start=active)
            ok = (state["active"] and state["manual_active"]) if active else state["mode"] != "stopping"
            return {"ok": ok, "bg_mic": state["active"], "state": state,
                    "error": "" if ok else state["last_error"]}

    def _release_mic(self, session) -> str:
        # An old device's lease expires on its own. Never send its release to a new peer.
        if session is not None and session is self._owned_session:
            if self._owned_mode == "voice_ptt":
                first = self.voice.send_external_ptt(False)
                second = self.voice.send_external_ptt(False)
                if not (first or second) and self.voice.snapshot()["linked"]:
                    return "设备尚未确认停麦，正在重试"
            elif self._owned_mode == "bg_mic":
                reply = self.device.rpc("bg_mic", {"active": False}, timeout=0.6, retries=1)
                if not reply.get("ok"):
                    return "设备尚未确认停麦，正在重试"
        self._owned_mode = ""
        self._owned_session = None
        self._mic_retry_route = ""
        self._mic_next_command = 0.0
        return ""

    @staticmethod
    def _pc_mic_route(dev: dict, voice: dict) -> tuple[str, str]:
        if not dev["online"]:
            return "", "offline"
        if not voice["enabled"]:
            return "", "voice_disabled"
        if not voice["paired_voice"]:
            return "", "voice_pairing_required"
        if voice["bind_error"]:
            return "", voice["bind_error"]
        status = dev.get("status") or {}
        if status.get("app") == 2:
            return ("voice_ptt", "") if voice["linked"] else ("", "voice_connecting")
        return ("bg_mic", "") if status.get("bg_mic_ready") else ("", "audio_busy")

    def start_mic_test(self, seconds: float) -> dict[str, Any]:
        if type(seconds) not in (int, float) or not 0 < seconds <= 10:
            return {"ok": False, "error": "试音时长应在 10 秒以内"}
        _, error = self._pc_mic_route(self.device.snapshot(), self.voice.snapshot())
        if error:
            return {"ok": False, "error": error}
        result = self.voice.start_loopback_check(seconds)
        self._auto_wake.set()
        return result

    def _sync_pc_mic(self, *, manual_start: bool = False) -> dict[str, Any]:
        """Reconcile all PC microphone users under _mic_route_lock."""
        now = time.monotonic()
        auto_enabled = self.cfg["voice"].get("auto_virtual_mic", True)
        apps = list(self.mic_monitor.snapshot().get("apps") or []) if auto_enabled else []
        if apps:
            self._last_capture_ts = now
        windows_demand = auto_enabled and (bool(apps) or (self._last_capture_ts > 0 and now - self._last_capture_ts < 0.6))
        with self._auto_lock:
            hotkey = self._bg_hotkey_held and now - self._bg_hotkey_ts < 2.0
            previous_error = self._auto_mic_state["last_error"]
        dev = self.device.snapshot()
        voice = self.voice.snapshot()
        session = self.device.voice_session()
        if self._manual_session is not session or not dev["online"] or not voice["enabled"]:
            self._manual_session = None
        # Dictation can itself open the Windows capture endpoint. Require an idle
        # interval before treating occupancy as a fresh background mic request.
        foreground_voice = (dev.get("status") or {}).get("app") == 2
        if not windows_demand:
            self._windows_mic_blocked = False
        elif foreground_voice or hotkey or self._manual_session is not None or voice.get("ime_mic_settling") or voice.get("loopback_active"):
            self._windows_mic_blocked = True
        if manual_start or self._manual_session is not None:
            reason = "manual"
        elif hotkey:
            reason = "hotkey"
        elif voice.get("loopback_active"):
            reason = "loopback"
        elif windows_demand and not self._windows_mic_blocked:
            reason = "windows_app"
        else:
            reason = ""

        route, error = "", ""
        if reason and not self._auto_stop:
            route, error = self._pc_mic_route(dev, voice)
            if not error and (session is None or (manual_start and self._manual_session is not session)):
                route, error = "", "voice_pairing_required"

        if self._owned_mode and (self._owned_mode != route or self._owned_session is not session):
            stop_error = self._release_mic(session if dev["online"] else None)
            if stop_error:
                if manual_start:
                    self._manual_session = None
                with self._auto_lock:
                    self._auto_mic_state.update(mode="stopping", last_error=stop_error,
                                                manual_active=self._manual_session is not None)
                    return dict(self._auto_mic_state)
        if not route:
            self._mic_retry_route = ""
        elif route != self._mic_retry_route or now >= self._mic_next_command or (manual_start and not self._owned_mode):
            self._mic_retry_route = route
            if route == "voice_ptt":
                sent = self.voice.send_external_ptt(True)
                error = "" if sent else "voice_connecting"
                delay = 0.48
            else:
                reply = self.device.rpc("bg_mic", {"active": True, "port": 33333, "ttl_ms": 4500, "wake": True},
                                        timeout=0.6, retries=1)
                error = "" if reply.get("ok") else str(reply.get("error") or "rpc_failed")
                if error == "timeout":
                    # A lost control reply can arrive as an authenticated voice.start instead.
                    # Also release an ambiguous start if its caller gives up before audio arrives.
                    self._owned_mode = route
                    self._owned_session = session
                    if self.voice.receiving_background_mic(session):
                        error = ""
                delay = 1.5 if not error else 0.6
            self._mic_next_command = now + delay
            if not error:
                self._owned_mode = route
                self._owned_session = session
        else:
            error = previous_error
        if manual_start and error:
            self._manual_session = None
        active = bool(route and self._owned_mode == route and not error)
        state = {"active": active, "mode": route if active else ("blocked" if error else "idle"),
                 "reason": reason, "trigger_apps": apps, "last_error": error,
                 "manual_active": self._manual_session is not None}
        with self._auto_lock:
            self._auto_mic_state = state
        return dict(state)

    def _maybe_auto_sync_muse(self, dev_snap: dict[str, Any]) -> None:
        adapters = discover_lan_adapters()
        host = self._select_best_lan_ip(adapters, str(dev_snap.get("ip") or ""))
        use_mon = bool(self.cfg.get("muse_use_monitor", True))
        port = int(self.cfg.get("monitor_port") if use_mon else self.cfg.get("upstream_port") or 0)
        target = f"{host}:{port}" if host and port > 0 else ""

        if not self.cfg.get("muse_auto_push", True):
            with self._muse_lock:
                self._muse_auto_sync.update({
                    "status": "disabled",
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            return

        if not dev_snap.get("online"):
            with self._muse_lock:
                self._muse_auto_sync.update({
                    "status": "ready_waiting_device",
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            return

        if not target:
            with self._muse_lock:
                self._muse_auto_sync.update({
                    "status": "no_proxy_target",
                    "last_error": "no_lan_ip",
                    "updated_at": int(time.time()),
                })
            return

        dm = dev_snap.get("muse") or {}
        if str(dm.get("proxy_host") or "") == host and int(dm.get("proxy_port") or 0) == port:
            with self._muse_lock:
                self._muse_auto_sync.update({
                    "status": "synced",
                    "synced_target": target,
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            return

        if (dev_snap.get("status") or {}).get("app") == 11:
            with self._muse_lock:
                self._muse_auto_sync.update({
                    "status": "muse_active_wait",
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            return

        now = time.monotonic()
        if (now - self._last_muse_sync_attempt) < 8.0:
            return
        self._last_muse_sync_attempt = now
        res = self.sync_muse_proxy_to_device()
        with self._muse_lock:
            if res.get("ok"):
                self._muse_auto_sync.update({
                    "status": "synced",
                    "synced_target": target,
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            elif res.get("error") == "muse_active":
                self._muse_auto_sync.update({
                    "status": "muse_active_wait",
                    "last_error": "",
                    "updated_at": int(time.time()),
                })
            else:
                self._muse_auto_sync.update({
                    "status": "sync_error",
                    "last_error": str(res.get("error") or "sync_failed"),
                    "updated_at": int(time.time()),
                })

    def _auto_mic_loop(self) -> None:
        while not self._auto_stop:
            self._auto_wake.clear()
            with self._mic_route_lock:
                self._sync_pc_mic()
            self._auto_wake.wait(timeout=0.2)

    def _muse_sync_loop(self) -> None:
        # Adapter and proxy checks can block long enough to miss a complete key press.
        while not self._muse_sync_stop.is_set():
            try:
                self._maybe_auto_sync_muse(self.device.snapshot())
            except Exception:
                pass
            self._muse_sync_stop.wait(1.5)

    def state_payload(self) -> dict[str, Any]:
        adapters = discover_lan_adapters()
        dev = self.device.snapshot()
        lan_ip = self._select_best_lan_ip(adapters, str(dev.get("ip") or ""))
        upstream_port = int(self.cfg.get("upstream_port") or 0)
        monitor_port = int(self.cfg.get("monitor_port") or 17897)
        use_mon = bool(self.cfg.get("muse_use_monitor", True))
        detected_ports = probe_local_proxy_ports(upstream_port or 7897)
        effective_port = monitor_port if use_mon else upstream_port
        effective_addr = f"{lan_ip}:{effective_port}" if (lan_ip and effective_port > 0) else ""
        upstream_listening = (upstream_port in detected_ports) if upstream_port > 0 else True
        with self._muse_lock:
            muse_diag = dict(self._muse_diag)
            muse_auto_sync = dict(self._muse_auto_sync)
        return {
            "device": dev,
            "voice": self.voice.snapshot(),
            "mic_monitor": self.mic_monitor.snapshot(),
            "auto_mic": self.auto_mic_snapshot(),
            "voice_extra": {
                "auto_virtual_mic": bool(self.cfg["voice"].get("auto_virtual_mic", True)),
                "ignore_system_settings": bool(self.cfg["voice"].get("ignore_system_settings", True)),
            },
            "muse_monitor": self.muse_monitor.snapshot(),
            "muse_cfg": {
                "lan_ip": lan_ip,
                "upstream_port": upstream_port,
                "monitor_port": monitor_port,
                "use_monitor": use_mon,
                "auto_push": bool(self.cfg.get("muse_auto_push", True)),
                "effective_port": effective_port,
                "effective_addr": effective_addr,
                "upstream_listening": upstream_listening,
            },
            "muse_diag": muse_diag,
            "muse_auto_sync": muse_auto_sync,
            "adapters": adapters,
            "detected_proxy_ports": detected_ports,
            "audio_devices": list_output_devices(),
            "app_names": APP_NAMES,
            "telemetry": self.telemetry.summary(),
            "pet": self.pet.snapshot(),
            "firmware": self.flasher.snapshot(),
            "updates": self.updates.snapshot(dev),
        }

    def set_speaker(self, *, level: int | None = None, muted: bool | None = None) -> dict[str, Any]:
        """The window and tray share one remembered volume per device for this session."""
        with self._volume_lock:
            device = self.device.snapshot()
            if not device.get("online"):
                return {"ok": False, "error": "device_offline"}
            auth = device.get("auth") or {}
            if auth.get("required") and not auth.get("paired"):
                return {"ok": False, "error": "not_paired"}
            peer = auth.get("did") or device["ip"]
            previous = device.get("status", {}).get("volume")
            if type(previous) is not int:
                return {"ok": False, "error": "busy"}
            if previous > 0:
                self._audible_volume[peer] = previous
            if level is None:
                if muted is None:
                    muted = previous > 0
                level = 0 if muted else self._audible_volume.get(peer, 20)
            reply = self.device.rpc("settings_set", {"volume": level}, retries=1)
            if reply.get("ok") and level:
                self._audible_volume[peer] = level
            return reply

    def save_voice_config(self, patch: dict[str, Any]) -> dict[str, Any]:
        with self._voice_config_lock:
            updated = self.voice.snapshot()["config"]
            for key in updated:
                if key in patch:
                    updated[key] = patch[key]
            for key in ("auto_virtual_mic", "ignore_system_settings"):
                updated[key] = bool(patch.get(key, self.cfg["voice"].get(key, True)))
            updated.update(_STUDIO_VOICE_ROUTE)
            try:
                resolve_key_spec(str(updated.get("hotkey_key") or ""))
            except ValueError:
                return {"ok": False, "error": "invalid_hotkey"}
            with _CONFIG_LOCK:
                if not _save_config({**self.cfg, "voice": updated}):
                    return {"ok": False, "error": "config_write_failed"}
                self.cfg["voice"] = updated
            self.voice.update_config(updated)
            self.device.set_voice_realtime(bool(updated.get("pc_ptt") or updated["auto_virtual_mic"]))
            if "ignore_system_settings" in patch:
                self.mic_monitor.set_ignore_system_settings(updated["ignore_system_settings"])
            return {"ok": True, "config": updated}

    def tap_voice_hotkey(self, delay_sec: float = 0.0) -> dict[str, Any]:
        return self.voice.tap_hotkey(delay_sec)

    def save_muse_config(self, body: dict[str, Any]) -> dict[str, Any]:
        if "lan_ip" in body:
            self.cfg["lan_ip"] = str(body["lan_ip"]).strip()
        if "upstream_port" in body:
            self.cfg["upstream_port"] = max(0, min(65535, int(body["upstream_port"])))
            self.muse_monitor.set_upstream(self.cfg["upstream_port"])
        if "use_monitor" in body:
            self.cfg["muse_use_monitor"] = bool(body["use_monitor"])
        if "auto_push" in body:
            self.cfg["muse_auto_push"] = bool(body["auto_push"])
            self.cfg["muse_auto_push_explicit"] = True
        _save_config(self.cfg)
        self._last_muse_sync_attempt = 0.0
        self.refresh_muse_diagnostics_async()
        self._auto_wake.set()
        return {"ok": True, "muse_cfg": self.state_payload()["muse_cfg"]}

    def sync_muse_proxy_to_device(self) -> dict[str, Any]:
        host = str(self.cfg.get("lan_ip") or "").strip()
        use_mon = bool(self.cfg.get("muse_use_monitor", True))
        port = int(self.cfg["monitor_port"] if use_mon else self.cfg["upstream_port"])
        if not host:
            return {"ok": False, "error": "no_lan_ip"}
        res = self.device.rpc("muse_proxy_set", {"proxy_host": host, "proxy_port": port}, timeout=1.5, retries=2)
        if res.get("ok"):
            self.device.refresh_all()
        return res

    def push_avatar(self, body: dict[str, Any]) -> dict[str, Any]:
        mode = str(body.get("mode") or "color")
        zoom = float(body.get("zoom") or 100.0)
        pan_x = float(body.get("pan_x") or 0.0)
        pan_y = float(body.get("pan_y") or 0.0)
        b64 = body.get("image_b64")
        if isinstance(b64, str) and b64:
            if "," in b64:
                b64 = b64.split(",", 1)[1]
            img = load_image_from_bytes(base64.b64decode(b64))
        else:
            return {"ok": False, "error": "请先上传一张照片"}

        if mode == "color":
            blob = encode_pt37_rgb565(img, zoom, pan_x, pan_y)
        else:
            blob = encode_pt35_mono(img, mode, zoom, pan_x, pan_y)  # type: ignore[arg-type]
        return self.device.upload_avatar(blob)


def _capture_screenshot(device: DeviceClient) -> tuple[bytes | None, str]:
    if device.online():
        png, _ = device.capture_wifi_screen()
        if png:
            return png, ""
    return capture_serial_screenshot()


def _save_window_screenshot(device: DeviceClient, window: Any) -> dict[str, Any]:
    import webview

    png, error = _capture_screenshot(device)
    if not png:
        return {"ok": False, "error": error or "未能获取设备截图"}
    dialog = webview.FileDialog.SAVE if hasattr(webview, "FileDialog") else webview.SAVE_DIALOG
    selected = window.create_file_dialog(
        dialog, save_filename="passport-screen.png", file_types=("PNG 图片 (*.png)",)
    )
    if not selected:
        return {"ok": False, "cancelled": True}
    path = Path(selected if isinstance(selected, str) else selected[0])
    # Preserve an existing screenshot if writing the new one fails midway.
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temp:
            temp_path = Path(temp.name)
            temp.write(png)
        os.replace(temp_path, path)
    except OSError as exc:
        return {"ok": False, "error": f"保存失败，请检查文件夹权限或磁盘空间（{exc.strerror or exc}）"}
    finally:
        if temp_path is not None and temp_path.exists():
            try:
                temp_path.unlink()
            except OSError as exc:
                _log_warning(f"无法清理截图临时文件 {temp_path}: {exc}")
    return {"ok": True, "path": str(path)}


def firmware_latest_payload(finder: Callable[[], dict[str, Any] | None] | None = None,
                            *, refresh: bool = False) -> dict[str, Any]:
    """Newest firmware on the project's GitHub releases, for the upgrade page."""
    from firmware_update import DEFAULT_REPO, release_status

    try:
        result = ({"ok": True, "repo": DEFAULT_REPO, "release": finder()} if finder
                  else release_status(refresh=refresh))
    except Exception:
        return {"ok": False, "error": "unreachable", "repo": DEFAULT_REPO,
                "message": "暂时无法查询版本，请检查网络后重试。"}
    if not result["ok"]:
        result["message"] = "暂时无法确认最新版本，请稍后重试。"
    elif not result["release"]:
        result["message"] = "GitHub 上还没有可用于保留数据升级的应用固件（*-app.bin）。"
    return result


def create_http_server(
    backend: StudioBackend,
    port: int = 0,
    window_ctrl: dict[str, Any] | None = None,
) -> ThreadingHTTPServer:
    ui_dir = _bundle_dir() / "ui"
    ui_html_path = ui_dir / "index.html"
    pet_html_path = ui_dir / "pet.html"
    pet_assets = {
        "/assets/vendor/three.module.min.js": (ui_dir / "assets" / "vendor" / "three.module.min.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_app.js": (ui_dir / "assets" / "pet" / "pet_app.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_behavior.js": (ui_dir / "assets" / "pet" / "pet_behavior.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_characters.js": (ui_dir / "assets" / "pet" / "pet_characters.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_audio.js": (ui_dir / "assets" / "pet" / "pet_audio.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_props.js": (ui_dir / "assets" / "pet" / "pet_props.js", "text/javascript; charset=utf-8"),
        "/assets/pet/pet_plush.js": (ui_dir / "assets" / "pet" / "pet_plush.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_cat.js": (ui_dir / "assets" / "pet" / "char_cat.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_shiba.js": (ui_dir / "assets" / "pet" / "char_shiba.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_rabbit.js": (ui_dir / "assets" / "pet" / "char_rabbit.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_penguin.js": (ui_dir / "assets" / "pet" / "char_penguin.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_xiaozhi.js": (ui_dir / "assets" / "pet" / "char_xiaozhi.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_redpanda.js": (ui_dir / "assets" / "pet" / "char_redpanda.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_duck.js": (ui_dir / "assets" / "pet" / "char_duck.js", "text/javascript; charset=utf-8"),
        "/assets/pet/char_ghost.js": (ui_dir / "assets" / "pet" / "char_ghost.js", "text/javascript; charset=utf-8"),
    }

    class _Handler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args: Any) -> None:  # noqa: A002
            return

        def _send_json(self, status: int, data: Any) -> None:
            raw = json.dumps(data, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def _local_request(self) -> bool:
            host = f"127.0.0.1:{self.server.server_address[1]}"
            origins = self.headers.get_all("Origin", [])
            if (self.headers.get_all("Host") != [host]
                    or origins not in ([], [f"http://{host}"])
                    or "cross-site" in self.headers.get_all("Sec-Fetch-Site", [])):
                self._send_json(403, {"ok": False, "error": "forbidden_origin"})
                return False
            return True

        def _read_json(self) -> dict[str, Any]:
            length = int(self.headers.get("Content-Length") or 0)
            if not 0 < length <= 8 * 1024 * 1024:
                raise ValueError("invalid body length")
            body = json.loads(self.rfile.read(length).decode("utf-8"))
            if not isinstance(body, dict):
                raise ValueError("expected JSON object")
            return body

        def _capture_devices(self, endpoint_id: str | None = None) -> None:
            try:
                if endpoint_id is None:
                    snapshot = list_capture_devices()
                else:
                    snapshot = set_default_capture_device(endpoint_id)
            except (OSError, ValueError, RuntimeError) as exc:
                self._send_json(200, {"ok": False, "error": str(exc)})
                return
            self._send_json(200, {"ok": True, **snapshot})

        def do_GET(self) -> None:  # noqa: N802
            if not self._local_request():
                return
            parsed = urlparse(self.path)
            if parsed.path in ("/", "/index.html"):
                html = ui_html_path.read_bytes()
                if page_seen := (window_ctrl or {}).get("page_seen"):
                    page_seen()
                if IS_MAC:
                    html = html.replace(b"<html ", b'<html data-platform="mac" ', 1)
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", str(len(html)))
                self.end_headers()
                self.wfile.write(html)
                return

            if parsed.path == "/pet":
                if pet_html_path.is_file():
                    html = pet_html_path.read_bytes()
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Cache-Control", "no-store")
                    self.send_header("Content-Length", str(len(html)))
                    self.end_headers()
                    self.wfile.write(html)
                else:
                    self._send_json(404, {"ok": False, "error": "pet_not_found"})
                return

            if parsed.path in pet_assets:
                asset_path, mime = pet_assets[parsed.path]
                if asset_path.is_file():
                    raw = asset_path.read_bytes()
                    self.send_response(200)
                    self.send_header("Content-Type", mime)
                    self.send_header("Cache-Control", "no-store")
                    self.send_header("Content-Length", str(len(raw)))
                    self.end_headers()
                    self.wfile.write(raw)
                else:
                    self._send_json(404, {"ok": False, "error": "asset_not_found"})
                return

            static_assets = {
                "/favicon.ico": (LOGO_ICO_PATH, "image/x-icon"),
                "/assets/logo.svg": (LOGO_SVG_PATH, "image/svg+xml; charset=utf-8"),
                "/assets/logo.png": (LOGO_PNG_PATH, "image/png"),
                "/assets/home_band.png": (HOME_BAND_PATH, "image/png"),
                "/assets/pet/portraits.webp": (ui_dir / "assets" / "pet" / "portraits.webp", "image/webp"),
            }
            if parsed.path in static_assets:
                asset_path, mime = static_assets[parsed.path]
                if asset_path.is_file():
                    raw = asset_path.read_bytes()
                    self.send_response(200)
                    self.send_header("Content-Type", mime)
                    self.send_header("Cache-Control", "public, max-age=3600")
                    self.send_header("Content-Length", str(len(raw)))
                    self.end_headers()
                    self.wfile.write(raw)
                else:
                    self._send_json(404, {"ok": False, "error": "asset_not_found"})
                return

            if parsed.path == "/api/state":
                if ui_seen := (window_ctrl or {}).get("ui_seen"):
                    ui_seen()
                state = backend.state_payload()
                is_maximized = (window_ctrl or {}).get("is_maximized")
                if is_maximized:
                    state["window_maximized"] = is_maximized()
                self._send_json(200, state)
                return

            if parsed.path == "/api/telemetry":
                qs = parse_qs(parsed.query)
                try:
                    hours = float((qs.get("hours") or ["24"])[0])
                except ValueError:
                    hours = 24.0
                self._send_json(200, backend.telemetry.history(hours=hours))
                return
            if parsed.path == "/api/wave":
                self._send_json(200, backend.voice.snapshot())
                return
            if parsed.path == "/api/voice/capture-devices":
                self._capture_devices()
                return

            if parsed.path == "/api/muse/diagnose":
                res = diagnose_muse_link(
                    str(backend.cfg.get("lan_ip") or ""),
                    int(backend.cfg.get("upstream_port") or 0),
                    int(backend.cfg.get("monitor_port") or 0),
                    use_monitor=bool(backend.cfg.get("muse_use_monitor", True)),
                )
                with backend._muse_lock:
                    backend._muse_diag = res
                self._send_json(200, res)
                return

            if parsed.path == "/api/screen.png":
                qs = parse_qs(parsed.query)
                force = qs.get("refresh", ["0"])[0] == "1"
                automatic = qs.get("automatic", ["0"])[0] == "1"
                is_visible = (window_ctrl or {}).get("is_visible")
                if automatic and is_visible and not is_visible():
                    self.send_response(204)
                    self.send_header("Cache-Control", "no-store")
                    self.end_headers()
                    return
                png, meta = backend.device.cached_screen()
                if (force or png is None) and backend.device.online():
                    png, meta = backend.device.capture_wifi_screen(automatic=automatic)
                    if meta.get("error") == "capture_yielded":
                        self.send_response(204)
                        self.send_header("Cache-Control", "no-store")
                        self.end_headers()
                        return
                if png:
                    self.send_response(200)
                    self.send_header("Content-Type", "image/png")
                    self.send_header("Cache-Control", "no-store")
                    self.send_header("X-Mirror-Packets", str(meta.get("packets", 0)))
                    self.send_header("X-Mirror-Expected", str(meta.get("expected", 160)))
                    self.send_header("X-Mirror-Ms", str(meta.get("elapsed_ms", 0)))
                    self.send_header("X-Mirror-ScreenOn", "1" if meta.get("screen_on", True) else "0")
                    self.send_header("Content-Length", str(len(png)))
                    self.end_headers()
                    self.wfile.write(png)
                else:
                    self._send_json(404, {"ok": False, "error": meta.get("error", "offline")})
                return

            if parsed.path == "/api/avatar.png":
                qs = parse_qs(parsed.query)
                force = qs.get("refresh", ["0"])[0] == "1"
                png = None if force else backend.device.cached_avatar()
                if png is None and backend.device.online():
                    png = backend.device.pull_avatar()
                if png:
                    self.send_response(200)
                    self.send_header("Content-Type", "image/png")
                    self.send_header("Cache-Control", "no-store")
                    self.send_header("Content-Length", str(len(png)))
                    self.end_headers()
                    self.wfile.write(png)
                else:
                    self._send_json(404, {"ok": False, "error": "no_avatar"})
                return

            if parsed.path == "/api/screenshot":
                png, msg = _capture_screenshot(backend.device)
                if png:
                    self.send_response(200)
                    self.send_header("Content-Type", "image/png")
                    self.send_header("Content-Disposition", 'attachment; filename="passport-screen.png"')
                    self.send_header("Content-Length", str(len(png)))
                    self.end_headers()
                    self.wfile.write(png)
                else:
                    self._send_json(404, {"ok": False, "error": msg})
                return

            if parsed.path == "/api/firmware/ports":
                self._send_json(200, {"ok": True, "ports": list_serial_ports()})
                return

            if parsed.path == "/api/firmware/status":
                self._send_json(200, {"ok": True, **backend.flasher.snapshot()})
                return

            if parsed.path == "/api/firmware/latest":
                self._send_json(200, firmware_latest_payload(refresh=parse_qs(parsed.query).get("refresh") == ["1"]))
                return

            self._send_json(404, {"ok": False, "error": "not_found"})

        def do_POST(self) -> None:  # noqa: N802
            parsed = urlparse(self.path)
            if not self._local_request():
                return
            if self.headers.get_content_type() != "application/json":
                self._send_json(415, {"ok": False, "error": "expected_json"})
                return

            try:
                body = self._read_json()
            except ValueError:
                self._send_json(400, {"ok": False, "error": "bad_json"})
                return

            if parsed.path == "/api/updates/check":
                if not backend.updates.checking:
                    backend.updates.wake.set()
                self._send_json(200, {"ok": True})
                return

            if parsed.path == "/api/updates/install":
                self._send_json(200, backend.updates.install(body))
                return

            if parsed.path == "/api/remote/mute":
                if type(body.get("muted")) is not bool:
                    self._send_json(400, {"ok": False, "error": "bad_args"})
                else:
                    self._send_json(200, backend.set_speaker(muted=body["muted"]))
                return

            if parsed.path == "/api/remote/settings":
                if set(body) == {"volume"} and type(body["volume"]) is int:
                    self._send_json(200, backend.set_speaker(level=max(0, min(100, body["volume"]))))
                else:
                    self._send_json(200, backend.device.rpc("settings_set", body))
                return

            if parsed.path == "/api/remote/app/enabled":
                if (not isinstance(body, dict) or type(body.get("app")) is not int
                        or body["app"] not in APP_NAMES or type(body.get("enabled")) is not bool):
                    self._send_json(400, {"ok": False, "error": "invalid_app"})
                    return
                self._send_json(200, backend.device.rpc("app_set_enabled", {
                    "app": body["app"], "enabled": body["enabled"],
                }))
                return

            if parsed.path == "/api/remote/music/qq/open":
                self._send_json(200, open_music_page(backend.device))
                return

            if parsed.path == "/api/remote/music/netease":
                res = backend.device.rpc("music_netease", {}, retries=1)
                if res.get("error") == "unknown_op":
                    res = backend.device.rpc("app_open", {"app": 13}, retries=1)
                self._send_json(200, res)
                return

            if parsed.path == "/api/remote/app":
                res = backend.device.rpc("app_open", {"app": int(body.get("app", 6))})
                self._send_json(200, res)
                return

            if parsed.path in ("/api/remote/xiaozhi", "/api/remote/xiaozhi/end"):
                op = "xiaozhi_end" if parsed.path.endswith("/end") else "xiaozhi_converse"
                self._send_json(200, backend.device.rpc(op))
                return

            if parsed.path == "/api/voice/config":
                self._send_json(200, backend.save_voice_config(body))
                return

            if parsed.path == "/api/voice/hotkey-test":
                raw_delay = body.get("delay_sec", 0.0)
                if isinstance(raw_delay, bool):
                    self._send_json(400, {"ok": False, "error": "bad_args"})
                    return
                try:
                    delay_sec = float(raw_delay)
                except (ValueError, TypeError):
                    self._send_json(400, {"ok": False, "error": "bad_args"})
                    return
                if not math.isfinite(delay_sec) or not (0.0 <= delay_sec <= 10.0):
                    self._send_json(400, {"ok": False, "error": "bad_args"})
                    return
                self._send_json(200, backend.tap_voice_hotkey(delay_sec))
                return

            if parsed.path == "/api/voice/capture-devices":
                endpoint_id = body.get("endpoint_id")
                if not isinstance(endpoint_id, str) or not endpoint_id.strip():
                    self._send_json(400, {"ok": False, "error": "请选择麦克风"})
                else:
                    self._capture_devices(endpoint_id)
                return

            if parsed.path == "/api/voice/toggle":
                backend.voice.set_enabled(bool(body.get("enabled", True)))
                self._send_json(200, {"ok": True, "enabled": backend.voice.snapshot()["enabled"]})
                return

            if parsed.path == "/api/voice/loopback":
                self._send_json(200, backend.start_mic_test(body.get("seconds", 5.0)))
                return

            if parsed.path == "/api/voice/bg_mic":
                self._send_json(200, backend.set_manual_bg_mic(bool(body.get("active", True))))
                return

            if parsed.path == "/api/muse/config":
                self._send_json(200, backend.save_muse_config(body))
                return

            if parsed.path == "/api/muse/sync_proxy":
                self._send_json(200, backend.sync_muse_proxy_to_device())
                return

            if parsed.path == "/api/tasks/reminder":
                act = body.get("action", "create")
                if act == "create":
                    try:
                        params = {
                            "title": str(body.get("title", "")).strip(),
                            "due": int(body.get("due", time.time() + 3600)),
                            "repeat_days": int(body.get("repeat_days", 0)),
                            "utc_offset_min": int(body.get("utc_offset_min", 480)),
                            "epoch": int(time.time()),
                        }
                    except (ValueError, TypeError, OverflowError):
                        self._send_json(400, {"ok": False, "error": "bad_args"})
                        return
                    res = backend.device.rpc("reminder_create", params, retries=1)
                elif act in ("done", "erase"):
                    if type(body.get("id")) is not int or body["id"] <= 0:
                        self._send_json(400, {"ok": False, "error": "bad_id"})
                        return
                    params = {"reminder_id": body["id"], "erase": act == "erase"}
                    if "due" in body:
                        if type(body["due"]) is not int or body["due"] <= 0:
                            self._send_json(400, {"ok": False, "error": "bad_args"})
                            return
                        params["expected_due"] = body["due"]
                    res = backend.device.rpc("reminder_change", params, retries=1)
                else:
                    self._send_json(400, {"ok": False, "error": "invalid_action"})
                    return
                if res.get("ok"):
                    backend.device.refresh_all()
                self._send_json(200, res)
                return

            if parsed.path == "/api/tasks/list":
                act = body.get("action", "add")
                operations = {"add": "list_item_add", "set": "list_item_set", "remove": "list_item_remove"}
                if not isinstance(act, str) or act not in operations:
                    self._send_json(400, {"ok": False, "error": "invalid_action"})
                    return
                params = {k: body[k] for k in ("list_id", "item_id", "text", "done") if k in body}
                res = backend.device.rpc(operations[act], params, retries=1)
                if res.get("ok"):
                    backend.device.refresh_all()
                self._send_json(200, res)
                return

            if parsed.path == "/api/tasks/pomodoro":
                res = backend.device.rpc("pomodoro", {"action": str(body.get("action") or "query")})
                if res.get("ok"):
                    backend.device.refresh_all()
                self._send_json(200, res)
                return

            if parsed.path == "/api/card/profile":
                res = backend.device.rpc("profile_set", body)
                if res.get("ok"):
                    backend.device.refresh_all()
                self._send_json(200, res)
                return

            if parsed.path == "/api/card/avatar":
                try:
                    res = backend.push_avatar(body)
                except Exception as exc:
                    res = {"ok": False, "error": str(exc)}
                self._send_json(200, res)
                return

            if parsed.path == "/api/pair/begin":
                self._send_json(200, backend.device.pair_begin())
                return

            if parsed.path == "/api/pair/finish":
                self._send_json(200, backend.device.pair_finish(str(body.get("code") or "")))
                return

            if parsed.path == "/api/pair/forget":
                self._send_json(200, backend.device.unpair())
                return

            if parsed.path == "/api/pet/config":
                self._send_json(200, backend.save_pet_config(body))
                return

            if parsed.path == "/api/pet/preview":
                backend.pet.preview(float(body.get("seconds") or 6.0))
                self._send_json(200, {"ok": True, "running": backend.pet.supported})
                return

            if parsed.path == "/api/pet/action":
                ok = backend.pet.trigger_action(str(body.get("action") or "pet"))
                self._send_json(200, {"ok": ok, "running": backend.pet.supported})
                return

            if parsed.path == "/api/telemetry/config":
                self._send_json(200, backend.save_alert_config(body))
                return

            if parsed.path == "/api/firmware/inspect":
                raw_path = str(body.get("path") or "").strip()
                if not raw_path:
                    self._send_json(200, {"ok": False, "error": "missing_path", "message": "请先选择固件文件。"})
                    return
                try:
                    self._send_json(200, inspect_firmware_image(raw_path))
                except ValueError as exc:
                    self._send_json(200, {"ok": False, "error": "invalid_image", "message": str(exc)})
                return

            if parsed.path == "/api/firmware/backup":
                self._send_json(200, backend.flasher.start_backup(
                    str(body.get("port") or ""),
                    str(body.get("backup_dir") or "").strip() or None,
                ))
                return

            if parsed.path == "/api/firmware/upgrade":
                self._send_json(200, backend.flasher.start_app_upgrade(
                    str(body.get("port") or ""),
                    str(body.get("path") or ""),
                    str(body.get("backup_dir") or "").strip() or None,
                    skip_backup=bool(body.get("skip_backup", False)),
                ))
                return

            if parsed.path == "/api/firmware/online-upgrade":
                dev = backend.device.snapshot()
                status = dev.get("status", {}) if dev.get("online") else {}
                locale = body.get("locale")
                if (locale not in LOCALES or body.get("confirmed") is not True
                        or (status.get("fw_locale") in LOCALES and status["fw_locale"] != locale)):
                    self._send_json(200, {"ok": False, "message": "请重新确认设备和固件语言。"})
                    return
                self._send_json(200, backend.flasher.start_online_upgrade(
                    str(body.get("port") or ""),
                    str(body.get("backup_dir") or "").strip() or None,
                    skip_backup=bool(body.get("skip_backup", False)),
                    expected_sha256=str(body.get("sha256") or ""),
                    locale=locale,
                    current_version=status.get("fw", ""),
                ))
                return

            if parsed.path == "/api/firmware/full-flash":
                self._send_json(200, backend.flasher.start_full_flash(
                    str(body.get("port") or ""),
                    str(body.get("path") or ""),
                    str(body.get("backup_dir") or "").strip() or None,
                    confirm_text=str(body.get("confirm_text") or ""),
                    skip_backup=bool(body.get("skip_backup", False)),
                ))
                return

            if parsed.path == "/api/firmware/cancel":
                self._send_json(200, backend.flasher.cancel())
                return

            if parsed.path == "/api/window/action":
                act = str(body.get("action") or "")
                fn = (window_ctrl or {}).get(act) if act in {"minimize", "toggle_maximize", "hide", "quit"} else None
                if callable(fn):
                    res = fn()
                    self._send_json(200, res if isinstance(res, dict) else {"ok": True, "maximized": bool(res)})
                else:
                    self._send_json(200, {"ok": False, "error": "no_native_window"})
                return

            self._send_json(404, {"ok": False, "error": "not_found"})

    return ThreadingHTTPServer(("127.0.0.1", port), _Handler)


def _log_dir_candidates() -> list[Path]:
    """Repo-local output/ first when running from source, else %LOCALAPPDATA%\\AI Passport\\logs."""
    if IS_MAC:
        return [Path.home() / "Library/Logs/AI Passport"]
    local = os.environ.get("LOCALAPPDATA")
    app_logs = Path(local) / "AI Passport" / "logs" if local else Path.home() / ".cache" / "ai-passport" / "logs"
    if getattr(sys, "frozen", False):
        return [app_logs]
    return [Path(__file__).resolve().parent.parent / "output", app_logs]


def _writable_log_path(name: str) -> Path:
    """First candidate log dir that can be created and written; else the last candidate."""
    dirs = _log_dir_candidates()
    for d in dirs:
        try:
            d.mkdir(parents=True, exist_ok=True)
        except OSError:
            continue
        if os.access(d, os.W_OK):
            return d / name
    return dirs[-1] / name


def _setup_windowless_logging() -> Path:
    log_path = _writable_log_path("passport-studio.log")
    if sys.stdout is None or sys.stderr is None:
        stream = None
        for cand in (log_path, Path(os.devnull)):
            try:
                if cand is log_path:
                    cand.parent.mkdir(parents=True, exist_ok=True)
                stream = open(cand, "a", encoding="utf-8", errors="replace", buffering=1)
                break
            except OSError:
                stream = None
        if stream is not None:
            if sys.stdout is None:
                sys.stdout = stream
            if sys.stderr is None:
                sys.stderr = stream
    return log_path


def _acquire_windows_single_instance() -> int | None | bool:
    """Acquire named mutex on Windows; focus existing window and return None if already running."""
    if sys.platform != "win32":
        return True
    try:
        import ctypes

        kernel32 = ctypes.windll.kernel32
        user32 = ctypes.windll.user32
        mutex = kernel32.CreateMutexW(None, False, "Local\\AIPassportStudioSingleInstance")
        if mutex:
            if kernel32.GetLastError() == 183:  # ERROR_ALREADY_EXISTS
                hwnd = user32.FindWindowW(None, "AI Passport Studio")
                if hwnd:
                    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
                    user32.SetForegroundWindow(hwnd)
                kernel32.CloseHandle(mutex)
                return None
            return int(mutex)
    except Exception:
        pass
    return True


def _attach_mac_webview(window: Any) -> bool:
    """Show the page while it loads; pywebview otherwise leaves the window blank until loading ends."""
    from webview.platforms.cocoa import BrowserView

    view = BrowserView.instances[window.uid]
    if not view.webview.window():
        view.window.setContentView_(view.webview)
        view.window.makeFirstResponder_(view.webview)
    return view.webview.window() is not None


def _watch_mac_page(page_seen: threading.Event, ui_seen: threading.Event, closed: threading.Event,
                    reload_page: Any, open_browser: Any, log_path: Path, timeout: float = 12.0) -> str:
    """Reload once if the page script never calls the local API, then fall back to the browser."""
    for attempt in (1, 2):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if ui_seen.wait(0.1):
                return "ready"
            if closed.is_set():
                return "closed"
        try:  # Finder-launched apps have no useful stderr, so write the log file directly.
            with open(log_path, "a", encoding="utf-8") as log:
                log.write(f"{time.strftime('%Y-%m-%d %H:%M:%S')} Mac page not ready, attempt {attempt}: "
                          f"macOS {platform.mac_ver()[0]} {platform.machine()}, "
                          f"page_requested={page_seen.is_set()}\n")
        except OSError:
            pass
        (reload_page if attempt == 1 else open_browser)()
    return "browser"


def run_desktop_app(port: int = 0, browser_only: bool = False, headless_check: bool = False,
                    mac_window_check: bool = False) -> int:
    mutex_handle: int | bool | None = True
    if not headless_check:
        mutex_handle = _acquire_windows_single_instance()
        if mutex_handle is None:
            return 0
    log_path = _setup_windowless_logging()
    backend = StudioBackend(start_background=not headless_check)
    window_ctrl: dict[str, Any] = {}
    server = create_http_server(backend, port=port, window_ctrl=window_ctrl)
    actual_port = int(server.server_address[1])
    url = f"http://127.0.0.1:{actual_port}/"
    srv_thread = threading.Thread(target=server.serve_forever, name="studio-http", daemon=True)
    srv_thread.start()
    backend.attach_http_base(url)

    if headless_check:
        import urllib.request

        if os.environ.get("PASSPORT_CHECK_VERSION", STUDIO_VERSION) != STUDIO_VERSION:
            return 1
        with urllib.request.urlopen(f"{url}api/state", timeout=2.0) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        assert "device" in data and "voice" in data and "muse_monitor" in data
        server.shutdown()
        server.server_close()
        backend.stop()
        import webview  # noqa: F401
        if IS_MAC:
            import sounddevice, zxingcpp  # noqa: F401
            list_serial_ports()
        else:
            import pystray  # noqa: F401
        print(f"HEADLESS_STUDIO_CHECK: PASS (port={actual_port})")
        sys.stdout.flush()
        os._exit(0)

    if browser_only:
        backend.updates.start()
        print(f"AI Passport Studio 已在浏览器模式运行: {url}")
        webbrowser.open(url)
        try:
            while True:
                time.sleep(0.5)
        except KeyboardInterrupt:
            pass
        server.shutdown()
        server.server_close()
        backend.stop()
        return 0

    import webview

    if sys.platform == "win32":
        try:
            import ctypes

            ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("AIPassport.Studio.Desktop")
        except Exception:
            pass

    webview.settings["DRAG_REGION_DIRECT_TARGET_ONLY"] = True
    force_quit = False
    win_state = {"maximized": False, "visible": True}
    loaded_icons: list[int] = []
    window = webview.create_window(
        "AI Passport Studio",
        url,
        width=1180,
        height=780,
        min_size=(940, 640),
        frameless=not IS_MAC,
        easy_drag=False,
        shadow=True,
        resizable=True,
        background_color="#EEF2F8",
    )

    def save_screenshot():
        return _save_window_screenshot(backend.device, window)

    def pick_firmware_file():
        dialog = webview.FileDialog.OPEN if hasattr(webview, "FileDialog") else webview.OPEN_DIALOG
        selected = window.create_file_dialog(dialog, file_types=("固件镜像 (*.bin)",))
        if not selected:
            return {"ok": False, "cancelled": True}
        path = selected if isinstance(selected, str) else selected[0]
        return {"ok": True, "path": str(path)}

    def pick_backup_dir():
        dialog = webview.FileDialog.FOLDER if hasattr(webview, "FileDialog") else webview.FOLDER_DIALOG
        selected = window.create_file_dialog(dialog)
        if not selected:
            return {"ok": False, "cancelled": True}
        path = selected if isinstance(selected, str) else selected[0]
        return {"ok": True, "path": str(path)}

    window.expose(save_screenshot, pick_firmware_file, pick_backup_dir)

    if IS_MAC:
        # Cocoa owns the main loop. Closing the only window also stops the local services.
        checked, attached, closed = threading.Event(), threading.Event(), threading.Event()
        page_seen, ui_seen = threading.Event(), threading.Event()
        window_ctrl.update(page_seen=page_seen.set, ui_seen=ui_seen.set)

        def attach_page():
            if _attach_mac_webview(window):
                attached.set()

        def open_in_browser():
            window.set_title("AI Passport Studio · 已在浏览器中打开，请保留此窗口")
            webbrowser.open(url)

        window.events.before_show += attach_page
        window.events.closed += closed.set

        def check_window():
            try:
                for _ in range(40):
                    if attached.is_set() and ui_seen.is_set() and window.evaluate_js("""
                        document.documentElement.dataset.platform === 'mac' &&
                        document.getElementById('windowControls').hidden &&
                        typeof window.pywebview.api.save_screenshot === 'function' &&
                        typeof openUpdates === 'function' &&
                        document.getElementById('studioCurrent').textContent.length > 0 &&
                        !document.getElementById('topCapsuleText').textContent.includes('正在连接 Studio')
                    """):
                        checked.set()
                        break
                    time.sleep(0.25)
            finally:
                window.destroy()

        try:
            if mac_window_check:
                window.events.loaded += check_window
            else:
                backend.updates.start()
                threading.Thread(target=_watch_mac_page, name="studio-mac-page", daemon=True, args=(
                    page_seen, ui_seen, closed, lambda: window.load_url(url), open_in_browser, log_path)).start()
            webview.start(gui="cocoa")
            return int(mac_window_check and not checked.is_set())
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()

    import pystray

    def _on_shown():
        if sys.platform == "win32":
            try:
                import ctypes

                user32 = ctypes.windll.user32
                dwmapi = ctypes.windll.dwmapi
                user32.FindWindowW.restype = ctypes.c_void_p
                user32.LoadImageW.restype = ctypes.c_void_p
                user32.SendMessageW.argtypes = [
                    ctypes.c_void_p,
                    ctypes.c_uint,
                    ctypes.c_size_t,
                    ctypes.c_void_p,
                ]
                hwnd = user32.FindWindowW(None, "AI Passport Studio")
                if hwnd:
                    # DWMWCP_ROUND (2): native Windows 11 rounded corners for frameless window
                    dwmapi.DwmSetWindowAttribute(ctypes.c_void_p(hwnd), 33, ctypes.byref(ctypes.c_int(2)), 4)
                    if LOGO_ICO_PATH.is_file():
                        ico_str = str(LOGO_ICO_PATH)
                        small_cx = user32.GetSystemMetrics(49) or 16
                        small_cy = user32.GetSystemMetrics(50) or 16
                        big_cx = user32.GetSystemMetrics(11) or 32
                        big_cy = user32.GetSystemMetrics(12) or 32
                        h_small = user32.LoadImageW(None, ico_str, 1, small_cx, small_cy, 0x00000010)
                        h_big = user32.LoadImageW(None, ico_str, 1, big_cx, big_cy, 0x00000010)
                        if h_small:
                            user32.SendMessageW(hwnd, 0x0080, 0, h_small)
                            loaded_icons.append(int(h_small))
                        if h_big:
                            user32.SendMessageW(hwnd, 0x0080, 1, h_big)
                            loaded_icons.append(int(h_big))
            except Exception:
                pass

    window.events.shown += _on_shown
    window.events.maximized += lambda: win_state.update(maximized=True, visible=True)
    window.events.restored += lambda: win_state.update(maximized=False, visible=True)
    window.events.minimized += lambda: win_state.update(visible=False)

    def _on_closing():
        if not force_quit:
            win_state["visible"] = False
            window.hide()
            return False
        return True

    window.events.closing += _on_closing
    marker = os.environ.pop("PASSPORT_UPDATE_MARKER", "")
    if marker:
        def _confirm_update():
            if window.evaluate_js("typeof openUpdates === 'function'"):
                Path(marker).write_text(STUDIO_VERSION, encoding="ascii")
        window.events.loaded += _confirm_update

    def _tray_open(icon, item):
        win_state["visible"] = True
        window.show()
        try:
            window.restore()
        except Exception:
            pass

    def _open_pet_settings():
        _tray_open(None, None)
        try:
            window.evaluate_js("typeof switchTab === 'function' && switchTab('pet')")
        except Exception:
            pass

    backend.pet.set_open_settings_cb(_open_pet_settings)

    def _open_updates(section="studio"):
        _tray_open(None, None)
        window.evaluate_js(f"openUpdates({json.dumps(section)})")

    def _tray_mute(icon, item):
        result = backend.set_speaker()
        if not result.get("ok"):
            backend._notify("扬声器", "设备未确认，请在 Studio 总览查看连接状态")

    def _tray_toggle_pet(icon, item):
        backend.save_pet_config({"enabled": not backend.pet.config.get("enabled", True)})

    def _tray_feed_pet(icon, item):
        if not backend.pet.trigger_action("feed"):
            backend._notify("零食罐空啦", "多敲敲键盘，每 300 键攒一份零食")

    def _tray_quit(icon, item):
        nonlocal force_quit
        force_quit = True
        icon.stop()
        window.destroy()

    def _win_minimize() -> dict[str, Any]:
        win_state["visible"] = False
        window.minimize()
        return {"ok": True, "maximized": win_state["maximized"]}

    def _win_toggle_maximize() -> dict[str, Any]:
        if win_state["maximized"]:
            window.restore()
            win_state["maximized"] = False
        else:
            window.maximize()
            win_state["maximized"] = True
        return {"ok": True, "maximized": win_state["maximized"]}

    def _win_hide() -> dict[str, Any]:
        win_state["visible"] = False
        window.hide()
        return {"ok": True, "maximized": win_state["maximized"]}

    def _win_quit() -> dict[str, Any]:
        nonlocal force_quit
        force_quit = True
        try:
            tray_icon.stop()
        except Exception:
            pass
        window.destroy()
        return {"ok": True}

    window_ctrl.update({
        "minimize": _win_minimize,
        "toggle_maximize": _win_toggle_maximize,
        "hide": _win_hide,
        "is_visible": lambda: win_state["visible"],
        "is_maximized": lambda: win_state["maximized"],
        "quit": _win_quit,
    })

    tray_menu = pystray.Menu(
        pystray.MenuItem("打开 AI Passport Studio", _tray_open, default=True),
        pystray.MenuItem("更新中心", lambda icon, item: _open_updates()),
        pystray.MenuItem("静音 / 取消静音", _tray_mute),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem(
            "显示桌面宠物 (Ctrl+Alt+P)",
            _tray_toggle_pet,
            checked=lambda item: bool(backend.pet.config.get("enabled", True)),
        ),
        pystray.MenuItem(
            lambda item: f"喂零食（剩 {int(backend.pet.config.get('treats', 0))} 份）",
            _tray_feed_pet,
            enabled=lambda item: bool(backend.pet.config.get("enabled", True)),
        ),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem("退出伴侣", _tray_quit),
    )
    class StudioIcon(pystray.Icon):
        section = None

        def _on_notify(self, wparam, lparam):
            if lparam == 0x405 and self.section:  # NIN_BALLOONUSERCLICK
                target, self.section = self.section, None
                threading.Thread(target=_open_updates, args=(target,), daemon=True).start()
                return 0
            return super()._on_notify(wparam, lparam)

    tray_icon = StudioIcon("ai-passport-studio", build_tray_icon_image(), "AI Passport Studio", tray_menu)
    threading.Thread(target=tray_icon.run, name="studio-tray", daemon=True).start()

    def _tray_notify(title: str, message: str) -> None:
        # Windows balloon / toast from the tray icon; silently skipped if unsupported.
        if getattr(tray_icon, "HAS_NOTIFICATION", True):
            tray_icon.section = None
            tray_icon.notify(message, title)

    def _update_notify(section, text):
        if not tray_icon.visible or not tray_icon.HAS_NOTIFICATION:
            raise RuntimeError("Tray not ready")
        tray_icon.section = section
        tray_icon.notify(text + "，点击查看更新。", "AI Passport Studio 有可用更新")

    backend.notify_cb = _tray_notify
    backend.tray_refresh_cb = tray_icon.update_menu
    backend.updates.start(_update_notify, _win_quit)

    try:
        webview.start(
            gui="edgechromium",
            icon=str(LOGO_ICO_PATH) if LOGO_ICO_PATH.is_file() else None,
        )
    except Exception as exc:
        import traceback

        traceback.print_exc()
        try:
            log_path.parent.mkdir(parents=True, exist_ok=True)
            with open(log_path, "a", encoding="utf-8", errors="replace") as lf:
                lf.write(f"\n[webview error] {exc}\n")
                traceback.print_exc(file=lf)
        except OSError:
            pass
        webbrowser.open(url)
    finally:
        force_quit = True
        try:
            tray_icon.stop()
        except Exception:
            pass
        server.shutdown()
        server.server_close()
        backend.stop()
        if sys.platform == "win32" and loaded_icons:
            try:
                import ctypes

                user32 = ctypes.windll.user32
                user32.DestroyIcon.argtypes = [ctypes.c_void_p]
                for hicon in loaded_icons:
                    user32.DestroyIcon(ctypes.c_void_p(hicon))
            except Exception:
                pass
            loaded_icons.clear()
        if isinstance(mutex_handle, int) and not isinstance(mutex_handle, bool):
            try:
                import ctypes

                ctypes.windll.kernel32.CloseHandle(mutex_handle)
            except Exception:
                pass
    return 0


def main() -> int:
    if IS_MAC and getattr(sys, "frozen", False):
        import certifi
        os.environ.setdefault("SSL_CERT_FILE", certifi.where())
    if len(sys.argv) >= 2 and sys.argv[1] == "--pet-overlay":
        import pet_overlay

        return pet_overlay.main(sys.argv[2:])
    if len(sys.argv) >= 2 and sys.argv[1] == "--esptool":
        import esptool

        sys.argv = ["esptool", *sys.argv[2:]]
        esptool._main()
        return 0
    ap = argparse.ArgumentParser(description="AI Passport Studio 电脑伴侣桌面应用")
    ap.add_argument("--mac-window-check", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--port", type=int, default=0, help="指定本地 UI 服务端口（默认自动分配）")
    ap.add_argument("--browser", action="store_true", help="使用系统浏览器打开而不启动桌面窗口")
    ap.add_argument("--headless-check", action="store_true", help="运行无窗口自检并退出")
    args = ap.parse_args()
    return run_desktop_app(port=args.port, browser_only=args.browser, headless_check=args.headless_check,
                           mac_window_check=IS_MAC and args.mac_window_check)


if __name__ == "__main__":
    sys.exit(main())
