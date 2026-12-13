import unittest
from pathlib import Path
import sys
from unittest.mock import Mock, call

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import qqmusic_device


class DirectQqStartupTests(unittest.TestCase):
    def test_supports_direct_qq_by_flag_and_semver(self) -> None:
        self.assertTrue(qqmusic_device.supports_direct_qq({"qq_direct": True}))
        for fw in ("0.2.0-rc.71", "0.2.0-rc.72", "0.2.0", "0.2.1", "0.3.0", "1.0.0", "v0.2.0"):
            with self.subTest(fw=fw):
                self.assertTrue(qqmusic_device.supports_direct_qq({"fw": fw, "qq_scan": True}))
        for status in (
            {"fw": "0.2.0-rc.70", "qq_scan": True},
            {"fw": "0.2.0-rc.71", "qq_scan": False},
            {"fw": "0.1.9", "qq_scan": True},
            {"fw": "bad-version", "qq_scan": True},
            {},
        ):
            with self.subTest(status=status):
                self.assertFalse(qqmusic_device.supports_direct_qq(status))

    def test_open_music_page_opens_app_18_for_supported_firmware(self) -> None:
        for status in (
            {"ok": True, "fw": "0.2.0-rc.71", "qq_scan": True},
            {"ok": True, "fw": "0.2.0", "qq_scan": True},
            {"ok": True, "fw": "0.2.1", "qq_direct": True},
        ):
            with self.subTest(status=status):
                device = Mock()
                device.online.return_value = True
                device.auth_snapshot.return_value = {"paired": True}
                device.rpc.side_effect = [status, {"ok": True}]
                reply = qqmusic_device.open_music_page(device)
                self.assertTrue(reply["ok"])
                self.assertIn("微信", reply["message"])
                self.assertEqual(
                    device.rpc.call_args_list,
                    [call("status", {}, retries=1), call("app_open", {"app": 18}, retries=1)],
                )

    def test_open_music_page_handles_offline_unpaired_old_fw_and_disabled(self) -> None:
        device = Mock()
        device.online.return_value = False
        self.assertEqual(qqmusic_device.open_music_page(device)["error"], "device_offline")
        device.rpc.assert_not_called()

        device.online.return_value = True
        device.auth_snapshot.return_value = {"paired": False}
        self.assertEqual(qqmusic_device.open_music_page(device)["error"], "not_paired")
        device.rpc.assert_not_called()

        device.auth_snapshot.return_value = {"paired": True}
        device.rpc.return_value = {"ok": True, "fw": "0.2.0-rc.70", "qq_scan": True}
        old = qqmusic_device.open_music_page(device)
        self.assertFalse(old["ok"])
        self.assertEqual(old["error"], "firmware_too_old")
        self.assertIn("固件升级", old["message"])

        device.rpc.side_effect = [{"ok": True, "qq_direct": True}, {"ok": False, "error": "app_disabled"}]
        disabled = qqmusic_device.open_music_page(device)
        self.assertEqual(disabled, {"ok": False, "error": "app_disabled"})


if __name__ == "__main__":
    unittest.main()
