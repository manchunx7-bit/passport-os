"""Offline checks for QQ Music's WEB session scope using synthetic account data."""

import asyncio
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import threading
import unittest
from unittest.mock import patch

from niquests import AsyncSession
from qqmusic_api.core.exceptions import HTTPError
from qqmusic_api.core.transport import PreparedRequest, TransportError
from qqmusic_api.models.request import Credential
from qqmusic_api.modules.song import SongFileInfo

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from qq_web_session import WebMusicClient, _authorized_request


class WebMusicSessionTests(unittest.TestCase):
    def test_foreign_urls_are_rejected_before_send(self):
        credential = Credential(musicid=7, str_musicid="7", musickey="fixture")
        payload = {"comm": {"platform": "yqq.json", "uin": "7"},
                   "req_0": {"module": "music.vkey.GetVkey", "method": "UrlGetVkey"}}
        for url in ("https://cdn.example.com/audio.mp3", "http://u.y.qq.com/cgi-bin/musicu.fcg",
                    "https://u.y.qq.com/cgi-bin/other", "https://u.y.qq.com.evil.invalid/cgi-bin/musicu.fcg"):
            with self.subTest(url=url), self.assertRaises(TransportError):
                _authorized_request(PreparedRequest("POST", url, {"json": payload}), credential)

    def test_sdk_guest_login_logout_and_redirect(self):
        received = []

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_POST(self):
                request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                received.append((self.path, self.headers.get("Cookie", "")))
                if self.path == "/redirect":
                    self.send_response(307)
                    self.send_header("Location", f"http://localhost:{server.server_port}/cdn")
                    body = b""
                else:
                    self.send_response(200)
                    method = request["req_0"]["method"]
                    if method == "get_radio_track":
                        data = {"tracks": []}
                    elif method == "CgiGetPlaylistFavInfo":
                        data = {"number": 0, "hasmore": 0, "total": 0, "hide": 0,
                                "v_list": [], "v_delTids": [], "v_failTids": []}
                    else:
                        data = {"midurlinfo": [{"result": 104003, "purl": "", "songmid": "synthetic",
                                               "filename": "synthetic", "vkey": "", "ekey": ""}]}
                    body = json.dumps({"code": 0, "req_0": {"code": 0, "data": data}}).encode()
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        send = AsyncSession.request
        path = "/origin"

        async def local_request(session, method, url, **kwargs):
            self.assertEqual(url, "https://u.y.qq.com/cgi-bin/musicu.fcg")
            return await send(session, method, f"http://127.0.0.1:{server.server_port}{path}", **kwargs)

        async def run(device_path):
            nonlocal path
            files = [SongFileInfo(mid="synthetic")]
            async with WebMusicClient(device_path=device_path) as client:
                await client.playback_urls(files)
                client.credential = Credential(musicid=7, str_musicid="7", musickey="fixture")
                denied = await client.playback_urls(files)
                self.assertEqual(denied.data[0].result, 104003)
                self.assertEqual((await client.personal_recommendations()).songs, [])
                self.assertEqual((await client.collected_playlists(1, 10)).playlists, [])
                # An ordinary SDK request outside playback_urls() must stay unmodified.
                await client.song.get_song_urls(files)
                path = "/redirect"
                with self.assertRaises(HTTPError):
                    await client.playback_urls(files)
                path = "/origin"
                client.credential = Credential()
                await client.playback_urls(files)

        try:
            with TemporaryDirectory() as folder, patch.object(AsyncSession, "request", local_request):
                asyncio.run(run(str(Path(folder) / "device.json")))
            self.assertEqual([u for u, _ in received], ["/origin"] * 5 + ["/redirect", "/origin"])
            self.assertEqual([bool(cookie) for _, cookie in received], [False, True, True, True, False, True, False])
            self.assertIn("qqmusic_key=fixture", received[1][1])
        finally:
            server.shutdown()
            server.server_close()
