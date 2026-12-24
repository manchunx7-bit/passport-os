"""Mac window start-up: early page attachment and recovery from a page that never starts."""

from pathlib import Path
import sys
import tempfile
import threading
import types
import unittest
from unittest import mock
import urllib.request

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import studio_app
from studio_app import StudioBackend, create_http_server


class MacWindowTests(unittest.TestCase):
    def watch(self, reload_page, open_browser, ui_seen=None, closed=None):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "studio.log"
            result = studio_app._watch_mac_page(threading.Event(), ui_seen or threading.Event(),
                                                closed or threading.Event(), reload_page, open_browser,
                                                log, timeout=0.05)
            self.log = log.read_text(encoding="utf-8") if log.exists() else ""
        return result

    def test_ready_or_closed_page_is_left_alone(self):
        done = threading.Event()
        done.set()
        for kwargs, expected in (({"ui_seen": done}, "ready"), ({"closed": done}, "closed")):
            reload_page, browser = mock.Mock(), mock.Mock()
            self.assertEqual(self.watch(reload_page, browser, **kwargs), expected)
            reload_page.assert_not_called()
            browser.assert_not_called()

    def test_reload_recovers_without_browser(self):
        ui_seen, browser = threading.Event(), mock.Mock()
        self.assertEqual(self.watch(ui_seen.set, browser, ui_seen=ui_seen), "ready")
        browser.assert_not_called()

    def test_dead_page_reloads_once_then_opens_browser(self):
        reload_page, browser = mock.Mock(), mock.Mock()
        self.assertEqual(self.watch(reload_page, browser), "browser")
        reload_page.assert_called_once_with()
        browser.assert_called_once_with()
        self.assertEqual(self.log.count("page_requested=False"), 2)

    def test_server_reports_page_and_script_requests(self):
        seen = []
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend, window_ctrl={
            "page_seen": lambda: seen.append("page"), "ui_seen": lambda: seen.append("ui")})
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            for path in ("/", "/api/state"):
                with urllib.request.urlopen(f"http://127.0.0.1:{server.server_address[1]}{path}", timeout=10) as r:
                    r.read()
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()
        self.assertEqual(seen, ["page", "ui"])

    def test_page_is_attached_before_loading_finishes(self):
        view = mock.Mock()
        view.webview.window.return_value = None
        view.window.setContentView_.side_effect = lambda page: setattr(page.window, "return_value", view.window)
        cocoa = types.SimpleNamespace(BrowserView=types.SimpleNamespace(instances={"master": view}))
        with mock.patch.dict(sys.modules, {"webview": mock.Mock(), "webview.platforms": mock.Mock(),
                                           "webview.platforms.cocoa": cocoa}):
            self.assertTrue(studio_app._attach_mac_webview(types.SimpleNamespace(uid="master")))
        view.window.setContentView_.assert_called_once_with(view.webview)


if __name__ == "__main__":
    unittest.main()
