import unittest
from pathlib import Path
import sys
from unittest.mock import Mock, call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import qqmusic_device


class MusicServiceUpgradeTests(unittest.TestCase):
    def test_direct_wechat_needs_no_local_services(self):
        device = Mock()
        device.auth_snapshot.return_value = {"paired": True}
        device.rpc.side_effect = [{"ok": True, "fw": "0.2.0-rc.71", "qq_scan": True}, {"ok": True}]
        with patch.object(qqmusic_device, "_ensure_process") as launch:
            reply = qqmusic_device.open_music_page(1234, device)
            self.assertIn("微信", reply["message"])
            device.rpc.assert_called_with("app_open", {"app": 18}, retries=1)
            launch.assert_not_called()

    def test_on_device_login_no_browser_popup(self):
        device = Mock()
        device.auth_snapshot.return_value = {"paired": True}
        device.rpc.side_effect = [{"ok": True, "qq_seven": True, "qq_scan": True}, {"ok": True}]
        with patch.object(qqmusic_device, "_ensure_process", side_effect=[
                {"menu_version": 2}, {"menu_version": 2, "device_login": True, "token": "x" * 32}]), \
                patch.object(qqmusic_device.webbrowser, "open") as browser:
            self.assertTrue(qqmusic_device.open_music_page(1234, device)["ok"])
            browser.assert_not_called()

    def test_existing_services_match_the_paired_firmware(self):
        token = "A" * 32
        for firmware, account_version, catalog_version, media_port, catalog_port, ok in (
            ({}, None, None, 18767, 18769, True),
            ({}, 2, 2, 18767, 18769, True),
            ({"qq_seven": True}, 2, 2, 18772, 18771, True),
            ({"qq_seven": True}, None, 2, 18772, 18771, False),
        ):
            with self.subTest(firmware=firmware, account=account_version, catalog=catalog_version):
                account = {"service": "passport-qq-music"}
                catalog = {"token": token}
                if account_version is not None:
                    account["menu_version"] = account_version
                if catalog_version is not None:
                    catalog["menu_version"] = catalog_version
                device = Mock()
                device.online.return_value = True
                device.auth_snapshot.return_value = {"paired": True}
                device.rpc.side_effect = [{"ok": True, **firmware}, {"ok": True}]
                with patch.object(qqmusic_device, "_local_json", side_effect=[account, catalog]) as probe, \
                        patch.object(qqmusic_device.subprocess, "Popen") as spawn, \
                        patch.object(qqmusic_device.webbrowser, "open", return_value=True) as browser:
                    result = qqmusic_device.open_music_page(9999, device)
                self.assertEqual(result["ok"], ok)
                spawn.assert_not_called()
                self.assertEqual(probe.call_args_list, [call(media_port, "/api/health"), call(catalog_port, "/api/session")])
                expected = [call("status", {}, retries=1)]
                if ok:
                    params = {"token": token}
                    if firmware:
                        params["menu_version"] = 2
                    expected.append(call("qq_catalog", params, retries=1))
                self.assertEqual(device.rpc.call_args_list, expected)
                browser.assert_called_once_with(f"http://127.0.0.1:{media_port}/")

    def test_offline_opens_current_account_and_starts_the_matching_services(self):
        device = Mock()
        device.online.return_value = False
        account = {"service": "passport-qq-music", "menu_version": 2}
        catalog = {"token": "z" * 32, "menu_version": 2}
        with patch.object(qqmusic_device, "_local_json", side_effect=[{}, account, {}, catalog]), \
                patch.object(qqmusic_device.subprocess, "Popen") as spawn, \
                patch.object(qqmusic_device.webbrowser, "open", return_value=True) as browser:
            self.assertTrue(qqmusic_device.open_music_page(9999, device)["ok"])
        self.assertEqual(spawn.call_args_list[0].args[0][2:], ["--port", "18772"])
        self.assertEqual(spawn.call_args_list[1].args[0][2:], ["--port", "18771", "--media-port", "18772"])
        device.rpc.assert_not_called()
        browser.assert_called_once_with("http://127.0.0.1:18772/")

    def test_point_play_accepts_just_the_two_media_ports(self):
        device = Mock()
        device.online.return_value = True
        device.auth_snapshot.return_value = {"required": True, "paired": True}
        device.rpc.return_value = {"ok": True}
        selection = {"media": "/media/" + "a" * 32, "title": "音乐", "artist": "", "duration": 70}
        for port in (18767, 18772):
            self.assertTrue(qqmusic_device.send_selection(device, {**selection, "port": port})["ok"])
            self.assertEqual(device.rpc.call_args.args[1]["port"], port)
        self.assertFalse(qqmusic_device.send_selection(device, {**selection, "port": 18770})["ok"])
        self.assertEqual(device.rpc.call_count, 2)


if __name__ == "__main__":
    unittest.main()
