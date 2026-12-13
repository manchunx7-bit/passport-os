"""Open device-side QQ Music directly through the paired Passport connection."""

from __future__ import annotations

import re
from typing import Any

_FW_RE = re.compile(r"^v?(\d+)\.(\d+)\.(\d+)(?:-rc\.(\d+))?$")
_MIN_DIRECT_VERSION = (0, 2, 0, 0, 71)


def _parse_fw_version(fw: Any) -> tuple[int, int, int, int, int] | None:
    match = _FW_RE.fullmatch(str(fw or "").strip())
    if not match:
        return None
    major, minor, patch = int(match[1]), int(match[2]), int(match[3])
    if match[4] is None:
        return (major, minor, patch, 1, 0)
    return (major, minor, patch, 0, int(match[4]))


def supports_direct_qq(status: dict[str, Any]) -> bool:
    """True when firmware supports standalone on-device QQ Music (0.2.0-rc.71+ or qq_direct=true)."""
    if status.get("qq_direct") is True:
        return True
    if status.get("qq_scan") is not True:
        return False
    parsed = _parse_fw_version(status.get("fw"))
    return parsed is not None and parsed >= _MIN_DIRECT_VERSION


def open_music_page(device: Any) -> dict[str, Any]:
    """Ask the paired device to open its built-in QQ Music app."""
    if not device.online():
        return {"ok": False, "error": "device_offline", "message": "请将设备和电脑接入同一 Wi-Fi，再试一次。"}
    if not device.auth_snapshot().get("paired"):
        return {"ok": False, "error": "not_paired", "message": "请先在 Studio 总览完成设备配对。"}
    status = device.rpc("status", {}, retries=1)
    if not status.get("ok"):
        return {
            "ok": False,
            "error": status.get("error", "timeout"),
            "message": status.get("message") or "无法读取设备状态，请稍后重试。",
        }
    if not supports_direct_qq(status):
        return {
            "ok": False,
            "error": "firmware_too_old",
            "message": "当前固件尚未支持设备直连 QQ 音乐，请先在「固件升级」页更新固件。",
        }
    result = device.rpc("app_open", {"app": 18}, retries=1)
    if result.get("ok"):
        return {**result, "message": "已打开 QQ 音乐，首次登录请用微信扫描设备上的二维码。"}
    return result
