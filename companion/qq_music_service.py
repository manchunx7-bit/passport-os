"""Local QQ Music bridge. Run with Python 3.11+ and qqmusic-api-python==0.9.0."""
import argparse
import asyncio
import base64
import concurrent.futures
from contextlib import aclosing
import ipaddress
import io
import json
import re
import secrets
import socket
import threading
import time
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from socketserver import TCPServer
from tempfile import TemporaryDirectory
from urllib.parse import urljoin, urlsplit

from qq_music_ports import MEDIA_PORT, MENU_VERSION

PORT = MEDIA_PORT
SAMPLE = {"mid": "000l6b9v0OZO45", "title": "Monkeys Spinning Monkeys",
          "artist": "Kevin MacLeod", "duration": 125}
MID = re.compile(r"[0-9a-zA-Z]{1,32}")
MEDIA = re.compile(r"/media/([A-Za-z0-9_-]{32})")
LAUNCH_URL_SECONDS = 10


class BridgeError(Exception):
    def __init__(self, message, status=400, provider_code=None):
        super().__init__(message)
        self.status = status
        self.provider_code = provider_code


def public_track(track):
    return {"mid": track.mid, "title": track.title or track.name,
            "artist": " / ".join(s.name for s in track.singer), "duration": track.interval}


def https_candidates(sip, path):
    hosts = []
    for base in sip:
        parts = urlsplit(base)
        if parts.scheme in ("http", "https") and parts.hostname:
            hosts.append(parts._replace(scheme="https").geturl())
    hosts.sort(key=lambda host: urlsplit(host).hostname != "aqqmusic.tc.qq.com")
    urls = []
    for host in hosts:
        url = urljoin(host, path)
        parsed = urlsplit(url)
        if (parsed.scheme == "https" and parsed.netloc == urlsplit(host).netloc
                and url.isascii() and not any(ord(c) < 33 for c in url) and len(url) < 512):
            urls.append(url)
    return list(dict.fromkeys(urls))


def mobile_login_url(data):
    """Extract only the provider's mobile login link for the device QR widget."""
    import zxingcpp
    from PIL import Image
    with Image.open(io.BytesIO(data)) as image:
        if max(image.size) > 1024:
            raise BridgeError("登录码图片过大，请重试。")
        code = zxingcpp.read_barcode(image, formats=zxingcpp.BarcodeFormat.QRCode)
    url = code.text if code else ""
    if not re.fullmatch(r"https://c6\.y\.qq\.com/[!-~]{1,155}", url):
        raise BridgeError("无法识别 QQ 音乐登录码，请重试。")
    return url


class QQBridge:
    def __init__(self, client, deliver, port):
        self.client = client
        self.deliver = deliver
        self.port = port
        self.qr = None
        self.mobile_task = None
        self.mobile_state = "guest"
        self.device_qr = None
        self.device_until = 0
        self.last_auth_check = 0
        self.lock = asyncio.Lock()
        self.playing = None
        self.dispatching = None
        self.launch_url = None
        self.launch_expiry = None
        self.last_redirect = ("", 0, 0.0)
        self.play_lock = asyncio.Lock()
        self.catalog_tracks = deque(maxlen=2)
        self.select(SAMPLE)

    def select(self, track):
        self.current = (secrets.token_urlsafe(24), track)

    def clear_launch_url(self):
        self.launch_url = None
        if self.launch_expiry:
            self.launch_expiry.cancel()
            self.launch_expiry = None

    def prepare_launch_url(self, token, url):
        self.clear_launch_url()
        self.launch_url = (token, url)
        self.launch_expiry = asyncio.get_running_loop().call_later(LAUNCH_URL_SECONDS, self.clear_launch_url)

    def reset_account_tracks(self):
        self.playing = self.dispatching = None
        self.catalog_tracks.clear()
        self.clear_launch_url()
        self.select(SAMPLE)

    def selection(self):
        token, track = self.current
        return {**track, "media_path": "/media/" + token}

    @property
    def signed_in(self):
        return bool(self.client.credential.musickey)

    async def refresh(self, force=False):
        if not self.signed_in:
            raise BridgeError("请先扫码登录 QQ 音乐。", 401)
        if force or time.monotonic() - self.last_auth_check > 300:
            if force or await self.client.login.check_expired():
                try:
                    await self.client.login.refresh_credential()
                except Exception:
                    raise BridgeError("QQ 音乐登录已过期，请重新扫码。", 401) from None
            self.last_auth_check = time.monotonic()

    def cancel_qr(self):
        self.qr = None
        self.device_qr = None
        if self.mobile_task:
            self.mobile_task.cancel()
            self.mobile_task = None

    def login_event(self, result):
        if result.done and result.credential:
            self.client.credential = result.credential
            self.qr = None
            self.last_auth_check = time.monotonic()
            self.reset_account_tracks()
            return "signed_in"
        state = result.event.name.lower()
        if state not in ("scan", "conf"):
            self.qr = None
        return state

    async def watch_mobile(self, qr, ready):
        deadline = asyncio.get_running_loop().time() + 120
        try:
            async with aclosing(self.client.login.checking_mobile_qrcode(qr, deadline=deadline)) as events:
                async for event in events:
                    if self.qr is not qr:
                        return
                    ready.set()
                    if event.done:
                        async with self.lock:
                            if self.qr is not qr:
                                return
                            self.mobile_state = self.login_event(event)
                    else:
                        self.mobile_state = self.login_event(event)
                    if self.mobile_state not in ("scan", "conf"):
                        return
        except Exception:
            pass
        finally:
            if self.qr is qr:
                self.mobile_state = "disconnected"
                self.qr = None
            ready.set()

    async def account(self, action, body):
        from qqmusic_api.models.login import QRLoginType
        from qqmusic_api.models.request import Credential

        if action in ("device_start", "device_poll"):
            if self.signed_in:
                self.device_qr = None
                return {"state": "signed_in"}
            active = (self.device_qr is not None and self.qr is self.device_qr
                      and time.monotonic() < self.device_until and self.mobile_state in ("scan", "conf"))
            if action == "device_poll":
                return {"state": self.mobile_state if active else "expired"}
            if not active:
                if self.qr is not None and self.qr is not self.device_qr:
                    raise BridgeError("请先完成电脑端扫码，再重试。", 409)
                await self.account("start", {"mode": "mobile"})
                self.device_qr = self.qr
                self.device_until = time.monotonic() + 110
            if self.device_qr is None:
                return {"state": "expired"}
            return {"state": self.mobile_state, "url": mobile_login_url(self.device_qr.data)}
        if action == "logout":
            self.client.credential = Credential()
            self.cancel_qr()
            self.reset_account_tracks()
            return {"state": "guest"}
        if action == "refresh":
            await self.refresh(force=True)
            return {"state": "signed_in"}
        if action == "start":
            try:
                mode = QRLoginType(body.get("mode", "mobile"))
            except ValueError:
                raise BridgeError("请选择 QQ 音乐、微信或手机 QQ。") from None
            self.cancel_qr()
            qr = await self.client.login.get_qrcode(mode)
            self.qr = qr
            if mode == QRLoginType.MOBILE:
                ready = asyncio.Event()
                self.mobile_state = "scan"
                self.mobile_task = asyncio.create_task(self.watch_mobile(qr, ready))
                try:
                    await asyncio.wait_for(ready.wait(), timeout=12)
                except TimeoutError:
                    self.cancel_qr()
                    raise BridgeError("QQ 音乐扫码连接超时，请重试或选择微信扫码。", 504) from None
                if self.mobile_state == "disconnected":
                    raise BridgeError("QQ 音乐扫码连接失败，请重试或选择微信扫码。", 502)
            return {"state": "scan", "mode": mode.value, "mime": qr.mimetype,
                    "image": base64.b64encode(qr.data).decode("ascii")}
        if action != "poll":
            raise BridgeError("账户操作不存在。", 404)
        if self.mobile_task:
            return {"state": self.mobile_state}
        if self.qr is None:
            return {"state": "signed_in" if self.signed_in else "guest"}
        result = await self.client.login.check_qrcode(self.qr)
        return {"state": self.login_event(result)}

    async def library(self, body):
        await self.refresh()
        cred = self.client.credential
        key = body.get("playlist", "")
        page = body.get("page", 1)
        if type(page) is not int or not 1 <= page <= 10000:
            raise BridgeError("页码无效。")
        if not key:
            own = await self.client.user.get_created_songlist(cred.musicid)
            return {"playlists": [{"id": str(x.id), "title": x.title} for x in own.playlists]}
        if key == "favorites":
            result = await self.client.user.get_fav_song(cred.encrypt_uin, page=page, num=30)
        elif isinstance(key, str) and key.isdecimal() and len(key) <= 20:
            result = await self.client.songlist.get_detail(int(key), page=page, num=30)
        else:
            raise BridgeError("歌单无效。")
        return {"tracks": [public_track(song) for song in result.songs],
                "more": bool(result.hasmore or page * 30 < result.total)}

    async def personal_catalog(self, body):
        kind, page = body.get("kind"), body.get("page", 1)
        if type(page) is not int or not 1 <= page <= 9999:
            raise BridgeError("页码无效。")
        if kind not in ("guess", "collected") or (kind == "guess" and page != 1):
            raise BridgeError("个人目录参数无效。")
        await self.refresh()
        from qqmusic_api.core.exceptions import ApiException, CredentialExpiredError
        try:
            if kind == "guess":
                result = await self.client.personal_recommendations()
                return {"tracks": [public_track(s) for s in result.songs], "more": False}
            result = await self.client.collected_playlists(page, 10)
            return {"playlists": [{"id": str(s.id), "title": s.title} for s in result.playlists],
                    "more": bool(result.playlists and (result.hasmore or page * 10 < result.total))}
        except CredentialExpiredError as exc:
            raise BridgeError("QQ 音乐登录已过期，请重新扫码。", 401, exc.code) from None
        except ApiException as exc:
            raise BridgeError(f"QQ 音乐未能加载个人目录（{exc.code}）。", 502, exc.code) from None

    async def resolve_track(self, mid):
        from qqmusic_api.core.exceptions import (ApiDataError, ApiException, CredentialExpiredError,
                                                 HTTPError, NetworkError, TimeoutNetworkError)
        from qqmusic_api.modules.song import SongFileInfo

        try:
            if self.signed_in:
                await self.refresh()
            track = (await self.client.song.get_detail(mid)).track
            if "size_128mp3" in track.file.model_fields_set and track.file.size_128mp3 == 0:
                raise BridgeError("这首歌没有设备支持的标准 MP3 音质。", 422)
            file = SongFileInfo(mid=track.mid, media_mid=track.file.media_mid)
            reply = await self.client.playback_urls([file])
            if not reply.data:
                raise BridgeError("QQ 音乐没有返回这首歌的播放授权结果。", 502)
            item = reply.data[0]
            if item.result:
                reason, status = {
                    104003: ("QQ 音乐未授予本次歌曲播放权限", 403),
                    104013: ("QQ 音乐限制此设备播放这首歌", 403),
                    104004: ("QQ 音乐未能签发播放地址，请稍后重试", 502),
                }.get(item.result, ("QQ 音乐未能提供播放地址", 502))
                raise BridgeError(f"{reason}（{item.result}）。", status, item.result)
            if not item.purl:
                raise BridgeError("QQ 音乐返回成功，但播放地址为空（0）。", 502, 0)
            cdn = await self.client.song.get_cdn_dispatch()
            urls = https_candidates(cdn.sip, item.purl)
        except CredentialExpiredError as exc:
            raise BridgeError(f"QQ 音乐登录已过期，请重新扫码（{exc.code}）。", 401, exc.code) from None
        except HTTPError as exc:
            raise BridgeError(f"QQ 音乐服务返回 HTTP {exc.status_code}，未取得播放地址。", 502) from None
        except TimeoutNetworkError:
            raise BridgeError("连接 QQ 音乐超时，请稍后重试。", 504) from None
        except NetworkError:
            raise BridgeError("无法连接 QQ 音乐，请检查网络。", 502) from None
        except ApiException as exc:
            raise BridgeError(f"QQ 音乐接口返回错误（{exc.code}）。", 502, exc.code) from None
        except ApiDataError:
            raise BridgeError("QQ 音乐返回的曲目数据不完整。", 502) from None
        if not urls:
            raise BridgeError("暂无设备支持的 HTTPS 播放地址。", 502)
        return public_track(track), urls

    async def redirect(self, token):
        async with self.lock:
            choice = next((entry for entry in (self.current, self.playing, self.dispatching, *self.catalog_tracks)
                           if entry and secrets.compare_digest(entry[0], token)), None)
            if choice is None:
                raise BridgeError("曲目已切换，请重新点播。", 404)
            if self.launch_url and self.launch_url[0] == token:
                _, url = self.launch_url
                valid = self.launch_expiry.when() > asyncio.get_running_loop().time()
                self.clear_launch_url()
                if valid:
                    self.last_redirect = (token, 0, time.monotonic())
                    return url
            _, urls = await self.resolve_track(choice[1]["mid"])
            last_token, index, last_request = self.last_redirect
            now = time.monotonic()
            index = (index + 1) % len(urls) if last_token == token and now - last_request < 60 else 0
            self.last_redirect = (token, index, now)
            return urls[index]

    async def control(self, route, body):
        if route == "/api/play":
            async with self.play_lock:
                return await self.play(body)
        async with self.lock:
            if route.startswith("/api/login/"):
                return await self.account(route.rsplit("/", 1)[1], body)
            if route == "/api/library":
                return await self.library(body)
            if route == "/api/catalog/personal":
                return await self.personal_catalog(body)
            if route not in ("/api/select", "/api/catalog/resolve"):
                raise BridgeError("页面不存在。", 404)
            mid = body.get("mid", SAMPLE["mid"])
            if not isinstance(mid, str) or not MID.fullmatch(mid):
                raise BridgeError("曲目标识无效。")
            if route == "/api/catalog/resolve":
                track, urls = await self.resolve_track(mid)
                token = secrets.token_urlsafe(24)
                self.catalog_tracks.append((token, track))
                self.prepare_launch_url(token, urls[0])
                return {"media_path": "/media/" + token}
            if self.signed_in:
                await self.refresh()
            track = public_track((await self.client.song.get_detail(mid)).track)
            self.select(track)
            return self.selection()

    async def play(self, body):
        mid = body.get("mid", SAMPLE["mid"])
        if not isinstance(mid, str) or not MID.fullmatch(mid):
            raise BridgeError("曲目标识无效。")
        async with self.lock:
            track, urls = await self.resolve_track(mid)
            previous = self.current
            token = secrets.token_urlsafe(24)
            target = self.dispatching = (token, track)
            selected = {**track, "media_path": "/media/" + token}
            self.prepare_launch_url(token, urls[0])
            del urls
        try:
            result = await asyncio.to_thread(self.deliver, selected["media_path"], track["title"],
                                             track["artist"], track["duration"], port=self.port)
            if self.dispatching is not target:
                raise BridgeError("账户已切换，请重新选择歌曲。", 409)
            if result.get("ok"):
                self.playing = target
                if self.current is previous:
                    self.current = target
        finally:
            if self.dispatching is target:
                self.dispatching = None
                if self.playing is not target:
                    self.clear_launch_url()
        return {"selection": selected, "device": result}


def local_request(peer, host, port):
    return ipaddress.ip_address(peer).is_loopback and host in {f"127.0.0.1:{port}", f"localhost:{port}"}


class BridgeHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = False

    def server_bind(self):
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]


def make_server(bridge, loop, port, *, host="0.0.0.0"):
    class Handler(BaseHTTPRequestHandler):
        def setup(self):
            super().setup()
            self.connection.settimeout(8)

        def log_message(self, *_):
            pass  # Media paths carry an ephemeral capability.

        def reply(self, status, data=b"", mime="application/json", location=None):
            if not isinstance(data, bytes):
                data = json.dumps(data, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("X-Frame-Options", "DENY")
            self.send_header("Referrer-Policy", "no-referrer")
            if mime.startswith("text/html"):
                self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src data:; frame-ancestors 'none'")
            if location:
                self.send_header("Location", location)
            self.end_headers()
            self.wfile.write(data)

        def call(self, coro):
            future = asyncio.run_coroutine_threadsafe(coro, loop)
            try:
                return future.result(timeout=25)
            except concurrent.futures.TimeoutError:
                future.cancel()
                raise BridgeError("请求超时，请重试。", 504) from None

        def dispatch(self, post=False):
            host = self.headers.get("Host", "")
            origin = self.headers.get("Origin")
            media = MEDIA.fullmatch(self.path)
            if not post and media:
                return self.reply(302, location=self.call(bridge.redirect(media.group(1))))
            if not local_request(self.client_address[0], host, self.server.server_port):
                raise BridgeError("此页面仅供本机使用。", 403)
            if origin is not None and origin != "http://" + host:
                raise BridgeError("请求来源不匹配。", 403)
            if post:
                if self.headers.get_content_type() != "application/json" or self.headers.get("Sec-Fetch-Site") == "cross-site":
                    raise BridgeError("只接受本机页面的 JSON 请求。", 403)
                length = int(self.headers.get("Content-Length", 0))
                if not 1 <= length <= 1024:
                    raise BridgeError("请求大小无效。")
                body = json.loads(self.rfile.read(length))
                if not isinstance(body, dict):
                    raise BridgeError("请求格式无效。")
                return self.reply(200, self.call(bridge.control(self.path, body)))
            if self.path == "/":
                return self.reply(200, PAGE.encode("utf-8"), "text/html; charset=utf-8")
            if self.path == "/api/selection":
                return self.reply(200, bridge.selection())
            if self.path == "/api/health":
                return self.reply(200, {"service": "passport-qq-music", "menu_version": MENU_VERSION})
            if self.path == "/api/status":
                return self.reply(200, {"signed_in": bridge.signed_in, "selection": bridge.selection(),
                                       "service": "passport-qq-music"})
            raise BridgeError("页面不存在。", 404)

        def handle_request(self, post=False):
            try:
                self.dispatch(post)
            except BridgeError as exc:
                body = {"error": str(exc)}
                if exc.provider_code is not None:
                    body["provider_code"] = exc.provider_code
                self.reply(exc.status, body)
            except (ValueError, UnicodeError):
                self.reply(400, {"error": "请求格式无效。"})
            except (ConnectionError, OSError):
                self.reply(502, {"error": "连接中断，请重试。"})
            except Exception:
                self.reply(502, {"error": "请求失败，请检查网络、设备连接或账户权限后重试。"})

        def do_GET(self):
            self.handle_request()

        def do_POST(self):
            self.handle_request(True)

    return BridgeHTTPServer((host, port), Handler)

PAGE = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Passport · QQ 音乐</title><style>
:root{font-family:"Segoe UI","Microsoft YaHei",sans-serif;color:#18271f;background:#f2f5f0}
*{box-sizing:border-box}body{margin:0}main{max-width:680px;margin:32px auto;padding:0 18px}
h1{margin:0;font-size:32px}h2{font-size:19px;margin:0 0 12px}small{color:#45604f}
section{background:white;border:1px solid #d7e0d8;border-radius:15px;padding:20px;margin-top:16px}
button,select{font:inherit;padding:8px 13px;border-radius:7px;border:1px solid #abbdae;background:white;cursor:pointer}
button:hover{background:#ebf3eb}button.primary{background:#146341;color:white;border-color:#146341}
button:disabled{opacity:.55;cursor:default}.row{display:flex;align-items:center;gap:10px;flex-wrap:wrap}
#tracks{list-style:none;padding:0}#tracks li{display:flex;justify-content:space-between;align-items:center;gap:12px;padding:9px 0;border-bottom:1px solid #edf0ed}
#qr{width:165px;height:165px;image-rendering:pixelated;display:block;margin:12px 0}#qr[hidden],[hidden]{display:none}
#notice{min-height:1.4em;color:#31553d}p{line-height:1.5}button:focus-visible,select:focus-visible{outline:2px solid #227744;outline-offset:2px}
</style></head><body><main><small>Passport Studio</small><h1>QQ 音乐</h1>
<section><h2>账户</h2><p id="account"></p><div class="row">
<label id="method">扫码应用 <select id="mode"><option value="mobile">QQ 音乐 App</option><option value="wx">微信</option><option value="qq">手机 QQ</option></select></label>
<button id="login">显示登录码</button><button id="refresh" hidden>刷新登录</button><button id="logout" hidden>退出账户</button>
</div><img id="qr" alt="登录二维码" hidden></section>
<section id="library" hidden><h2>我的音乐</h2><label>歌单 <select id="playlists"></select></label>
<ul id="tracks"></ul><button id="more" hidden>下一页</button></section>
<section><h2>设备点播</h2><p id="chosen"></p><div class="row"><button id="play" class="primary">在设备播放</button>
<button id="sample">选择免费样曲</button></div><p><small>设备从 QQ 音乐取流。重新起播或重试时，请保持本机音乐服务运行。</small></p></section>
<p id="notice" role="status" aria-live="polite"></p></main>
<script>
const el=id=>document.getElementById(id);
let chosen, page=1, sequence=0, busy=false;
const instructions={mobile:'打开手机上的 QQ 音乐，从应用内的「扫一扫」扫描下方二维码。',wx:'打开微信，使用「扫一扫」扫描下方二维码。',qq:'打开手机 QQ，使用右上角「+」中的「扫一扫」扫描下方二维码。'};
const sample={mid:'000l6b9v0OZO45',title:'Monkeys Spinning Monkeys',artist:'Kevin MacLeod'};
async function api(path,data){
  const r=await fetch(path,data===undefined?{}:{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(data)});
  const value=await r.json();
  if(!r.ok) throw new Error(value.error || '请求失败');
  return value;
}
function note(text){el('notice').textContent=text}
function choose(track){chosen=track;el('chosen').textContent=track.title+' · '+track.artist}
function task(fn){return async()=>{if(busy)return;busy=true;try{await fn()}catch(e){note(e.message)}finally{busy=false}}}
function option(value,label){const o=document.createElement('option');o.value=value;o.textContent=label;return o}
function account(signed){
  el('login').hidden=signed;el('logout').hidden=!signed;el('refresh').hidden=!signed;el('library').hidden=!signed;
  el('method').hidden=signed;
  el('account').textContent=signed?'QQ 音乐已登录':'可直接播放免费样曲，也可扫码选择自己的歌曲。';
}
async function tracks(){
  const list=el('tracks'), playlist=el('playlists').value;
  const value=await api('/api/library',{playlist,page});
  list.replaceChildren();
  for(const track of value.tracks){
    const item=document.createElement('li'),name=document.createElement('span'),button=document.createElement('button');
    name.textContent=track.title+' · '+track.artist;button.textContent='选择';
    button.onclick=task(async()=>{choose(await api('/api/select',{mid:track.mid}));note('已选择 '+track.title)});
    item.append(name,button);list.append(item)
  }
  if(!value.tracks.length)list.textContent='这个歌单暂时没有歌曲。';
  el('more').hidden=!value.more;
}
async function library(){
  const select=el('playlists');
  select.replaceChildren(option('favorites','我喜欢的歌曲'));
  const value=await api('/api/library',{});
  for(const list of value.playlists)select.append(option(list.id,list.title));
  page=1;await tracks()
}
async function begin(){
  const current=++sequence, mode=el('mode').value;
  el('qr').hidden=true;el('account').textContent='正在获取登录码…';note('');
  const reply=await api('/api/login/start',{mode});
  if(sequence!==current)return;
  el('qr').src='data:'+reply.mime+';base64,'+reply.image;el('qr').hidden=false;
  el('account').textContent=instructions[mode];el('login').textContent='换一个二维码';
  let waiting=true;
  try{
    while(waiting && sequence===current){
      await new Promise(done=>setTimeout(done,2500));
      if(sequence!==current)return;
      const state=(await api('/api/login/poll',{})).state;
      waiting=state==='scan'||state==='conf';
      if(state==='conf')el('account').textContent='已扫码，请在手机上确认。';
      if(state==='signed_in'){account(true);await library();note('已载入歌单')}
      if(!waiting&&state!=='signed_in'){el('account').textContent='登录已结束。';note('可以重新获取登录码，或更换扫码应用。')}
    }
  }catch(e){note(e.message)}
  finally{if(sequence===current){el('qr').hidden=true;el('qr').removeAttribute('src');el('login').textContent='显示登录码'}}
}
function startLogin(){begin().catch(e=>{el('account').textContent='暂时无法获取登录码。';note(e.message)})}
el('login').onclick=startLogin;
el('mode').onchange=startLogin;
el('logout').onclick=task(async()=>{++sequence;await api('/api/login/logout',{});account(false);choose(sample);note('已退出账户')});
el('refresh').onclick=task(async()=>{await api('/api/login/refresh',{});await library();note('登录已刷新')});
el('sample').onclick=task(async()=>{choose(await api('/api/select',{mid:sample.mid}));note('已选择免费样曲')});
el('play').onclick=task(async()=>{note('正在检查这首歌能否在设备上播放…');const value=await api('/api/play',{mid:chosen.mid});note(value.device.message || value.device.error || (value.device.ok?'设备已接收，请查看硬件播放状态。':'设备未接收。'))});
el('playlists').onchange=task(async()=>{page=1;await tracks()});
el('more').onclick=task(async()=>{page++;try{await tracks()}catch(e){page--;throw e}});
(async()=>{choose(sample);const s=await api('/api/status');choose(s.selection);account(s.signed_in);if(s.signed_in)await library()})().catch(e=>note(e.message));
</script></body></html>"""


async def serve(port):
    try:
        from qq_web_session import WebMusicClient
    except ImportError as exc:
        raise SystemExit("请安装 QQ 音乐组件：python -m pip install qqmusic-api-python==0.9.0") from exc

    def deliver(*args, **kwargs):
        from qqmusic_device import play_on_device
        return play_on_device(*args, **kwargs)

    with TemporaryDirectory(prefix="passport-qq-") as tmp:
        async with WebMusicClient(device_path=str(Path(tmp) / "device.json")) as client:
            bridge = QQBridge(client, deliver, port)
            server = make_server(bridge, asyncio.get_running_loop(), port)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            print(f"QQ 音乐控制页 http://127.0.0.1:{server.server_port}/", flush=True)
            try:
                await asyncio.Event().wait()
            finally:
                server.shutdown()
                server.server_close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=PORT)
    try:
        asyncio.run(serve(parser.parse_args().port))
    except KeyboardInterrupt:
        pass
