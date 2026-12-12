"""QQ Music bridge regression tests. All provider/phone responses are local fakes."""
import asyncio
import http.client
import json
import sys
import threading
import unittest
from importlib.util import find_spec
from pathlib import Path
from types import SimpleNamespace as NS
from unittest.mock import AsyncMock, Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from qq_music_service import BridgeError, PORT, QQBridge, SAMPLE, https_candidates, local_request, make_server


def fake_client():
    track = NS(**{k: v for k, v in SAMPLE.items() if k in ("mid", "title")},
               file=NS(media_mid="abc", model_fields_set={"size_128mp3"}, size_128mp3=1000),
               singer=[NS(name=SAMPLE["artist"])], interval=125)
    return NS(
        credential=NS(musickey="", musicid=7, encrypt_uin="private"),
        song=NS(get_detail=AsyncMock(return_value=NS(track=track)),
                get_cdn_dispatch=AsyncMock(return_value=NS(sip=["http://one.example/", "http://two.example/"]))),
        playback_urls=AsyncMock(return_value=NS(data=[NS(result=0, purl="song.mp3")])),
        user=NS(get_created_songlist=AsyncMock(return_value=NS(playlists=[NS(id=5, title="My list")])),
                get_fav_song=AsyncMock(return_value=NS(songs=[track], hasmore=False, total=1))),
        login=NS(check_expired=AsyncMock(return_value=False), refresh_credential=AsyncMock()),
    )


class SelectionTests(unittest.IsolatedAsyncioTestCase):
    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_personal_menus_require_the_account_and_accept_empty_collection(self):
        self.client.personal_recommendations = AsyncMock(return_value=NS(songs=[self.client.song.get_detail.return_value.track]))
        self.client.collected_playlists = AsyncMock(return_value=NS(playlists=[], hasmore=False, total=0))
        with self.assertRaises(BridgeError) as guest:
            await self.bridge.control("/api/catalog/personal", {"kind": "guess"})
        self.assertEqual(guest.exception.status, 401)
        self.client.personal_recommendations.assert_not_awaited()
        self.client.credential.musickey = "session"
        response = await self.bridge.control("/api/catalog/personal", {"kind": "guess"})
        self.assertEqual(response, {"tracks": [SAMPLE], "more": False})
        response = await self.bridge.control("/api/catalog/personal", {"kind": "collected", "page": 2})
        self.assertEqual(response, {"playlists": [], "more": False})
        self.client.collected_playlists.assert_awaited_once_with(2, 10)

    def setUp(self):
        self.client = fake_client()
        self.deliver = Mock(return_value={"ok": True})
        self.bridge = QQBridge(self.client, self.deliver, PORT)

    def test_candidates_fit_and_stay_on_dispatched_host(self):
        self.assertEqual(https_candidates(["http://one.example/"], "song.mp3"), ["https://one.example/song.mp3"])
        self.assertEqual(https_candidates(["http://one.example/"], "https://elsewhere.example/a"), [])
        self.assertEqual(https_candidates(["http://one.example/"], "x" * 512), [])

    def test_control_requires_local_peer_and_local_host(self):
        self.assertTrue(local_request("127.0.0.1", f"localhost:{PORT}", PORT))
        self.assertFalse(local_request("127.0.0.1", f"other.test:{PORT}", PORT))
        self.assertFalse(local_request("192.168.1.50", f"127.0.0.1:{PORT}", PORT))

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_device_catalog_song_survives_desktop_browsing_and_expires_on_logout(self):
        original = self.bridge.selection()
        path = (await self.bridge.control("/api/catalog/resolve", {"mid": SAMPLE["mid"]}))["media_path"]
        self.assertEqual(original, self.bridge.selection())
        self.deliver.assert_not_called()
        await self.bridge.control("/api/select", {"mid": SAMPLE["mid"]})
        token = path.split("/")[-1]
        self.assertTrue((await self.bridge.redirect(token)).startswith("https://"))
        self.client.playback_urls.assert_awaited_once()
        self.assertTrue((await self.bridge.redirect(token)).startswith("https://"))
        self.assertEqual(self.client.playback_urls.await_count, 2)
        await self.bridge.control("/api/login/logout", {})
        with self.assertRaisesRegex(BridgeError, "切换"):
            await self.bridge.redirect(token)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_play_sends_only_scoped_media_and_selected_metadata(self):
        result = await self.bridge.control("/api/play", {"mid": SAMPLE["mid"]})
        path = result["selection"]["media_path"]
        self.assertRegex(path, r"^/media/[A-Za-z0-9_-]{32}$")
        self.deliver.assert_called_once_with(path, SAMPLE["title"], SAMPLE["artist"], 125, port=PORT)
        self.assertTrue(result["device"]["ok"])
        token = path.rsplit("/", 1)[-1]
        self.assertEqual(await self.bridge.redirect(token), "https://one.example/song.mp3")
        self.assertIsNone(self.bridge.launch_url)
        self.client.playback_urls.assert_awaited_once()
        self.assertEqual(await self.bridge.redirect(token), "https://two.example/song.mp3")
        self.assertEqual(self.client.playback_urls.await_count, 2)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_rejected_play_preserves_previous_track_and_reports_provider_code(self):
        await self.bridge.control("/api/play", {})
        playing = self.bridge.playing
        for code, status, reason in [(104003, 403, "权限"), (104013, 403, "设备"),
                                     (104004, 502, "签发"), (999, 502, "地址"), (0, 502, "为空")]:
            with self.subTest(code=code):
                self.client.playback_urls.return_value = NS(data=[NS(result=code, purl="")])
                with self.assertRaises(BridgeError) as blocked:
                    await self.bridge.control("/api/play", {})
                self.assertEqual((blocked.exception.status, blocked.exception.provider_code), (status, code))
                self.assertIn(reason, str(blocked.exception))
                self.assertIs(self.bridge.current, playing)
                self.assertIs(self.bridge.playing, playing)
        self.client.playback_urls.return_value = NS(data=[])
        with self.assertRaisesRegex(BridgeError, "没有返回"):
            await self.bridge.control("/api/play", {})
        self.client.song.get_detail.return_value.track.file.size_128mp3 = 0
        with self.assertRaisesRegex(BridgeError, "标准 MP3"):
            await self.bridge.control("/api/play", {})
        self.deliver.assert_called_once()

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_unused_launch_url_expires_and_is_released(self):
        with patch("qq_music_service.LAUNCH_URL_SECONDS", 0):
            selected = (await self.bridge.control("/api/play", {}))["selection"]
        await asyncio.sleep(0.01)
        self.assertIsNone(self.bridge.launch_url)
        self.assertIsNone(self.bridge.launch_expiry)
        await self.bridge.redirect(selected["media_path"].rsplit("/", 1)[-1])
        self.assertEqual(self.client.playback_urls.await_count, 2)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_upstream_http_error_is_distinct_from_song_permission(self):
        from qqmusic_api.core.exceptions import HTTPError

        self.client.playback_urls.side_effect = HTTPError("private response contents", 403)
        with self.assertRaisesRegex(BridgeError, "HTTP 403") as upstream:
            await self.bridge.control("/api/play", {})
        self.assertEqual(upstream.exception.status, 502)
        self.assertIsNone(upstream.exception.provider_code)
        self.assertNotIn("private", str(upstream.exception))
        self.deliver.assert_not_called()

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_failed_device_delivery_preserves_playing_track(self):
        await self.bridge.control("/api/play", {})
        previous = self.bridge.playing
        self.deliver.return_value = {"ok": False, "error": "device_offline"}
        rejected = await self.bridge.control("/api/play", {})
        self.assertFalse(rejected["device"]["ok"])
        self.assertIs(self.bridge.playing, previous)
        self.assertIs(self.bridge.current, previous)
        self.assertIsNone(self.bridge.launch_url)
        rejected_token = rejected["selection"]["media_path"].rsplit("/", 1)[-1]
        with self.assertRaises(BridgeError):
            await self.bridge.redirect(rejected_token)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_concurrent_browse_and_logout_during_dispatch(self):
        for action in ("/api/select", "/api/login/logout"):
            entered = threading.Event()
            finish = threading.Event()
            def deliver(*args, **kwargs):
                entered.set()
                finish.wait(timeout=2)
                return {"ok": True}

            self.bridge.deliver = deliver
            play = asyncio.create_task(self.bridge.control("/api/play", {}))
            self.assertTrue(await asyncio.to_thread(entered.wait, 2))
            dispatched = self.bridge.dispatching
            await self.bridge.control(action, {})
            browsing = self.bridge.current
            try:
                if action == "/api/select":
                    self.assertEqual(await self.bridge.redirect(dispatched[0]), "https://one.example/song.mp3")
                else:
                    with self.assertRaises(BridgeError):
                        await self.bridge.redirect(dispatched[0])
            finally:
                finish.set()
            if action == "/api/select":
                self.assertTrue((await play)["device"]["ok"])
                self.assertIs(self.bridge.playing, dispatched)
            else:
                with self.assertRaisesRegex(BridgeError, "账户已切换"):
                    await play
                self.assertIsNone(self.bridge.playing)
            self.assertIs(self.bridge.current, browsing)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_device_retry_uses_fresh_url_and_alternate_cdn(self):
        token = self.bridge.current[0]
        self.assertEqual(await self.bridge.redirect(token), "https://one.example/song.mp3")
        self.assertEqual(await self.bridge.redirect(token), "https://two.example/song.mp3")
        self.assertEqual(self.client.playback_urls.await_count, 2)
        self.client.playback_urls.return_value = NS(data=[NS(result=104003, purl="")])
        with self.assertRaises(BridgeError) as blocked:
            await self.bridge.redirect(token)
        self.assertEqual(blocked.exception.status, 403)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_selection_keeps_playing_track_valid_until_logout(self):
        sent = await self.bridge.control("/api/play", {"mid": SAMPLE["mid"]})
        token = sent["selection"]["media_path"].rsplit("/", 1)[-1]
        await self.bridge.control("/api/select", {"mid": SAMPLE["mid"]})
        self.assertTrue((await self.bridge.redirect(token)).startswith("https://"))
        await self.bridge.control("/api/login/logout", {})
        with self.assertRaises(BridgeError):
            await self.bridge.redirect(token)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_device_scan_reuses_qr_until_expired_and_finishes_on_phone(self):
        confirm, finish = asyncio.Event(), asyncio.Event()
        async def push(qr, deadline):
            yield NS(done=False, event=NS(name="SCAN"))
            await confirm.wait()
            yield NS(done=False, event=NS(name="CONF"))
            await finish.wait()
            yield NS(done=True, credential=NS(musickey="fake-only"))
        self.client.login.get_qrcode = AsyncMock(side_effect=lambda mode: NS(data=b"qr", mimetype="image/png"))
        self.client.login.checking_mobile_qrcode = push
        async def login(action):
            return await self.bridge.control("/api/login/device_" + action, {})
        with patch("qq_music_service.mobile_login_url", return_value="https://c6.y.qq.com/test"):
            first = await login("start")
            self.assertEqual(first["state"], "scan")
            self.assertEqual(await login("start"), first)
            self.assertEqual(self.client.login.get_qrcode.await_count, 1)
            self.bridge.device_until = 0
            self.assertEqual(await login("poll"), {"state": "expired"})
            await login("start")
            self.assertEqual(self.client.login.get_qrcode.await_count, 2)
            confirm.set()
            await asyncio.sleep(0)
            self.assertEqual(await login("poll"), {"state": "conf"})
            finish.set()
            await self.bridge.mobile_task
            self.assertEqual(await login("poll"), {"state": "signed_in"})
            self.assertEqual(await login("start"), {"state": "signed_in"})

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_music_app_code_uses_push_login_and_switch_cancels_listener(self):
        from qqmusic_api.models.login import QRLoginType

        closed = asyncio.Event()
        async def push(qr, deadline):
            try:
                yield NS(done=False, event=NS(name="SCAN"))
                await asyncio.Event().wait()
            finally:
                closed.set()

        self.client.login.get_qrcode = AsyncMock(return_value=NS(data=b"qr", mimetype="image/png"))
        self.client.login.check_qrcode = AsyncMock()
        self.client.login.checking_mobile_qrcode = push
        started = await self.bridge.control("/api/login/start", {})
        self.assertEqual(started["mode"], "mobile")
        self.client.login.get_qrcode.assert_awaited_once_with(QRLoginType.MOBILE)
        self.assertEqual(await self.bridge.control("/api/login/poll", {}), {"state": "scan"})
        self.client.login.check_qrcode.assert_not_awaited()
        self.client.login.get_qrcode.return_value = NS(data=b"jpg", mimetype="image/jpeg")
        wx = await self.bridge.control("/api/login/start", {"mode": "wx"})
        self.assertEqual((wx["mode"], wx["mime"]), ("wx", "image/jpeg"))
        await asyncio.wait_for(closed.wait(), 1)

    @unittest.skipUnless(find_spec("qqmusic_api"), "install companion requirements")
    async def test_scan_then_personal_favorites(self):
        self.client.login.get_qrcode = AsyncMock(return_value=NS(data=b"png", mimetype="image/png"))
        self.client.login.check_qrcode = AsyncMock(return_value=NS(
            done=True, credential=NS(musickey="test-only", encrypt_uin="private", musicid=7)))
        self.assertEqual((await self.bridge.control("/api/login/start", {"mode": "qq"}))["state"], "scan")
        self.assertEqual(await self.bridge.control("/api/login/poll", {}), {"state": "signed_in"})
        self.assertEqual(await self.bridge.control("/api/library", {}),
                         {"playlists": [{"id": "5", "title": "My list"}]})
        songs = await self.bridge.control("/api/library", {"playlist": "favorites", "page": 2})
        self.assertEqual(songs["tracks"][0]["title"], SAMPLE["title"])
        self.client.user.get_fav_song.assert_awaited_once_with("private", page=2, num=30)
        self.assertNotIn("private", json.dumps(songs))
        await self.bridge.control("/api/login/refresh", {})
        self.client.login.refresh_credential.assert_awaited_once()


class HttpTests(unittest.TestCase):
    def test_control_post_origin_and_no_store(self):
        bridge = QQBridge(fake_client(), Mock(), 0)
        loop = asyncio.new_event_loop()
        server = make_server(bridge, loop, 0)
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=2)
            conn.request("GET", "/api/health")
            r = conn.getresponse()
            self.assertEqual(json.loads(r.read())["service"], "passport-qq-music")
            self.assertEqual(r.headers["Cache-Control"], "no-store")
            conn.request("POST", "/api/play", "{}", {"Origin": "http://example.test", "Content-Type": "application/json"})
            r = conn.getresponse()
            self.assertEqual(r.status, 403)
            r.read()
            conn.close()
        finally:
            server.shutdown()
            thread.join()
            server.server_close()
            loop.close()


if __name__ == "__main__":
    unittest.main()
