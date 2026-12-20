"""Studio-wide update state, shared by the webview and Windows tray."""

import json
import sys
import threading
import time

from firmware_flasher import default_backup_dir
from firmware_update import LOCALES, _write_cache, is_newer, release_status, version_key
from studio_install import prepare
from studio_version import STUDIO_VERSION


class UpdateCenter:
    def __init__(self, device, flasher, directory=None):
        self.device = device
        self.flasher = flasher
        self.directory = directory or default_backup_dir().parent
        self.seen_path = self.directory / "update-notifications.json"
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.wake = threading.Event()
        self.quit = self.notify = None
        self.results = {}
        self.checking = self.installing = False
        self.message = ""
        self.seen = {}

    def start(self, notify=None, quit_app=None):
        self.notify, self.quit = notify, quit_app
        try:
            seen = json.loads(self.seen_path.read_text(encoding="utf-8"))
            if isinstance(seen, dict):
                self.seen = seen
        except (OSError, ValueError):
            pass
        threading.Thread(target=self._loop, daemon=True, name="studio-updates").start()

    def _loop(self):
        due = 0
        while not self.stop.is_set():
            if self.wake.is_set() or time.monotonic() >= due:
                refresh = self.wake.is_set()
                self.wake.clear()
                self._check(refresh)
                due = time.monotonic() + 6 * 3600
            self._remind()
            self.wake.wait(5)

    def _check(self, refresh):
        self.checking = True
        try:
            results = {}
            channels = LOCALES if sys.platform == "darwin" else ("studio", *LOCALES)
            for channel in channels:
                if self.stop.is_set():
                    return
                try:
                    result = release_status(channel=channel, refresh=refresh, cache_dir=self.directory)
                    info = result.get("release")
                    if info:
                        result["release"] = {k: info[k] for k in ("version", "sha256", "url", "size")}
                    results[channel] = result
                except Exception:
                    results[channel] = {"ok": False, "source": "offline"}
            self.results = results
        finally:
            self.checking = False

    def _available(self, dev):
        found = {}
        def newer(channel, current):
            result = self.results.get(channel, {})
            info = result.get("release")
            if result.get("ok") and info and is_newer(info["version"], current):
                return info["version"]
            return ""

        client = newer("studio", STUDIO_VERSION)
        if client:
            found["studio"] = client
        status = dev.get("status", {}) if dev.get("online") else {}
        if not isinstance(status.get("fw"), str):
            return found
        locale = status.get("fw_locale")
        channels = [locale] if locale in LOCALES else LOCALES
        versions = [newer(c, status.get("fw")) for c in channels]
        if any(versions):
            found["firmware"] = max(filter(bool, versions), key=version_key)
        return found

    def _remind(self):
        if not self.notify or self.installing or self.stop.is_set():
            return
        found = {k: v for k, v in self._available(self.device.snapshot()).items() if self.seen.get(k) != v}
        if not found:
            return
        labels = {"studio": "桌面客户端", "firmware": "设备固件"}
        try:
            self.notify(next(iter(found)), "、".join(f"{labels[k]} {v}" for k, v in found.items()))
        except Exception:
            return
        self.seen.update(found)
        _write_cache(self.seen_path, self.seen)

    def snapshot(self, dev):
        return dict(version=STUDIO_VERSION, results=self.results, available=self._available(dev),
                    checking=self.checking or self.wake.is_set(), installing=self.installing,
                    message=self.message, portable=bool(self.quit and getattr(sys, "frozen", False)))

    def install(self, body):
        if sys.platform == "darwin":
            return {"ok": False, "message": "Mac 版请手动更新。"}
        with self.lock:
            result = self.results.get("studio", {})
            info = result.get("release") or {}
            if (not self.quit or not getattr(sys, "frozen", False) or self.checking
                    or body.get("confirmed") is not True or not result.get("ok")
                    or not is_newer(info.get("version"), STUDIO_VERSION)
                    or info.get("sha256") != body.get("sha256") or info["version"] != body.get("version")):
                return {"ok": False, "message": "请在 Windows 便携版中重新检查并确认更新。"}
            if not self.flasher.reserve_for_studio(True):
                return {"ok": False, "message": "请等待当前升级或备份完成。"}
            self.installing = True
            self.message = "正在核对已确认的版本…"
            threading.Thread(target=self._install, args=((info["version"], info["sha256"]),),
                             name="studio-install", daemon=True).start()
            return {"ok": True}

    def _install(self, expected):
        try:
            prepare(expected, lambda msg: setattr(self, "message", msg), self.directory)
            self.message = "自检通过，正在重启…"
            self.quit()
            return
        except ValueError as exc:
            self.message = str(exc)
        except Exception:
            self.message = "更新失败，已保留当前版本。请检查网络、目录写入权限和可用空间。"
        self.installing = False
        self.flasher.reserve_for_studio(False)
