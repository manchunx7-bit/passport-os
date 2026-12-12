"""Device-sized QQ Music menus served alongside the local account and playback bridge."""
import argparse
import asyncio
import concurrent.futures
import http.client
import json
import re
import secrets
import threading
from http.server import BaseHTTPRequestHandler
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.parse import parse_qs, urlsplit

from qq_music_service import (BridgeError, BridgeHTTPServer, MEDIA, MID, local_request,
                              public_track)
from qq_music_ports import CATALOG_PORT, LEGACY_CATALOG_PORT, MEDIA_PORT, LEGACY_MEDIA_PORT, MENU_VERSION

PORT = MEDIA_PORT
PAGE_SIZE = 10
# QQ Music's 热歌榜 and 流行指数榜.
CHARTS = {"hot": 26, "pop": 4}


def music_request(path, body=None):
    conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=22)
    try:
        if body is None:
            conn.request("GET", path)
        else:
            conn.request("POST", path, json.dumps(body), {"Content-Type": "application/json"})
        response = conn.getresponse()
        if response.status == 302 and MEDIA.fullmatch(path):
            # The legacy bridge returns a CDN redirect. Only its status is needed here.
            return {}
        raw = response.read(2 * 1024 * 1024 + 1)
        if len(raw) > 2 * 1024 * 1024:
            raise BridgeError("音乐服务返回的数据过大。", 502)
        value = json.loads(raw)
        if response.status != 200:
            raise BridgeError(value.get("error", "QQ 音乐服务请求失败。"), response.status)
        return value
    except (OSError, ValueError, http.client.HTTPException):
        raise BridgeError("请在电脑打开 Studio 的 QQ 音乐。", 503) from None
    finally:
        conn.close()


def resolve_media(mid):
    if not MID.fullmatch(mid):
        raise BridgeError("曲目标识无效。")
    try:
        result = music_request("/api/catalog/resolve", {"mid": mid})
    except BridgeError as exc:
        if exc.status != 404:
            raise
        # An account signed in before the menu update can keep its in-memory session.
        result = music_request("/api/select", {"mid": mid})
        path = result.get("media_path", "")
        if not MEDIA.fullmatch(path):
            raise BridgeError("音乐服务没有返回播放地址。", 502)
        music_request(path)
    path = result.get("media_path", "")
    if not MEDIA.fullmatch(path):
        raise BridgeError("音乐服务没有返回播放地址。", 502)
    return {"media_path": path, "media_port": PORT}


def label(text, limit):
    clean = " ".join(str(text or "").split())
    return clean.encode("utf-8")[:limit].decode("utf-8", errors="ignore")


def song_row(song):
    return {"id": song["mid"], "title": label(song["title"], 90),
            "artist": label(song["artist"], 63), "duration": song["duration"]}


def playlist_row(identifier, title):
    return {"id": str(identifier), "title": label(title, 90), "artist": "", "duration": 0}


def account_page(kind, playlist, page):
    if kind == "playlists":
        rows = music_request("/api/library", {})["playlists"]
        start = (page - 1) * PAGE_SIZE
        items = [playlist_row(r["id"], r["title"]) for r in rows[start:start + PAGE_SIZE]]
        return {"items": items, "more": start + PAGE_SIZE < len(rows)}
    if kind in ("collected", "guess"):
        try:
            result = music_request("/api/catalog/personal", {"kind": kind, "page": page})
        except BridgeError as exc:
            if exc.status == 404:
                raise BridgeError("请更新电脑上的 QQ 音乐服务，再打开本菜单。", 503) from None
            raise
        if kind == "collected":
            rows = [playlist_row(r["id"], r["title"]) for r in result["playlists"]]
        else:
            rows = [song_row(t) for t in result["tracks"]]
        return {"items": rows[:PAGE_SIZE], "more": result["more"]}
    if kind == "playlist" and not re.fullmatch(r"[0-9]{1,20}", playlist):
        raise BridgeError("歌单无效。")
    # The account bridge supplies 30 songs per page for the desktop UI.
    span, offset = divmod((page - 1) * PAGE_SIZE, 30)
    result = music_request("/api/library", {"playlist": playlist if kind == "playlist" else "favorites",
                                           "page": span + 1})
    tracks = result["tracks"]
    end = offset + PAGE_SIZE
    return {"items": [song_row(t) for t in tracks[offset:end]], "more": end < len(tracks) or result["more"]}


async def catalog_request(client, path):
    parsed = urlsplit(path)
    query = parse_qs(parsed.query, keep_blank_values=True, max_num_fields=2, strict_parsing=True)
    if any(len(values) != 1 for values in query.values()):
        raise BridgeError("目录参数无效。")
    if parsed.path in ("/catalog/login/start", "/catalog/login/poll") and not query:
        start = parsed.path.endswith("/start")
        result = await asyncio.to_thread(music_request, "/api/login/device_" + ("start" if start else "poll"), {})
        state = result.get("state")
        if state not in ("signed_in", "scan", "conf", "expired"):
            raise BridgeError("请重新打开 QQ 音乐。", 502)
        reply = {"state": state}
        if start and state in ("scan", "conf"):
            url = result.get("url", "")
            if not isinstance(url, str) or not re.fullmatch(r"https://c6\.y\.qq\.com/[!-~]{1,155}", url):
                raise BridgeError("登录码无效，请重试。", 502)
            reply["url"] = url
        return reply
    if parsed.path == "/catalog/resolve" and set(query) == {"id"}:
        return await asyncio.to_thread(resolve_media, query["id"][0])
    kind = parsed.path.removeprefix("/catalog/")
    if kind not in (*CHARTS, "playlists", "playlist", "favorites", "collected", "guess",
                    "new", "featured", "public_playlist"):
        raise BridgeError("菜单不存在。", 404)
    if set(query) != ({"id", "page"} if kind in ("playlist", "public_playlist", "new") else {"page"}):
        raise BridgeError("目录参数无效。")
    raw_page = query["page"][0]
    if not re.fullmatch("[1-9][0-9]{0,3}", raw_page):
        raise BridgeError("页码无效。")
    page = int(raw_page)
    identifier = query.get("id", [""])[0]
    if kind == "new":
        if identifier not in ("1", "2", "3", "4", "5", "6"):
            raise BridgeError("新歌地区无效。")
        result = await client.recommend.get_recommend_newsong(type=int(identifier))
        start = (page - 1) * PAGE_SIZE
        return {"items": [song_row(public_track(s)) for s in result.songs[start:start + PAGE_SIZE]],
                "more": start + PAGE_SIZE < len(result.songs)}
    if kind == "featured":
        result = await client.recommend.get_recommend_songlist(page=page, num=PAGE_SIZE)
        return {"items": [playlist_row(s.id, s.title) for s in result.songlists[:PAGE_SIZE]],
                "more": bool(result.songlists and result.has_more)}
    if kind == "public_playlist":
        if not re.fullmatch(r"[0-9]{1,20}", identifier):
            raise BridgeError("歌单无效。")
        result = await client.songlist.get_detail(int(identifier), page=page, num=PAGE_SIZE)
        return {"items": [song_row(public_track(s)) for s in result.songs[:PAGE_SIZE]],
                "more": bool(result.songs and (result.hasmore or page * PAGE_SIZE < result.total))}
    if kind == "guess" and page != 1:
        raise BridgeError("推荐按批刷新，请重新打开。")
    if kind in CHARTS:
        result = await client.top.get_detail(CHARTS[kind], num=PAGE_SIZE, page=page, tag=False)
        return {"items": [song_row(public_track(s)) for s in result.songs[:PAGE_SIZE]],
                "more": bool(result.songs and page * PAGE_SIZE < result.info.total_num)}
    return await asyncio.to_thread(account_page, kind, identifier, page)


def make_catalog_server(client, loop, *, host="0.0.0.0", port=CATALOG_PORT):
    token = secrets.token_urlsafe(24)

    class Handler(BaseHTTPRequestHandler):
        def setup(self):
            super().setup()
            self.connection.settimeout(8)

        def log_message(self, *_):
            pass

        def get(self):
            if self.path == "/api/session":
                if (not local_request(self.client_address[0], self.headers.get("Host", ""),
                                      self.server.server_port) or self.headers.get("Origin") is not None
                        or self.headers.get("Sec-Fetch-Site") == "cross-site"):
                    raise BridgeError("请通过本机 Studio 连接设备。", 403)
                return {"token": token, "menu_version": MENU_VERSION, "device_login": True}
            bearer = self.headers.get("Authorization", "")
            if not bearer.isascii() or not secrets.compare_digest(bearer, "Bearer " + token):
                raise BridgeError("请在 Studio 重新连接 QQ 音乐。", 403)
            future = asyncio.run_coroutine_threadsafe(catalog_request(client, self.path), loop)
            try:
                return future.result(timeout=24)
            except concurrent.futures.TimeoutError:
                future.cancel()
                raise BridgeError("加载超时，请重试。", 504) from None

        def do_GET(self):
            status = 200
            try:
                result = self.get()
            except BridgeError as exc:
                status, result = exc.status, {"error": str(exc)}
            except ValueError:
                status, result = 400, {"error": "目录参数无效。"}
            except Exception:
                status, result = 502, {"error": "QQ 音乐暂时无法加载，请重试。"}
            raw = json.dumps(result, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(raw)

    return BridgeHTTPServer((host, port), Handler)


async def serve(port):
    from qq_web_session import WebMusicClient
    with TemporaryDirectory(prefix="passport-qq-catalog-") as tmp:
        async with WebMusicClient(device_path=str(Path(tmp) / "device.json")) as client:
            server = make_catalog_server(client, asyncio.get_running_loop(), port=port)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                await asyncio.Event().wait()
            finally:
                server.shutdown()
                server.server_close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, choices=(CATALOG_PORT, LEGACY_CATALOG_PORT), default=CATALOG_PORT)
    parser.add_argument("--media-port", type=int, choices=(MEDIA_PORT, LEGACY_MEDIA_PORT), default=MEDIA_PORT)
    args = parser.parse_args()
    PORT = args.media_port
    try:
        asyncio.run(serve(args.port))
    except KeyboardInterrupt:
        pass
