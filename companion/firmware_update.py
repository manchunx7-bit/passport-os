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
import tempfile
import threading
import time
from typing import Any, Callable
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET

STUDIO_REPO = "manchunx7-bit/passport-os"
DEFAULT_REPO = os.environ.get("PASSPORT_FIRMWARE_REPO", STUDIO_REPO)
STUDIO_ZIP = "AI-Passport-Studio-win64-portable.zip"
STUDIO_MAX_SIZE = 256 * 1024 * 1024
MANIFEST = "studio-win64.json"
LOCALES = ("zh-CN", "zh-TW")
API_URL = "https://api.github.com/repos/{repo}/releases?per_page=20"
APP_ASSET = re.compile(r"^FoloToy-AI-Passport-v(?P<version>\d+\.\d+\.\d+(?:-rc\.\d+)?)(?P<tw>-zh-TW)?-app\.bin$")
APP_MAX_SIZE = 0x400000
USER_AGENT = "AI-Passport-Studio"
TIMEOUT = 15
CACHE_TTL = 15 * 60
_query_lock = threading.Lock()
_recent: dict = {}


def _shared(url, fetch):
    # Called under _query_lock. All three checks share a single REST/feed lookup.
    until, value = _recent.get(url, (0, None))
    if time.monotonic() >= until:
        try:
            value = fetch(url)
        except (OSError, ValueError, ET.ParseError) as exc:
            value = exc
        _recent[url] = (time.monotonic() + 10, value)
    if isinstance(value, Exception):
        raise value
    return value


def _app_name(tag, channel):
    return f"FoloToy-AI-Passport-{tag}{'-zh-TW' if channel == 'zh-TW' else ''}-app.bin"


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


def _checksum(text: str, name: str) -> str | None:
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[1].lstrip("*") == name and re.fullmatch(r"[0-9a-fA-F]{64}", parts[0]):
            return parts[0].lower()
    return None


def _asset_sha256(release: dict, asset: dict, fetch_text: Callable[[str], str]) -> str | None:
    digest = str(asset.get("digest") or "")
    if digest.startswith("sha256:") and re.fullmatch(r"[0-9a-f]{64}", digest[7:]):
        return digest[7:]
    for other in release.get("assets") or []:
        if other.get("name") == "SHA256.txt":
            return _checksum(fetch_text(other["browser_download_url"]), asset["name"])
    return None


def latest_release(
    repo: str = DEFAULT_REPO,
    fetch_json: Callable[[str], Any] = _fetch_json,
    fetch_text: Callable[[str], str] = _fetch_text,
    channel: str = "zh-CN",
) -> dict[str, Any] | None:
    """Newest published release (release candidates included) with an app image."""
    best: dict[str, Any] | None = None
    for release in fetch_json(API_URL.format(repo=repo)) or []:
        if release.get("draft"):
            continue
        for asset in release.get("assets") or []:
            m = APP_ASSET.match(str(asset.get("name") or ""))
            if not m or bool(m.group("tw")) != (channel == "zh-TW"):
                continue
            key = version_key(m.group("version"))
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


def _feed_tags(repo):
    def read(url):
        with _open(url, "application/atom+xml") as resp:
            root = ET.fromstring(resp.read(1024 * 1024))
        return [entry.findtext("{*}id", "").rsplit("/", 1)[-1] for entry in root.findall("{*}entry")]
    return _shared(f"https://github.com/{repo}/releases.atom", read)


def _feed_release(repo: str, channel="zh-CN") -> dict[str, Any]:
    # The web feed includes pre-releases and does not use the REST quota.
    base = f"https://github.com/{repo}/releases"
    tags = _feed_tags(repo)
    versions = {version_key(tag): tag for tag in tags if re.fullmatch(r"v\d+\.\d+\.\d+(?:-rc\.\d+)?", tag)}
    if not versions:
        raise ValueError("No firmware release in feed")
    tag = versions[max(versions)]
    name = _app_name(tag, channel)
    url = f"{base}/download/{tag}/{name}"
    digest = _checksum(_fetch_text(f"{base}/download/{tag}/SHA256.txt"), name)
    if not digest:
        raise ValueError("Missing SHA256")
    request = urllib.request.Request(url, method="HEAD", headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=TIMEOUT) as resp:
        size = int(resp.headers.get("Content-Length", 0))
    if not 0 < size <= APP_MAX_SIZE:
        raise ValueError("Invalid app size")
    return {"version": tag[1:], "tag": tag, "title": tag, "url": f"{base}/tag/{tag}",
            "asset_name": name, "download_url": url, "size": size, "sha256": digest}


def _rate_limit_reset(exc: Exception, now: int) -> int:
    if not isinstance(exc, urllib.error.HTTPError) or exc.code not in (403, 429):
        return 0
    headers = exc.headers or {}
    if (exc.code == 403 and headers.get("X-RateLimit-Remaining") != "0"
            and not headers.get("Retry-After") and "rate limit" not in str(exc).lower()):
        return 0
    for key, base in (("Retry-After", now), ("X-RateLimit-Reset", 0)):
        try:
            reset = base + int(headers.get(key, ""))
            if now < reset <= now + 86400:
                return reset
        except (ValueError, TypeError):
            pass
    return now + 60


def _studio_release(repo, feed=False):
    base = f"https://github.com/{repo}/releases"
    if feed:
        releases = ({"tag_name": tag} for tag in _feed_tags(repo))
    else:
        releases = _shared(API_URL.format(repo=repo), _fetch_json)
    for release in releases:
        tag = release.get("tag_name", "")
        if release.get("draft") or not _valid_tag(tag):
            continue
        assets = {asset["name"]: asset for asset in release.get("assets", [])}
        if not feed and (MANIFEST not in assets or STUDIO_ZIP not in assets):
            continue
        url = f"{base}/download/{tag}/"
        try:
            manifest = json.loads(_fetch_text(url + MANIFEST).lstrip("\ufeff"))
        except urllib.error.HTTPError as exc:
            if feed and exc.code == 404 and not tag.startswith("studio-"):
                return None  # Legacy firmware bundles have no Studio version.
            raise
        info = dict(version=manifest["version"], tag=tag, asset_name=STUDIO_ZIP,
                    size=manifest["size"], sha256=manifest["sha256"],
                    notes=str(release.get("body") or "")[:4000],
                    url=f"{base}/tag/{tag}", download_url=url + STUDIO_ZIP)
        if not feed:
            asset = assets[STUDIO_ZIP]
            if (asset["size"] != info["size"] or asset["browser_download_url"] != info["download_url"]
                    or (asset.get("digest") and asset["digest"] != "sha256:" + info["sha256"])):
                raise ValueError("Studio manifest mismatch")
        if not _valid_release(info, repo, "studio"):
            raise ValueError("Invalid Studio release")
        return info
    return None


def _valid_tag(tag):
    return re.fullmatch(r"(?:studio-)?v\d+\.\d+\.\d+(?:-rc\.\d+)?", tag)


def _valid_release(item, repo, channel):
    tag = item["tag"]
    version = item["version"]
    base = f"https://github.com/{repo}/releases"
    if channel == "studio":
        name, limit = STUDIO_ZIP, STUDIO_MAX_SIZE
        if not _valid_tag(tag) or repo != STUDIO_REPO:
            return False
    else:
        name, limit = _app_name(tag, channel), APP_MAX_SIZE
        if tag != f"v{version}" or not APP_ASSET.fullmatch(name):
            return False
    return (isinstance(version, str) and version_key(version) is not None
            and item["asset_name"] == name and re.fullmatch(r"[0-9a-f]{64}", item["sha256"]) is not None
            and item["download_url"] == f"{base}/download/{tag}/{name}"
            and item["url"] == f"{base}/tag/{tag}" and type(item["size"]) is int and 0 < item["size"] <= limit)


def _read_cache(path: Path, repo: str, now: int, channel: str) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        if data["repo"] != repo or not 0 <= data["retry_at"] <= now + 86400:
            return {}
        item = data.get("release")
        if item is None:
            return {"retry_at": data["retry_at"]}
        if not _valid_release(item, repo, channel) or not 0 <= data["checked_at"] <= now:
            return {}
        return data
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def _write_cache(path: Path, data: dict) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False) as tmp:
            json.dump(data, tmp)
        try:
            os.replace(tmp.name, path)
        finally:
            Path(tmp.name).unlink(missing_ok=True)
    except OSError:
        pass  # Read-only profiles can still use live results.


def release_status(*, refresh: bool = False, cache_dir: Path | None = None,
                   repo: str = DEFAULT_REPO, channel: str = "zh-CN", live: bool = False) -> dict[str, Any]:
    if cache_dir is None:
        from firmware_flasher import default_backup_dir
        cache_dir = default_backup_dir().parent
    if channel == "studio":
        repo = STUDIO_REPO
    path = cache_dir / {"studio": "studio-release.json", "zh-CN": "firmware-release.json",
                        "zh-TW": "firmware-zh-TW-release.json"}[channel]
    with _query_lock:
        now = int(time.time())
        cache = _read_cache(path, repo, now, channel)
        last = cache.get("release")
        checked = cache.get("checked_at", 0)
        retry = cache.get("retry_at", 0)
        limited = retry > now
        if not live and last and now - checked < (10 if refresh else CACHE_TTL) and not (retry and not limited):
            return {"ok": True, "release": last, "source": "cache", "checked_at": checked,
                    "retry_at": retry, "repo": repo}
        source = "api"
        try:
            if not limited:
                retry = 0
                try:
                    info = (_studio_release(repo) if channel == "studio" else
                            latest_release(repo, fetch_json=lambda url: _shared(url, _fetch_json), channel=channel))
                except OSError as exc:
                    retry = _rate_limit_reset(exc, now)
                    source = "feed"
            else:
                source = "feed"
            if source == "feed":
                info = _studio_release(repo, feed=True) if channel == "studio" else _feed_release(repo, channel)
                if last and (not info or is_newer(last["version"], info["version"])):
                    raise ValueError("Feed behind last verified release")
            if info and not _valid_release(info, repo, channel):
                raise ValueError("Release metadata mismatch")
        except (OSError, ValueError, KeyError, TypeError, AttributeError, ET.ParseError):
            _write_cache(path, {**cache, "repo": repo, "retry_at": retry})
            return {"ok": False, "error": "rate_limit" if retry else "unreachable",
                    "source": "stale" if last else "offline", "release": last,
                    "checked_at": checked, "retry_at": retry, "repo": repo}
        verified = info if info and info.get("sha256") else None
        _write_cache(path, {"repo": repo, "release": verified, "checked_at": now, "retry_at": retry})
        return {"ok": True, "release": info, "source": source,
                "checked_at": now, "retry_at": retry, "repo": repo}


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
    return _download(info, dest_dir, cancelled, progress, opener)


def download_studio(info, dest_dir, progress, opener=_open):
    if not _valid_release(info, STUDIO_REPO, "studio"):
        raise ValueError("客户端更新包信息不匹配")
    return _download(info, dest_dir, lambda: False, progress, opener)


def _download(info, dest_dir, cancelled, progress, opener):
    name, expected, url = info["asset_name"], info["size"], info["download_url"]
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
                    raise ValueError("下载内容超过声明的大小")
                digest.update(chunk)
                out.write(chunk)
                progress(done, expected)
        if done != expected:
            raise ValueError(f"下载不完整（{done:,} / {expected:,} B），请检查网络后重试")
        if digest.hexdigest() != info["sha256"]:
            raise ValueError("下载文件 SHA256 校验失败，已丢弃")
        os.replace(partial, final)
    finally:
        if partial.exists():
            partial.unlink()
    return final
