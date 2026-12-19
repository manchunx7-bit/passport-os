"""Windows native transparent WebView2 overlay host for the 3D desktop pet.

Runs as a lightweight helper child process (spawned by DesktopPet) on an STA thread:
- Pure Win32 WS_POPUP window with WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE
- Hosts CoreWebView2Controller directly (bypassing WinForms Form grey background issues)
- DefaultBackgroundColor = Color.FromArgb(0, 0, 0, 0) for crisp per-pixel WebGL2 + CSS alpha
- Dynamic click-through: sets WS_EX_TRANSPARENT | WS_EX_LAYERED on empty pixels, clears both when cursor
  is over the 3D pet or context menu so the pet can be petted, clicked, dragged, and right-clicked
- Native SetWindowPos multi-monitor drag with velocity streaming for dizzy shake detection
- Password privacy: polls UI Automation for a focused password field; while one is focused the pet
  covers its eyes and key events are dropped here (and the parent is told to stop forwarding them)
- Exits immediately on stdin EOF so it can never outlive the parent Studio process.
"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import json
import os
import queue
import sys
import tempfile
import threading
import time
from typing import Any


BASE_W = 420
BASE_H = 320
MENU_MIN_W = 448
MENU_MIN_H = 456

GWL_EXSTYLE = -20
WS_POPUP = 0x80000000
WS_EX_TOPMOST = 0x00000008
WS_EX_TRANSPARENT = 0x00000020
WS_EX_TOOLWINDOW = 0x00000080
WS_EX_LAYERED = 0x00080000
WS_EX_NOREDIRECTIONBITMAP = 0x00200000
WS_EX_NOACTIVATE = 0x08000000

SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOZORDER = 0x0004
SWP_NOACTIVATE = 0x0010
SWP_FRAMECHANGED = 0x0020

VK_LBUTTON = 0x01
VK_RBUTTON = 0x02
VK_ESCAPE = 0x1B
VK_MENU = 0x12
MONITOR_DEFAULTTONEAREST = 2


def _emit(obj: dict[str, Any]) -> None:
    try:
        sys.stdout.write(json.dumps(obj, ensure_ascii=True) + "\n")
        sys.stdout.flush()
    except Exception:
        pass


def snap_overlay_pos(
    pos_x: int,
    pos_y: int,
    w: int,
    h: int,
    work_rect: tuple[int, int, int, int],
    vx: float = 0.0,
    corner: str = "right",
) -> tuple[int, int, str | None, bool, bool]:
    """Snap overlay near monitor work-area edges and detect flick-to-peek gestures.

    Returns (pos_x, pos_y, snapped_corner, flick_peek, snapped_bottom).
    """
    left, top, right, bottom = work_rect
    margin = int(w * 0.02)
    snap = 32
    left_x = left + margin
    right_x = right - w - margin
    bottom_y = bottom - h

    snapped_corner: str | None = None
    flick_peek = False
    snapped_bottom = False

    if vx < -2.6 and pos_x <= left_x + 72:
        pos_x = left_x
        snapped_corner = "left"
        flick_peek = True
    elif vx > 2.6 and pos_x >= right_x - 72:
        pos_x = right_x
        snapped_corner = "right"
        flick_peek = True
    elif abs(pos_x - left_x) <= snap:
        pos_x = left_x
        snapped_corner = "left"
    elif abs(pos_x - right_x) <= snap:
        pos_x = right_x
        snapped_corner = "right"

    if abs(pos_y - bottom_y) <= snap:
        pos_y = bottom_y
        snapped_bottom = True

    return int(pos_x), int(pos_y), snapped_corner, flick_peek, snapped_bottom


def compute_menu_window_rect(
    pet_x: int,
    pet_y: int,
    pet_w: int,
    pet_h: int,
    min_w: int,
    min_h: int,
    work_rect: tuple[int, int, int, int],
) -> tuple[int, int, int, int, int, int]:
    """Expand overlay window to fit the context menu with clean shadow margin.

    Returns (win_x, win_y, win_w, win_h, pet_ox, pet_oy).
    """
    left, top, right, bottom = work_rect
    win_w = min(max(pet_w, min_w), max(1, right - left))
    win_h = min(max(pet_h, min_h), max(1, bottom - top))
    win_x = pet_x + (pet_w - win_w) // 2
    win_y = pet_y + pet_h - win_h
    win_x = max(left, min(max(left, right - win_w), win_x))
    win_y = max(top, min(max(top, bottom - win_h), win_y))
    return int(win_x), int(win_y), int(win_w), int(win_h), int(pet_x - win_x), int(pet_y - win_y)


class _OverlayHost:
    def __init__(self, url: str, cache_dir: str = "") -> None:
        import inspect
        import clr
        import webview

        lib = os.path.join(os.path.dirname(inspect.getfile(webview)), "lib")
        clr.AddReference("System.Drawing")
        clr.AddReference("System.Threading")
        clr.AddReference(os.path.join(lib, "Microsoft.Web.WebView2.Core.dll"))

        import System
        import System.Drawing as SD
        import System.Threading as ST
        import Microsoft.Web.WebView2.Core as WVC

        self.System = System
        self.SD = SD
        self.ST = ST
        self.WVC = WVC

        self.url = url
        self.cache_dir = cache_dir
        self.inbox: queue.Queue[dict[str, Any] | None] = queue.Queue()
        self.hwnd = None
        self.ctrl = None
        self.wv = None
        self.ready = False
        self.visible = False
        self.click_through = True
        self.scale = 1.0
        self.corner = "right"
        self.custom_pos: list[int] | None = None
        self.w = BASE_W
        self.h = BASE_H
        self.pos_x = 0
        self.pos_y = 0
        self._menu_open = False
        self._active_x = 0
        self._active_y = 0
        self._active_w = BASE_W
        self._active_h = BASE_H
        self._prev_lbtn = False
        self._prev_rbtn = False
        self._prev_esc = False
        self.dragging = False
        self._drag_off_x = 0
        self._drag_off_y = 0
        self._drag_prev_x = 0
        self._drag_prev_y = 0
        self._drag_prev_t = 0.0
        self._last_drag_vx = 0.0
        self._last_cursor_t = 0.0
        self._stop = False
        self._delegates: list[Any] = []
        self.privacy_guard = True
        self.privacy = False
        self._automation_element = None

        self._init_win32()

    def _init_win32(self) -> None:
        ct = ctypes
        wt = wintypes
        u = ct.WinDLL("user32", use_last_error=True)
        k = ct.WinDLL("kernel32", use_last_error=True)
        dwm = ct.WinDLL("dwmapi", use_last_error=True)
        self.u = u
        self.k = k
        self.dwm = dwm

        LRESULT = ct.c_ssize_t
        WNDPROC = ct.WINFUNCTYPE(LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)

        class WNDCLASSEXW(ct.Structure):
            _fields_ = [
                ("cbSize", wt.UINT), ("style", wt.UINT), ("lpfnWndProc", WNDPROC),
                ("cbClsExtra", ct.c_int), ("cbWndExtra", ct.c_int), ("hInstance", wt.HINSTANCE),
                ("hIcon", wt.HICON), ("hCursor", wt.HANDLE), ("hbrBackground", wt.HBRUSH),
                ("lpszMenuName", wt.LPCWSTR), ("lpszClassName", wt.LPCWSTR), ("hIconSm", wt.HICON),
            ]

        class MONITORINFO(ct.Structure):
            _fields_ = [("cbSize", wt.DWORD), ("rcMonitor", wt.RECT), ("rcWork", wt.RECT), ("dwFlags", wt.DWORD)]

        self.WNDCLASSEXW = WNDCLASSEXW
        self.MONITORINFO = MONITORINFO
        self.WNDPROC = WNDPROC

        u.DefWindowProcW.restype = LRESULT
        u.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
        u.CreateWindowExW.restype = wt.HWND
        u.CreateWindowExW.argtypes = [
            wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD,
            ct.c_int, ct.c_int, ct.c_int, ct.c_int,
            wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID,
        ]
        u.GetWindowLongPtrW.restype = ct.c_ssize_t
        u.GetWindowLongPtrW.argtypes = [wt.HWND, ct.c_int]
        u.SetWindowLongPtrW.restype = ct.c_ssize_t
        u.SetWindowLongPtrW.argtypes = [wt.HWND, ct.c_int, ct.c_ssize_t]
        u.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ct.c_int, ct.c_int, ct.c_int, ct.c_int, wt.UINT]
        u.ShowWindow.argtypes = [wt.HWND, ct.c_int]
        u.DestroyWindow.argtypes = [wt.HWND]
        u.GetDpiForWindow.argtypes = [wt.HWND]
        u.GetCursorPos.argtypes = [ct.POINTER(wt.POINT)]
        u.GetAsyncKeyState.argtypes = [ct.c_int]
        u.GetAsyncKeyState.restype = ct.c_short
        u.MonitorFromPoint.restype = wt.HMONITOR
        u.MonitorFromPoint.argtypes = [wt.POINT, wt.DWORD]
        u.GetMonitorInfoW.argtypes = [wt.HMONITOR, ct.POINTER(MONITORINFO)]
        u.GetSystemMetrics.argtypes = [ct.c_int]
        u.GetSystemMetrics.restype = ct.c_int
        k.GetModuleHandleW.restype = wt.HMODULE

    def _apply_click_through(self, ignore: bool) -> None:
        if not self.hwnd or self.dragging:
            return
        if ignore == self.click_through:
            return
        self.click_through = ignore
        ex = self.u.GetWindowLongPtrW(self.hwnd, GWL_EXSTYLE)
        if ignore:
            new_ex = ex | WS_EX_TRANSPARENT | WS_EX_LAYERED
        else:
            new_ex = ex & ~WS_EX_TRANSPARENT & ~WS_EX_LAYERED
        if new_ex != ex:
            self.u.SetWindowLongPtrW(self.hwnd, GWL_EXSTYLE, new_ex)
            self.u.SetWindowPos(
                self.hwnd, None, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED,
            )

    def _get_dpi_scale(self) -> float:
        try:
            dpi = self.u.GetDpiForWindow(self.hwnd) or 96
        except Exception:
            dpi = 96
        return dpi / 96.0

    def _get_work_rect_for_pet(self) -> tuple[int, int, int, int]:
        pt = wintypes.POINT(self.pos_x + self.w // 2, self.pos_y + self.h // 2)
        mon = self.u.MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST)
        mi = self.MONITORINFO()
        mi.cbSize = ctypes.sizeof(self.MONITORINFO)
        self.u.GetMonitorInfoW(mon, ctypes.byref(mi))
        wa = mi.rcWork
        return (wa.left, wa.top, wa.right, wa.bottom)

    def _set_menu_open(self, open_flag: bool) -> None:
        if not self.hwnd or open_flag == self._menu_open:
            return
        self._menu_open = open_flag
        dpi_k = self._get_dpi_scale()
        if open_flag:
            wa = self._get_work_rect_for_pet()
            mx, my, mw, mh, ox, oy = compute_menu_window_rect(
                self.pos_x, self.pos_y, self.w, self.h,
                int(round(MENU_MIN_W * dpi_k)),
                int(round(MENU_MIN_H * dpi_k)),
                wa,
            )
            self._active_x, self._active_y, self._active_w, self._active_h = mx, my, mw, mh
            self.u.SetWindowPos(
                self.hwnd, ctypes.c_void_p(-1), mx, my, mw, mh, SWP_NOACTIVATE
            )
            if self.ctrl is not None:
                self.ctrl.Bounds = self.SD.Rectangle(0, 0, mw, mh)
            self._apply_click_through(False)
            self._prev_lbtn = (self.u.GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0
            self._prev_rbtn = (self.u.GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0
            self._prev_esc = (self.u.GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0
            self._post_js({
                "type": "menu_bounds",
                "open": True,
                "petRect": {
                    "x": ox / dpi_k,
                    "y": oy / dpi_k,
                    "w": self.w / dpi_k,
                    "h": self.h / dpi_k,
                },
            })
        else:
            self._active_x, self._active_y, self._active_w, self._active_h = self.pos_x, self.pos_y, self.w, self.h
            self.u.SetWindowPos(
                self.hwnd, ctypes.c_void_p(-1), self.pos_x, self.pos_y, self.w, self.h, SWP_NOACTIVATE
            )
            if self.ctrl is not None:
                self.ctrl.Bounds = self.SD.Rectangle(0, 0, self.w, self.h)
            self._post_js({"type": "menu_bounds", "open": False})

    def _compute_size_and_pos(self) -> None:
        if self._menu_open:
            self._menu_open = False
            self._post_js({"type": "close_menu"})
        k = self._get_dpi_scale() * max(0.7, min(1.4, self.scale))
        self.w = int(round(BASE_W * k))
        self.h = int(round(BASE_H * k))

        if isinstance(self.custom_pos, (list, tuple)) and len(self.custom_pos) == 2:
            vx = self.u.GetSystemMetrics(76)  # SM_XVIRTUALSCREEN
            vy = self.u.GetSystemMetrics(77)
            vw = self.u.GetSystemMetrics(78) or 1920
            vh = self.u.GetSystemMetrics(79) or 1080
            self.pos_x = max(vx - self.w // 3, min(vx + vw - self.w * 2 // 3, int(self.custom_pos[0])))
            self.pos_y = max(vy - self.h // 3, min(vy + vh - self.h * 2 // 3, int(self.custom_pos[1])))
        else:
            pt = wintypes.POINT()
            self.u.GetCursorPos(ctypes.byref(pt))
            mon = self.u.MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST)
            mi = self.MONITORINFO()
            mi.cbSize = ctypes.sizeof(self.MONITORINFO)
            self.u.GetMonitorInfoW(mon, ctypes.byref(mi))
            wa = mi.rcWork
            margin = int(self.w * 0.02)
            self.pos_y = wa.bottom - self.h
            self.pos_x = (wa.left + margin) if self.corner == "left" else (wa.right - self.w - margin)

        self._active_x, self._active_y, self._active_w, self._active_h = self.pos_x, self.pos_y, self.w, self.h
        self.u.SetWindowPos(
            self.hwnd, ctypes.c_void_p(-1), self.pos_x, self.pos_y, self.w, self.h, SWP_NOACTIVATE
        )
        if self.ctrl is not None:
            self.ctrl.Bounds = self.SD.Rectangle(0, 0, self.w, self.h)

    def _set_visible(self, show: bool) -> None:
        if not self.hwnd or show == self.visible:
            return
        self.visible = show
        if show:
            self._compute_size_and_pos()
            self.u.ShowWindow(self.hwnd, 4)  # SW_SHOWNOACTIVATE
            if self.ctrl is not None:
                self.ctrl.IsVisible = True
        else:
            if self._menu_open:
                self._menu_open = False
                self._post_js({"type": "close_menu"})
            self.u.ShowWindow(self.hwnd, 0)
            if self.ctrl is not None:
                self.ctrl.IsVisible = False

    def _post_js(self, payload: dict[str, Any]) -> None:
        if self.wv is not None and self.ready:
            try:
                self.wv.PostWebMessageAsJson(json.dumps(payload, ensure_ascii=False))
            except Exception:
                pass

    def _on_web_msg(self, sender: Any, args: Any) -> None:
        try:
            raw = args.WebMessageAsJson
            msg = json.loads(raw)
        except Exception:
            return
        if not isinstance(msg, dict):
            return
        kind = msg.get("type")
        if kind == "ready":
            self.ready = True
            _emit({"type": "ready"})
        elif kind == "hit":
            over = bool(msg.get("over", False))
            self._apply_click_through(not over)
        elif kind == "menu":
            self._set_menu_open(bool(msg.get("open", False)))
        elif kind == "drag_start":
            pt = wintypes.POINT()
            self.u.GetCursorPos(ctypes.byref(pt))
            self.dragging = True
            self._drag_off_x = pt.x - self.pos_x
            self._drag_off_y = pt.y - self.pos_y
            self._drag_prev_x = pt.x
            self._drag_prev_y = pt.y
            self._drag_prev_t = time.monotonic()
            self._last_drag_vx = 0.0
            self._apply_click_through(False)
            self._post_js({"type": "drag", "active": True, "vx": 0.0, "vy": 0.0})
        elif kind in ("feed", "signature", "open_settings"):
            _emit({"type": kind})
        elif kind == "action":
            patch = msg.get("patch")
            if isinstance(patch, dict):
                if "scale" in patch:
                    self.scale = float(patch["scale"])
                    self._compute_size_and_pos()
                if "corner" in patch:
                    self.corner = str(patch["corner"])
                    self.custom_pos = None
                    self._compute_size_and_pos()
                if "custom_pos" in patch and patch["custom_pos"] is None:
                    self.custom_pos = None
                    self._compute_size_and_pos()
                _emit({"type": "config_patch", "patch": patch})

    def _focused_password(self) -> bool | None:
        """Read only the password flag. An absent focus or unsupported flag is unknown."""
        automation = self._automation_element
        if automation is None:
            return None
        try:
            element = automation.FocusedElement
            if element is None:
                return None
            flag = element.GetCurrentPropertyValue(automation.IsPasswordProperty, True)
            return flag if isinstance(flag, bool) else None
        except Exception:
            return None

    def _guard_key_batch(self, msg: dict[str, Any]) -> None:
        cfg = msg.get("config")
        if isinstance(cfg, dict) and "privacy_guard" in cfg:
            self.privacy_guard = bool(cfg["privacy_guard"])
        if not self.privacy_guard or not any(key.get("down") for key in msg.get("keys", [])):
            return
        # This runs on the stdin worker, away from both the keyboard hook and WebView STA.
        password = self._focused_password()
        if password is True or self.privacy:
            msg.update(privacy=True, keys=[], key_pulse=0)
        elif password is None:
            msg["suppress_glyphs"] = True

    def _privacy_loop(self) -> None:
        """Background UI Automation poll: is keyboard focus in a password box (any app, incl. browsers)?"""
        try:
            import clr

            clr.AddReference("UIAutomationTypes, Version=4.0.0.0, Culture=neutral, PublicKeyToken=31bf3856ad364e35")
            clr.AddReference("UIAutomationClient, Version=4.0.0.0, Culture=neutral, PublicKeyToken=31bf3856ad364e35")
            from System.Windows.Automation import AutomationElement  # type: ignore
        except Exception:
            return  # Per-batch checks keep glyphs hidden while UIA is unavailable.
        self._automation_element = AutomationElement
        while not self._stop:
            on = self.privacy_guard and self._focused_password() is True
            if on != self.privacy:
                self.privacy = on
                _emit({"type": "privacy", "on": on})
            time.sleep(0.25 if self.privacy_guard else 0.8)

    def _tick_cursor_and_drag(self, now: float) -> None:
        if not self.visible or not self.ready:
            return
        pt = wintypes.POINT()
        self.u.GetCursorPos(ctypes.byref(pt))
        if self.dragging:
            lbtn = (self.u.GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0
            if not lbtn:
                self.dragging = False
                center_pt = wintypes.POINT(self.pos_x + self.w // 2, self.pos_y + self.h // 2)
                mon = self.u.MonitorFromPoint(center_pt, MONITOR_DEFAULTTONEAREST)
                mi = self.MONITORINFO()
                mi.cbSize = ctypes.sizeof(self.MONITORINFO)
                self.u.GetMonitorInfoW(mon, ctypes.byref(mi))
                wa = mi.rcWork
                sx, sy, s_corner, flick_peek, s_bottom = snap_overlay_pos(
                    self.pos_x, self.pos_y, self.w, self.h,
                    (wa.left, wa.top, wa.right, wa.bottom),
                    vx=self._last_drag_vx, corner=self.corner,
                )
                if sx != self.pos_x or sy != self.pos_y:
                    self.pos_x, self.pos_y = sx, sy
                    self.u.SetWindowPos(self.hwnd, None, sx, sy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)
                patch: dict[str, Any]
                if s_corner and s_bottom:
                    self.corner = s_corner
                    self.custom_pos = None
                    patch = {"corner": s_corner, "custom_pos": None}
                else:
                    self.custom_pos = [self.pos_x, self.pos_y]
                    patch = {"custom_pos": self.custom_pos}
                if flick_peek:
                    patch["display_mode"] = "peek"
                    if s_corner:
                        self.corner = s_corner
                        patch["corner"] = s_corner
                self._post_js({"type": "drag", "active": False, "vx": 0.0, "vy": 0.0})
                if flick_peek:
                    self._post_js({"type": "action", "action": "flick_peek"})
                _emit({"type": "config_patch", "patch": patch})
                return
            nx = pt.x - self._drag_off_x
            ny = pt.y - self._drag_off_y
            vx_screen = self.u.GetSystemMetrics(76)
            vy_screen = self.u.GetSystemMetrics(77)
            vw_screen = self.u.GetSystemMetrics(78) or 1920
            vh_screen = self.u.GetSystemMetrics(79) or 1080
            nx = max(vx_screen - self.w // 3, min(vx_screen + vw_screen - self.w * 2 // 3, nx))
            ny = max(vy_screen - self.h // 3, min(vy_screen + vh_screen - self.h * 2 // 3, ny))
            if nx != self.pos_x or ny != self.pos_y:
                self.pos_x, self.pos_y = nx, ny
                self.u.SetWindowPos(self.hwnd, None, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)
            dt = max(0.012, now - self._drag_prev_t)
            vx = (pt.x - self._drag_prev_x) / dt / 180.0
            vy = (pt.y - self._drag_prev_y) / dt / 180.0
            self._last_drag_vx = self._last_drag_vx * 0.45 + vx * 0.55
            self._drag_prev_x, self._drag_prev_y, self._drag_prev_t = pt.x, pt.y, now
            self._post_js({"type": "drag", "active": True, "vx": vx, "vy": vy})
            return

        if now - self._last_cursor_t >= 0.020:
            self._last_cursor_t = now
            sw = self.u.GetSystemMetrics(0) or 1920
            sh = self.u.GetSystemMetrics(1) or 1080
            nx = (pt.x - self.pos_x) / max(1, self.w)
            ny = (pt.y - self.pos_y) / max(1, self.h)
            gx = pt.x / max(1, sw)
            gy = pt.y / max(1, sh)
            alt = (self.u.GetAsyncKeyState(VK_MENU) & 0x8000) != 0
            lbtn = (self.u.GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0
            rbtn = (self.u.GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0
            esc = (self.u.GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0
            if self._menu_open:
                l_down = lbtn and not self._prev_lbtn
                r_down = rbtn and not self._prev_rbtn
                esc_down = esc and not self._prev_esc
                outside = (
                    pt.x < self._active_x or pt.x >= self._active_x + self._active_w
                    or pt.y < self._active_y or pt.y >= self._active_y + self._active_h
                )
                if esc_down or (outside and (l_down or r_down)):
                    self._set_menu_open(False)
                    self._post_js({"type": "close_menu"})
            self._prev_lbtn = lbtn
            self._prev_rbtn = rbtn
            self._prev_esc = esc
            self._post_js({
                "type": "cursor",
                "nx": nx,
                "ny": ny,
                "gx": gx,
                "gy": gy,
                "lbtn": lbtn,
                "rbtn": rbtn,
                "alt": alt,
            })

    def _drain_inbox(self) -> bool:
        while True:
            try:
                msg = self.inbox.get_nowait()
            except queue.Empty:
                return True
            if msg is None or msg.get("type") == "quit":
                return False
            kind = msg.get("type")
            if kind == "show":
                self._set_visible(bool(msg.get("visible", True)))
            elif kind == "state":
                cfg = msg.get("config")
                if isinstance(cfg, dict):
                    need_layout = False
                    if "scale" in cfg and abs(float(cfg["scale"]) - self.scale) > 0.01:
                        self.scale = float(cfg["scale"])
                        need_layout = True
                    if "corner" in cfg and str(cfg["corner"]) != self.corner:
                        self.corner = str(cfg["corner"])
                        need_layout = True
                    if "custom_pos" in cfg and cfg["custom_pos"] != self.custom_pos:
                        self.custom_pos = cfg["custom_pos"]
                        need_layout = True
                    if need_layout and self.visible:
                        self._compute_size_and_pos()
                priv = bool(msg.get("privacy")) or (self.privacy and self.privacy_guard)
                if priv:
                    msg = dict(msg, keys=[], key_pulse=0)
                msg["privacy"] = priv
                self._post_js(msg)
            elif kind in ("config", "action"):
                self._post_js(msg)

    def _stdin_loop(self) -> None:
        try:
            for line in sys.stdin:
                line = line.strip()
                if not line:
                    continue
                try:
                    msg = json.loads(line)
                    if msg.get("type") == "state":
                        self._guard_key_batch(msg)
                    self.inbox.put(msg)
                except Exception:
                    continue
        except Exception:
            pass
        self.inbox.put(None)

    def run(self) -> None:
        threading.Thread(target=self._stdin_loop, name="pet-overlay-stdin", daemon=True).start()
        threading.Thread(target=self._privacy_loop, name="pet-overlay-privacy", daemon=True).start()

        def _sta_entry() -> None:
            ct = ctypes
            wt = wintypes
            u = self.u
            try:
                u.SetThreadDpiAwarenessContext.restype = ct.c_void_p
                u.SetThreadDpiAwarenessContext.argtypes = [ct.c_void_p]
                u.SetThreadDpiAwarenessContext(ct.c_void_p(-4))  # PER_MONITOR_AWARE_V2
            except Exception:
                pass

            def wnd_proc(h, m, w, l):
                return u.DefWindowProcW(h, m, w, l)

            wp = self.WNDPROC(wnd_proc)
            self._delegates.append(wp)
            hinst = self.k.GetModuleHandleW(None)
            wc = self.WNDCLASSEXW()
            wc.cbSize = ct.sizeof(self.WNDCLASSEXW)
            wc.lpfnWndProc = wp
            wc.hInstance = hinst
            wc.lpszClassName = "AIPassportPet3DOverlay"
            u.RegisterClassExW(ct.byref(wc))

            ex = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED
            self.hwnd = u.CreateWindowExW(
                ex, "AIPassportPet3DOverlay", "AIPassportPet3D", WS_POPUP,
                0, 0, self.w, self.h, None, None, hinst, None,
            )
            if not self.hwnd:
                _emit({"type": "error", "error": f"CreateWindowExW failed: {ct.get_last_error()}"})
                return
            try:
                self.dwm.DwmSetWindowAttribute(ct.c_void_p(self.hwnd), 33, ct.byref(ct.c_int(1)), 4)
            except Exception:
                pass

            local_app = os.environ.get("LOCALAPPDATA") or tempfile.gettempdir()
            cache_dir = self.cache_dir or os.path.join(local_app, "AI Passport", "pet_wv2")
            os.makedirs(cache_dir, exist_ok=True)
            env_task = self.WVC.CoreWebView2Environment.CreateAsync(None, cache_dir, None)
            ctrl_task = None
            msg = wt.MSG()

            try:
                while not self._stop:
                    while u.PeekMessageW(ct.byref(msg), None, 0, 0, 1):
                        u.TranslateMessage(ct.byref(msg))
                        u.DispatchMessageW(ct.byref(msg))

                    if ctrl_task is None and env_task.IsCompleted:
                        if env_task.IsFaulted:
                            _emit({"type": "error", "error": f"CoreWebView2Environment failed: {env_task.Exception}"})
                            break
                        ctrl_task = env_task.Result.CreateCoreWebView2ControllerAsync(self.System.IntPtr(int(self.hwnd)))

                    if self.ctrl is None and ctrl_task is not None and ctrl_task.IsCompleted:
                        if ctrl_task.IsFaulted:
                            _emit({"type": "error", "error": f"CoreWebView2Controller failed: {ctrl_task.Exception}"})
                            break
                        self.ctrl = ctrl_task.Result
                        self.ctrl.DefaultBackgroundColor = self.SD.Color.FromArgb(0, 0, 0, 0)
                        self.ctrl.Bounds = self.SD.Rectangle(0, 0, self.w, self.h)
                        self.ctrl.IsVisible = False
                        self.wv = self.ctrl.CoreWebView2
                        try:
                            s = self.wv.Settings
                            s.AreDefaultContextMenusEnabled = False
                            s.AreDevToolsEnabled = False
                            s.IsStatusBarEnabled = False
                            s.IsZoomControlEnabled = False
                        except Exception:
                            pass
                        on_msg = self.System.EventHandler[self.WVC.CoreWebView2WebMessageReceivedEventArgs](self._on_web_msg)
                        self._delegates.append(on_msg)
                        self.wv.WebMessageReceived += on_msg
                        self.wv.Navigate(self.url)

                    if not self._drain_inbox():
                        break
                    self._tick_cursor_and_drag(time.monotonic())
                    time.sleep(0.012 if self.visible else 0.04)
            finally:
                self._stop = True
                if self.ctrl is not None:
                    try:
                        self.ctrl.Close()
                    except Exception:
                        pass
                if self.hwnd:
                    u.DestroyWindow(self.hwnd)

        th = self.ST.Thread(self.ST.ThreadStart(_sta_entry))
        th.SetApartmentState(self.ST.ApartmentState.STA)
        th.Start()
        th.Join()


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdin, sys.stdout):
        reconfigure = getattr(stream, "reconfigure", None)
        if callable(reconfigure):
            try:
                reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass
    parser = argparse.ArgumentParser(description="AI Passport 3D Pet Overlay")
    parser.add_argument("--url", required=True)
    parser.add_argument("--cache-dir", default="")
    args = parser.parse_args(argv)
    if sys.platform != "win32":
        _emit({"type": "error", "error": "windows_only"})
        return 1
    try:
        host = _OverlayHost(args.url, cache_dir=args.cache_dir)
        host.run()
        return 0
    except Exception as exc:
        _emit({"type": "error", "error": f"{type(exc).__name__}: {exc}"})
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
