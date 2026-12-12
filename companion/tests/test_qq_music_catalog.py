import asyncio
import http.client
import json
from pathlib import Path
import sys
import threading
import unittest
from types import SimpleNamespace as NS
from unittest.mock import AsyncMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from qq_music_catalog import account_page, catalog_request, make_catalog_server, resolve_media
from qq_music_service import BridgeError


class CatalogPages(unittest.IsolatedAsyncioTestCase):
    async def test_device_login_returns_only_scan_link_and_states(self):
        url = "https://c6.y.qq.com/test"
        with patch("qq_music_catalog.music_request", return_value={
                "state": "scan", "url": url, "credential": "never forward"}) as request:
            self.assertEqual(await catalog_request(None, "/catalog/login/start"), {"state": "scan", "url": url})
            request.assert_called_once_with("/api/login/device_start", {})
            self.assertEqual(await catalog_request(None, "/catalog/login/poll"), {"state": "scan"})
            request.return_value = {"state": "scan", "url": "https://example.org/"}
            with self.assertRaises(BridgeError):
                await catalog_request(None, "/catalog/login/start")
            with self.assertRaises(BridgeError):
                await catalog_request(None, "/catalog/login/logout")

    async def test_new_songs_region_pagination_and_guest_featured_detail(self):
        songs = [NS(mid=str(i), title=f"歌{i}", singer=[], interval=44) for i in range(12)]
        client = NS(recommend=NS(get_recommend_newsong=AsyncMock(return_value=NS(songs=songs)),
                                 get_recommend_songlist=AsyncMock(return_value=NS(
                                     songlists=[NS(id=123, title="精选")], has_more=True))),
                    songlist=NS(get_detail=AsyncMock(return_value=NS(songs=songs[:10], hasmore=1, total=12))))
        first = await catalog_request(client, "/catalog/new?page=1&id=5")
        self.assertEqual((len(first["items"]), first["more"]), (10, True))
        second = await catalog_request(client, "/catalog/new?page=2&id=6")
        self.assertEqual(([row["id"] for row in second["items"]], second["more"]), (["10", "11"], False))
        client.recommend.get_recommend_newsong.assert_awaited_with(type=6)
        with self.assertRaises(BridgeError):
            await catalog_request(client, "/catalog/new?page=1&id=9")
        with patch("qq_music_catalog.music_request", side_effect=AssertionError("guest route accessed the account")):
            featured = await catalog_request(client, "/catalog/featured?page=2")
            self.assertTrue(featured["more"])
            self.assertEqual(featured["items"][0]["id"], "123")
            detail = await catalog_request(client, "/catalog/public_playlist?page=1&id=123")
            self.assertEqual((len(detail["items"]), detail["more"]), (10, True))
            client.songlist.get_detail.assert_awaited_once_with(123, page=1, num=10)

    async def test_personal_catalog_uses_account_and_preserves_legacy_login(self):
        with patch("qq_music_catalog.music_request", return_value={
                "playlists": [{"id": "42", "title": "已收藏"}], "more": False}) as req:
            result = await catalog_request(None, "/catalog/collected?page=2")
            self.assertEqual(result["items"][0]["id"], "42")
            req.assert_called_once_with("/api/catalog/personal", {"kind": "collected", "page": 2})
        with patch("qq_music_catalog.music_request", side_effect=BridgeError("旧版", 404)) as req:
            with self.assertRaisesRegex(BridgeError, "更新"):
                await catalog_request(None, "/catalog/guess?page=1")
            req.assert_called_once_with("/api/catalog/personal", {"kind": "guess", "page": 1})
        with self.assertRaises(BridgeError):
            await catalog_request(None, "/catalog/guess?page=2")

    async def test_ranking_ids_offset_and_last_page(self):
        song = NS(mid="music1", title="热歌", singer=[NS(name="歌手")], interval=130)
        client = NS(top=NS(get_detail=AsyncMock(return_value=NS(songs=[song], info=NS(total_num=11)))))
        first = await catalog_request(client, "/catalog/hot?page=1")
        self.assertEqual(first, {"items": [{"id": "music1", "title": "热歌", "artist": "歌手",
                                           "duration": 130}], "more": True})
        client.top.get_detail.assert_awaited_once_with(26, num=10, page=1, tag=False)
        self.assertFalse((await catalog_request(client, "/catalog/pop?page=2"))["more"])
        client.top.get_detail.assert_awaited_with(4, num=10, page=2, tag=False)

    def test_account_pages_span_desktop_provider_pages(self):
        def library(path, body):
            self.assertEqual(path, "/api/library")
            self.assertEqual(body["playlist"], "favorites")
            ids = range(30) if body["page"] == 1 else range(30, 32)
            return {"tracks": [{"mid": str(i), "title": str(i), "artist": "AA", "duration": i}
                               for i in ids], "more": body["page"] == 1}
        with patch("qq_music_catalog.music_request", side_effect=library):
            third = account_page("favorites", "", 3)
            self.assertTrue(third["more"])
            self.assertEqual([x["id"] for x in third["items"]], list(map(str, range(20, 30))))
            self.assertEqual(account_page("favorites", "", 4)["items"][0]["id"], "30")
            self.assertFalse(account_page("favorites", "", 4)["more"])

    def test_playlist_ids_and_titles_survive_paging(self):
        playlists = [{"id": str(i), "title": "中" * 120} for i in range(12)]
        with patch("qq_music_catalog.music_request", return_value={"playlists": playlists}):
            page = account_page("playlists", "", 2)
            self.assertFalse(page["more"])
            self.assertEqual([r["id"] for r in page["items"]], ["10", "11"])
            self.assertEqual(len(page["items"][0]["title"].encode()), 90)

    def test_legacy_session_preflights_without_sending_another_desktop_play(self):
        path = "/media/" + "a" * 32
        with patch("qq_music_catalog.music_request",
                   side_effect=[BridgeError("页面不存在", 404), {"media_path": path}, {}]) as request:
            self.assertEqual(resolve_media("music1"), {"media_path": path, "media_port": 18772})
            self.assertEqual([call.args[0] for call in request.call_args_list],
                             ["/api/catalog/resolve", "/api/select", path])
        with patch("qq_music_catalog.music_request", side_effect=BridgeError("权限", 403)) as request:
            with self.assertRaisesRegex(BridgeError, "权限"):
                resolve_media("music1")
            self.assertEqual(request.call_count, 1)

    async def test_http_discovery_stays_local_and_hardware_requires_its_token(self):
        client = NS(top=NS(get_detail=AsyncMock(return_value=NS(songs=[], info=NS(total_num=0)))))
        server = make_catalog_server(client, asyncio.get_running_loop(), host="127.0.0.1", port=0)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        def get(path, headers=None):
            conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=3)
            try:
                conn.request("GET", path, headers=headers or {})
                response = conn.getresponse()
                return response.status, json.loads(response.read())
            finally:
                conn.close()
        try:
            self.assertEqual((await asyncio.to_thread(get, "/api/session", {"Host": "example.test"}))[0], 403)
            self.assertEqual((await asyncio.to_thread(get, "/api/session", {"Origin": "https://example.test"}))[0], 403)
            status, auth = await asyncio.to_thread(get, "/api/session")
            self.assertEqual(status, 200)
            self.assertRegex(auth["token"], r"^[A-Za-z0-9_-]{32}$")
            self.assertEqual(auth["menu_version"], 2)
            headers = {"Authorization": "Bearer " + auth["token"]}
            self.assertEqual((await asyncio.to_thread(get, "/catalog/hot?page=1"))[0], 403)
            self.assertEqual((await asyncio.to_thread(get, "/catalog/hot?page=1", headers)),
                             (200, {"items": [], "more": False}))
            for path in ("/catalog/playlist?page=1&id=no", "/catalog/hot?page=0",
                         "/catalog/favorites?page=1&page=2"):
                self.assertEqual((await asyncio.to_thread(get, path, headers))[0], 400)
        finally:
            await asyncio.to_thread(server.shutdown)
            server.server_close()
