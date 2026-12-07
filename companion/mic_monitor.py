"""Pure-ctypes Windows WASAPI capture session monitor for CABLE Output auto-mic activation."""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import sys
import threading
import time
from typing import Any, Callable


def filter_active_sessions(
    sessions: list[dict[str, Any]],
    *,
    ignore_system_settings: bool = True,
    self_pid: int | None = None,
) -> tuple[list[str], list[str], list[dict[str, Any]]]:
    """Filter active capture sessions into (trigger_apps, ignored_apps, normalized_sessions)."""
    if self_pid is None:
        self_pid = os.getpid()
    triggers: list[str] = []
    ignored: list[str] = []
    normalized: list[dict[str, Any]] = []
    seen_trig: set[str] = set()
    seen_ign: set[str] = set()

    for sess in sessions:
        pid = int(sess.get("pid") or 0)
        is_sys = bool(sess.get("is_system_sounds", False))
        state = int(sess.get("state") or 0)
        name = str(sess.get("name") or f"pid-{pid}")
        if state != 1 or is_sys or pid <= 0 or pid == self_pid:
            continue
        is_settings = name.lower() == "systemsettings.exe"
        row = {"pid": pid, "name": name, "ignored": bool(ignore_system_settings and is_settings)}
        normalized.append(row)
        if row["ignored"]:
            if name not in seen_ign:
                seen_ign.add(name)
                ignored.append(name)
        else:
            if name not in seen_trig:
                seen_trig.add(name)
                triggers.append(name)
    return triggers, ignored, normalized


if sys.platform == "win32":
    class _GUID(ctypes.Structure):
        _fields_ = [
            ("Data1", wintypes.DWORD),
            ("Data2", wintypes.WORD),
            ("Data3", wintypes.WORD),
            ("Data4", ctypes.c_ubyte * 8),
        ]

    class _PROPERTYKEY(ctypes.Structure):
        _fields_ = [("fmtid", _GUID), ("pid", wintypes.DWORD)]

    class _PROPVARIANT(ctypes.Structure):
        _fields_ = [
            ("vt", wintypes.WORD),
            ("wReserved1", wintypes.WORD),
            ("wReserved2", wintypes.WORD),
            ("wReserved3", wintypes.WORD),
            ("pwszVal", ctypes.c_void_p),
            ("pad", ctypes.c_void_p),
        ]

    def _make_guid(spec: str) -> _GUID:
        s = spec.strip("{}")
        p = s.split("-")
        tail = bytes.fromhex(p[3] + p[4])
        return _GUID(int(p[0], 16), int(p[1], 16), int(p[2], 16), (ctypes.c_ubyte * 8)(*tail))

    _CLSID_MMDeviceEnumerator = _make_guid("{BCDE0395-E52F-467C-8E3D-C4579291692E}")
    _IID_IMMDeviceEnumerator = _make_guid("{A95664D2-9614-4F35-A746-DE8DB63617E6}")
    _IID_IAudioSessionManager2 = _make_guid("{77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F}")
    _IID_IAudioSessionControl2 = _make_guid("{BFB7FF88-7239-4FC9-8FA2-07C950BE9C6D}")
    _PKEY_Device_FriendlyName = _PROPERTYKEY(
        _make_guid("{A45C254E-DF1C-4EFD-8020-67D146A850E0}"), 14
    )

    _KERNEL32 = ctypes.windll.kernel32
    _OLE32 = ctypes.oledll.ole32
    _PROCESS_QUERY_LIMITED_INFORMATION = 0x1000

    def _vcall(ptr: ctypes.c_void_p, idx: int, restype: Any, *argtypes: Any) -> Any:
        vtbl = ctypes.cast(ptr, ctypes.POINTER(ctypes.c_void_p)).contents.value
        fn_addr = ctypes.cast(vtbl, ctypes.POINTER(ctypes.c_void_p))[idx]
        return ctypes.WINFUNCTYPE(restype, ctypes.c_void_p, *argtypes)(fn_addr)

    def _release(ptr: ctypes.c_void_p) -> None:
        if ptr and getattr(ptr, "value", None):
            try:
                _vcall(ptr, 2, ctypes.c_ulong)(ptr)
            except Exception:
                pass

    def _pid_to_exe(pid: int) -> str:
        if pid <= 0:
            return "pid-0"
        handle = _KERNEL32.OpenProcess(_PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
        if not handle:
            return f"pid-{pid}"
        try:
            buf = ctypes.create_unicode_buffer(512)
            size = wintypes.DWORD(512)
            if _KERNEL32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
                return Path(buf.value).name or f"pid-{pid}"
            return f"pid-{pid}"
        finally:
            _KERNEL32.CloseHandle(handle)

    def _probe_wasapi_capture(capture_substr: str) -> tuple[bool, str, list[dict[str, Any]]]:
        enum_ptr = ctypes.c_void_p()
        hr = _OLE32.CoCreateInstance(
            ctypes.byref(_CLSID_MMDeviceEnumerator),
            None,
            23,  # CLSCTX_ALL
            ctypes.byref(_IID_IMMDeviceEnumerator),
            ctypes.byref(enum_ptr),
        )
        if hr != 0 or not enum_ptr.value:
            raise OSError(f"CoCreateInstance IMMDeviceEnumerator failed: {hr:#x}")

        coll_ptr = ctypes.c_void_p()
        found_dev = False
        found_name = ""
        sessions: list[dict[str, Any]] = []
        try:
            hr = _vcall(
                enum_ptr, 3, ctypes.c_long, ctypes.c_int, wintypes.DWORD, ctypes.POINTER(ctypes.c_void_p)
            )(enum_ptr, 1, 1, ctypes.byref(coll_ptr))  # eCapture=1, DEVICE_STATE_ACTIVE=1
            if hr != 0 or not coll_ptr.value:
                return False, "", []
            cnt = wintypes.UINT(0)
            _vcall(coll_ptr, 3, ctypes.c_long, ctypes.POINTER(wintypes.UINT))(coll_ptr, ctypes.byref(cnt))
            needle = capture_substr.lower()

            for i in range(cnt.value):
                dev_ptr = ctypes.c_void_p()
                if (
                    _vcall(coll_ptr, 4, ctypes.c_long, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p))(
                        coll_ptr, i, ctypes.byref(dev_ptr)
                    )
                    != 0
                    or not dev_ptr.value
                ):
                    continue
                try:
                    name = ""
                    store_ptr = ctypes.c_void_p()
                    if (
                        _vcall(dev_ptr, 4, ctypes.c_long, wintypes.DWORD, ctypes.POINTER(ctypes.c_void_p))(
                            dev_ptr, 0, ctypes.byref(store_ptr)
                        )
                        == 0
                        and store_ptr.value
                    ):
                        try:
                            pv = _PROPVARIANT()
                            if (
                                _vcall(
                                    store_ptr,
                                    5,
                                    ctypes.c_long,
                                    ctypes.POINTER(_PROPERTYKEY),
                                    ctypes.POINTER(_PROPVARIANT),
                                )(store_ptr, ctypes.byref(_PKEY_Device_FriendlyName), ctypes.byref(pv))
                                == 0
                            ):
                                if pv.vt == 31 and pv.pwszVal:
                                    name = ctypes.wstring_at(pv.pwszVal)
                                _OLE32.PropVariantClear(ctypes.byref(pv))
                        finally:
                            _release(store_ptr)

                    if needle not in name.lower():
                        continue
                    found_dev = True
                    found_name = name

                    mgr_ptr = ctypes.c_void_p()
                    if (
                        _vcall(
                            dev_ptr,
                            3,
                            ctypes.c_long,
                            ctypes.POINTER(_GUID),
                            wintypes.DWORD,
                            ctypes.c_void_p,
                            ctypes.POINTER(ctypes.c_void_p),
                        )(dev_ptr, ctypes.byref(_IID_IAudioSessionManager2), 23, None, ctypes.byref(mgr_ptr))
                        != 0
                        or not mgr_ptr.value
                    ):
                        continue
                    try:
                        se_ptr = ctypes.c_void_p()
                        if (
                            _vcall(mgr_ptr, 5, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(
                                mgr_ptr, ctypes.byref(se_ptr)
                            )
                            != 0
                            or not se_ptr.value
                        ):
                            continue
                        try:
                            sc = ctypes.c_int(0)
                            _vcall(se_ptr, 3, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(se_ptr, ctypes.byref(sc))
                            for j in range(sc.value):
                                ctl_ptr = ctypes.c_void_p()
                                if (
                                    _vcall(
                                        se_ptr, 4, ctypes.c_long, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p)
                                    )(se_ptr, j, ctypes.byref(ctl_ptr))
                                    != 0
                                    or not ctl_ptr.value
                                ):
                                    continue
                                try:
                                    st = ctypes.c_int(0)
                                    if (
                                        _vcall(ctl_ptr, 3, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(
                                            ctl_ptr, ctypes.byref(st)
                                        )
                                        != 0
                                        or st.value != 1
                                    ):
                                        continue
                                    ctl2_ptr = ctypes.c_void_p()
                                    pid = wintypes.DWORD(0)
                                    is_sys = False
                                    if (
                                        _vcall(
                                            ctl_ptr,
                                            0,
                                            ctypes.c_long,
                                            ctypes.POINTER(_GUID),
                                            ctypes.POINTER(ctypes.c_void_p),
                                        )(ctl_ptr, ctypes.byref(_IID_IAudioSessionControl2), ctypes.byref(ctl2_ptr))
                                        == 0
                                        and ctl2_ptr.value
                                    ):
                                        try:
                                            _vcall(ctl2_ptr, 14, ctypes.c_long, ctypes.POINTER(wintypes.DWORD))(
                                                ctl2_ptr, ctypes.byref(pid)
                                            )
                                            sys_hr = _vcall(ctl2_ptr, 15, ctypes.c_long)(ctl2_ptr)
                                            is_sys = sys_hr == 0
                                        finally:
                                            _release(ctl2_ptr)
                                    if pid.value:
                                        sessions.append({
                                            "pid": int(pid.value),
                                            "name": _pid_to_exe(int(pid.value)),
                                            "state": 1,
                                            "is_system_sounds": is_sys,
                                        })
                                finally:
                                    _release(ctl_ptr)
                        finally:
                            _release(se_ptr)
                    finally:
                        _release(mgr_ptr)
                finally:
                    _release(dev_ptr)
            return found_dev, found_name, sessions
        finally:
            _release(coll_ptr)
            _release(enum_ptr)


class WindowsMicMonitor:
    """Monitors active Windows capture sessions on CABLE Output without opening an audio stream."""

    def __init__(
        self,
        capture_substr: str = "CABLE Output",
        ignore_system_settings: bool = True,
        on_change: Callable[[list[str]], None] | None = None,
        poll_interval: float = 0.06,
    ) -> None:
        self._capture_substr = capture_substr
        self._ignore_system_settings = bool(ignore_system_settings)
        self._on_change = on_change
        self._poll_interval = max(0.03, float(poll_interval))
        self._lock = threading.Lock()
        self._running = False
        self._thread: threading.Thread | None = None
        self._supported = sys.platform == "win32"
        self._capture_device_found = False
        self._capture_device_name = ""
        self._raw_sessions: list[dict[str, Any]] = []
        self._apps: list[str] = []
        self._ignored_apps: list[str] = []
        self._active_sessions: list[dict[str, Any]] = []
        self._error = "" if self._supported else "仅支持 Windows WASAPI 录音会话检测"

    def set_ignore_system_settings(self, ignore: bool) -> None:
        with self._lock:
            self._ignore_system_settings = bool(ignore)
            apps, ignored, norm = filter_active_sessions(
                self._raw_sessions, ignore_system_settings=self._ignore_system_settings
            )
            self._apps = apps
            self._ignored_apps = ignored
            self._active_sessions = norm

    def start(self) -> None:
        if not self._supported:
            return
        with self._lock:
            if self._running:
                return
            self._running = True
            self._thread = threading.Thread(target=self._run, name="win-mic-monitor", daemon=True)
            self._thread.start()

    def stop(self) -> None:
        with self._lock:
            self._running = False
            th = self._thread
            self._thread = None
        if th is not None and th.is_alive():
            th.join(timeout=1.5)

    def poll_once(self) -> dict[str, Any]:
        if sys.platform != "win32":
            return self.snapshot()
        com_ok = False
        try:
            _OLE32.CoInitializeEx(None, 0)
            com_ok = True
            found, name, sessions = _probe_wasapi_capture(self._capture_substr)
            with self._lock:
                self._capture_device_found = found
                self._capture_device_name = name
                self._raw_sessions = sessions
                apps, ignored, norm = filter_active_sessions(
                    sessions, ignore_system_settings=self._ignore_system_settings
                )
                self._apps = apps
                self._ignored_apps = ignored
                self._active_sessions = norm
                self._error = ""
        except Exception as exc:
            with self._lock:
                self._error = str(exc)
        finally:
            if com_ok:
                try:
                    _OLE32.CoUninitialize()
                except Exception:
                    pass
        return self.snapshot()

    def _run(self) -> None:
        com_ok = False
        try:
            _OLE32.CoInitializeEx(None, 0)
            com_ok = True
        except Exception as exc:
            with self._lock:
                self._error = str(exc)
            return

        try:
            while True:
                with self._lock:
                    if not self._running:
                        break
                    ignore_ss = self._ignore_system_settings
                try:
                    found, name, sessions = _probe_wasapi_capture(self._capture_substr)
                    apps, ignored, norm = filter_active_sessions(
                        sessions, ignore_system_settings=ignore_ss
                    )
                    changed = False
                    with self._lock:
                        prev_apps = list(self._apps)
                        self._capture_device_found = found
                        self._capture_device_name = name
                        self._raw_sessions = sessions
                        self._apps = apps
                        self._ignored_apps = ignored
                        self._active_sessions = norm
                        self._error = ""
                        changed = (apps != prev_apps)
                        cb = self._on_change
                    if changed and cb is not None:
                        try:
                            cb(list(apps))
                        except Exception:
                            pass
                except Exception as exc:
                    with self._lock:
                        self._error = str(exc)
                time.sleep(self._poll_interval)
        finally:
            if com_ok:
                try:
                    _OLE32.CoUninitialize()
                except Exception:
                    pass

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return {
                "supported": self._supported,
                "running": self._running,
                "capture_device_found": self._capture_device_found,
                "capture_device_name": self._capture_device_name,
                "active": bool(self._apps),
                "apps": list(self._apps),
                "ignored_apps": list(self._ignored_apps),
                "active_sessions": list(self._active_sessions),
                "ignore_system_settings": self._ignore_system_settings,
                "error": self._error,
            }
