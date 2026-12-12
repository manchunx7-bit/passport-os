"""Deliver a local QQ Music selection through the paired Passport connection."""

import http.client
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time
import webbrowser

from qq_music_ports import CATALOG_PORT, LEGACY_CATALOG_PORT, LEGACY_MEDIA_PORT, MEDIA_PORT, MENU_VERSION
_start_lock = threading.Lock()
_folder = Path(__file__).resolve().parent
_errors = {
    "device_offline": "请将设备和电脑接入同一 Wi-Fi，再点一次播放。",
    "not_paired": "请在 Studio 总览配对设备，再返回这里播放。",
    "unknown_op": "当前固件尚未支持 QQ 音乐，请更新 QQ 音乐测试固件。",
    "app_disabled": "请在 Studio 总览启用设备上的音乐应用。",
    "busy": "设备正忙，请稍后重试。",
    "timeout": "设备尚未确认，请先查看硬件上的播放状态。",
    "bad_args": "曲目信息无效，请重新选曲。",
    "invalid_track": "曲目信息无效，请重新选曲。",
}


def send_selection(device, body):
    media = body.get("media")
    port = body.get("port")
    title, artist, duration = (body.get(key) for key in ("title", "artist", "duration"))
    if (not isinstance(media, str) or not re.fullmatch(r"/media/[A-Za-z0-9_-]{32}", media)
            or type(port) is not int or port not in (LEGACY_MEDIA_PORT, MEDIA_PORT)
            or type(duration) is not int or not 0 <= duration <= 86400
            or not isinstance(title, str) or not title.strip() or not isinstance(artist, str)
            or "\x00" in title or "\x00" in artist):
        return _failure("bad_args")
    if not device.online():
        return _failure("device_offline")
    auth = device.auth_snapshot()
    if not auth["required"]:
        return _failure("unknown_op")
    if not auth["paired"]:
        return _failure("not_paired")
    # Preserve whole UTF-8 characters and keep the command within the UDP envelope.
    def label(text):
        return text.encode("utf-8", errors="replace")[:96].decode("utf-8", errors="ignore").strip()

    reply = device.rpc("qq_play", {"media": media, "port": port, "title": label(title),
                                    "artist": label(artist), "duration": duration}, retries=1)
    if reply.get("ok"):
        return {"ok": True, "message": "设备已接收，请查看硬件上的播放状态。"}
    return _failure(reply.get("error", "timeout"))


def _failure(reason):
    return {"ok": False, "error": reason, "message": _errors.get(reason, "设备未能接收这首歌。")}


def _local_json(port, path):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=0.6)
    try:
        connection.request("GET", path)
        response = connection.getresponse()
        value = json.loads(response.read(1024)) if response.status == 200 else None
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError, http.client.HTTPException):
        return {}
    finally:
        connection.close()


def _account_service(port):
    health = _local_json(port, "/api/health")
    return health if health.get("service") == "passport-qq-music" else None


def _catalog_service(port):
    session = _local_json(port, "/api/session")
    token = session.get("token")
    return session if isinstance(token, str) and re.fullmatch(r"[A-Za-z0-9_-]{32}", token) else None


def _supports_music_menu(service):
    version = service.get("menu_version")
    return type(version) is int and version >= MENU_VERSION


def _ensure_process(script, probe, studio_port, *arguments):
    value = probe()
    if value:
        return value
    process = subprocess.Popen(
        [sys.executable, str(_folder / script), *map(str, arguments)],
        env={**os.environ, "PASSPORT_QQ_STUDIO_PORT": str(studio_port)},
        stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        value = probe()
        if value or process.poll() is not None:
            return value
        time.sleep(0.12)
    return None


def open_music_page(studio_port, device):
    status = {}
    if device.online() and device.auth_snapshot().get("paired"):
        status = device.rpc("status", {}, retries=1)
    # Standalone firmware owns its account. Desktop track pushes remain independent.
    version = re.fullmatch(r"0\.2\.0-rc\.(\d+)", str(status.get("fw", "")))
    if status.get("ok") and status.get("qq_scan") and version and int(version[1]) >= 71:
        result = device.rpc("app_open", {"app": 18}, retries=1)
        if result.get("ok"):
            result["message"] = "已打开 QQ 音乐，首次登录请用微信扫描设备上的二维码。"
        return result
    # When there is no device yet, let the user sign in to the current account page.
    legacy = status.get("ok") and status.get("qq_seven") is not True
    media_port = LEGACY_MEDIA_PORT if legacy else MEDIA_PORT
    catalog_port = LEGACY_CATALOG_PORT if legacy else CATALOG_PORT
    with _start_lock:
        account = _ensure_process("qq_music_service.py", lambda: _account_service(media_port),
                                  studio_port, "--port", media_port)
        if not account:
            return {"ok": False, "message": f"QQ 音乐服务启动失败，请检查 Studio 依赖和 {media_port} 端口。"}
        catalog = _ensure_process("qq_music_catalog.py", lambda: _catalog_service(catalog_port),
                                  studio_port, "--port", catalog_port, "--media-port", media_port)
    url = f"http://127.0.0.1:{media_port}/"
    # The account page can be used even with the hardware offline or on older firmware.
    if not catalog:
        result = {"ok": False, "message": f"设备目录服务启动失败，请检查 {catalog_port} 端口。"}
    elif not legacy and not (_supports_music_menu(account) and _supports_music_menu(catalog)):
        result = {"ok": False, "message": "请更新 QQ 音乐账户和目录服务，再打开设备菜单。"}
    elif status.get("ok"):
        params = {"token": catalog["token"]}
        if not legacy:
            params["menu_version"] = MENU_VERSION
        result = device.rpc("qq_catalog", params, retries=1)
        if result.get("error") == "unknown_op":
            result = {"ok": True, "message": "可在电脑点歌。更新设备固件后可在硬件上浏览歌单。"}
        elif legacy and result.get("ok"):
            result["message"] = "已打开设备音乐目录。更新固件后可使用七项菜单。"
    else:
        result = {"ok": True, "message": "设备连接并完成配对后，再点一次 QQ 音乐即可开启设备菜单。"}
    if status.get("qq_scan") and result.get("ok") and catalog and catalog.get("device_login"):
        return {"ok": True, "message": "已打开 QQ 音乐，未登录时请用手机 QQ 音乐扫描设备上的二维码。"}
    if not webbrowser.open(url):
        return {"ok": False, "message": f"请在系统浏览器打开 {url}"}
    return result


def play_on_device(media_path, title, artist, duration, port=LEGACY_MEDIA_PORT):
    body = {"media": media_path, "port": port, "title": title, "artist": artist, "duration": duration}
    studio_port = os.environ.get("PASSPORT_QQ_STUDIO_PORT", "")
    if studio_port.isdigit() and 0 < int(studio_port) < 65536:
        conn = http.client.HTTPConnection("127.0.0.1", int(studio_port), timeout=6)
        try:
            conn.request("POST", "/api/remote/music/qq/play", json.dumps(body), {"Content-Type": "application/json"})
            response = conn.getresponse()
            return json.loads(response.read(4096))
        except ConnectionRefusedError:
            pass  # Studio has exited. The media service can still use its saved pairing.
        except (OSError, ValueError, http.client.HTTPException):
            return _failure("timeout")
        finally:
            conn.close()

    # A separately launched service may use a different environment from Studio.
    python = _folder / ".venv" / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    try:
        result = subprocess.run(
            [str(python) if python.is_file() else sys.executable, __file__],
            input=json.dumps(body), text=True, encoding="utf-8", capture_output=True,
            timeout=12, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        if result.returncode == 0:
            return json.loads(result.stdout)
    except (OSError, ValueError, subprocess.TimeoutExpired):
        pass
    return {"ok": False, "message": "未能连接设备，请启动 Studio 并确认已配对。"}


if __name__ == "__main__":
    from device_client import DeviceClient
    from pairing import PairingStore
    from studio_app import _load_config

    selection = json.load(sys.stdin)
    client = DeviceClient(pairing=PairingStore(_load_config()))
    client.discover_once()
    print(json.dumps(send_selection(client, selection)))
