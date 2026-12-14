"""Find, download and verify Passport OS app images published as GitHub releases.

The release must carry an app image named ``FoloToy-AI-Passport-v<version>-app.bin``
(what tools/package_firmware.py produces) and a SHA256 for it: either GitHub's
asset digest or a ``SHA256.txt`` asset. Nothing is flashed from here; the
downloaded file goes through the normal safe app-only upgrade.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
from typing import Any, Callable
import urllib.request

DEFAULT_REPO = os.environ.get("PASSPORT_FIRMWARE_REPO", "manchunx7-bit/passport-os")
API_URL = "https://api.github.com/repos/{repo}/releases?per_page=20"
APP_ASSET = re.compile(r"^FoloToy-AI-Passport-v(?P<version>\d+\.\d+\.\d+(?:-[0-9A-Za-z.]+)?)-app\.bin$")
APP_MAX_SIZE = 0x400000
USER_AGENT = "AI-Passport-Studio"
TIMEOUT = 15


def version_key(version: str) -> tuple[int, ...] | None:
    """Order 0.2.0-rc.73 < 0.2.0-rc.74 < 0.2.0 < 0.2.1. None if unparseable."""
    m = re.fullmatch(r"v?(\d+)\.(\d+)\.(\d+)(?:-rc\.(\d+))?", (version or "").strip())
    if not m:
        return None
    major, minor, patch, rc = m.groups()
    return (int(major), int(minor), int(patch), 0 if rc is not None else 1, int(rc or 0))


def is_newer(candidate: str, current: str) -> bool | None:
    """True/False when both versions parse, None when the current one is unknown."""
    a, b = version_key(candidate), version_key(current)
    if a is None or b is None:
        return None
    return a > b


def _open(url: str, accept: str = "application/octet-stream"):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, "Accept": accept})
    return urllib.request.urlopen(req, timeout=TIMEOUT)  # honours the system proxy


def _fetch_json(url: str) -> Any:
    with _open(url, "application/vnd.github+json") as resp:
        return json.loads(resp.read(2 * 1024 * 1024).decode("utf-8"))


def _fetch_text(url: str) -> str:
    with _open(url) as resp:
        return resp.read(64 * 1024).decode("utf-8", errors="replace")


def _asset_sha256(release: dict, asset: dict, fetch_text: Callable[[str], str]) -> str | None:
    digest = str(asset.get("digest") or "")
    if digest.startswith("sha256:") and re.fullmatch(r"[0-9a-f]{64}", digest[7:]):
        return digest[7:]
    for other in release.get("assets") or []:
        if other.get("name") == "SHA256.txt":
            for line in fetch_text(other["browser_download_url"]).splitlines():
                parts = line.split()
                if len(parts) == 2 and parts[1].lstrip("*") == asset["name"] and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
                    return parts[0].lower()
    return None


def latest_release(
    repo: str = DEFAULT_REPO,
    fetch_json: Callable[[str], Any] = _fetch_json,
    fetch_text: Callable[[str], str] = _fetch_text,
) -> dict[str, Any] | None:
    """Newest published release (release candidates included) with an app image."""
    best: dict[str, Any] | None = None
    for release in fetch_json(API_URL.format(repo=repo)) or []:
        if release.get("draft"):
            continue
        for asset in release.get("assets") or []:
            m = APP_ASSET.match(str(asset.get("name") or ""))
            key = version_key(m.group("version")) if m else None
            if key is None or (best and key <= best["_key"]):
                continue
            best = {
                "_key": key,
                "_release": release,
                "_asset": asset,
                "version": m.group("version"),
                "tag": release.get("tag_name") or "",
                "title": release.get("name") or release.get("tag_name") or "",
                "notes": str(release.get("body") or "")[:4000],
                "url": release.get("html_url") or "",
                "published_at": release.get("published_at") or "",
                "asset_name": asset["name"],
                "download_url": asset.get("browser_download_url") or "",
                "size": int(asset.get("size") or 0),
            }
    if best is None:
        return None
    best["sha256"] = _asset_sha256(best["_release"], best["_asset"], fetch_text)
    for private in ("_key", "_release", "_asset"):
        best.pop(private)
    return best


def download_app_image(
    info: dict[str, Any],
    dest_dir: Path,
    cancelled: Callable[[], bool] = lambda: False,
    progress: Callable[[int, int], None] = lambda done, total: None,
    opener: Callable[[str], Any] = _open,
) -> Path:
    """Download the release app image and verify its size and SHA256. Raises on failure."""
    if not info.get("sha256"):
        raise ValueError("该版本没有提供 SHA256 校验值，为安全起见不下载。请在 Release 中附上 SHA256.txt。")
    url = str(info.get("download_url") or "")
    if not url.startswith("https://github.com/"):
        raise ValueError("固件下载地址无效")
    name = str(info.get("asset_name") or "")
    if not APP_ASSET.match(name):
        raise ValueError("固件文件名无效")
    expected = int(info.get("size") or 0)
    if not 0 < expected <= APP_MAX_SIZE:
        raise ValueError("固件大小异常")
    dest_dir.mkdir(parents=True, exist_ok=True)
    final = dest_dir / name
    partial = dest_dir / (name + ".part")
    digest = hashlib.sha256()
    done = 0
    try:
        with opener(url) as resp, open(partial, "wb") as out:
            while True:
                if cancelled():
                    raise InterruptedError("操作已取消")
                chunk = resp.read(64 * 1024)
                if not chunk:
                    break
                done += len(chunk)
                if done > expected:
                    raise ValueError("下载内容超过固件声明的大小")
                digest.update(chunk)
                out.write(chunk)
                progress(done, expected)
        if done != expected:
            raise ValueError(f"下载不完整（{done:,} / {expected:,} B），请检查网络后重试")
        if digest.hexdigest() != info["sha256"]:
            raise ValueError("下载的固件 SHA256 校验失败，已丢弃")
        os.replace(partial, final)
    finally:
        if partial.exists():
            partial.unlink()
    return final
