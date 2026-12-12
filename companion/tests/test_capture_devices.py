from contextlib import nullcontext
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import mic_monitor


class CaptureDeviceTests(unittest.TestCase):
    def setUp(self):
        self.rows = [{"id": "a", "name": "USB mic"}, {"id": "b", "name": "USB mic"}]
        self.defaults = ["a", "a", "b"]
        self.write = Mock(side_effect=self.apply_role)
        self.create_policy = Mock(return_value=object())
        self.enterContext(patch.multiple(
            mic_monitor, create=True,
            _capture_enumerator=lambda: nullcontext(object()),
            _capture_rows=lambda _: self.rows,
            _default_capture_id=lambda _, role: self.defaults[role],
            _write_default=self.write,
            _create_instance=self.create_policy,
            _CLSID_PolicyConfigClient=object(),
            _IID_IPolicyConfig=object(),
            _release=Mock(),
        ))

    def apply_role(self, _policy, device_id, role):
        self.defaults[role] = device_id

    def test_duplicate_names_and_system_default_are_read_only(self):
        self.assertEqual(mic_monitor.list_capture_devices(), {
            "devices": self.rows, "default_id": "a", "communications_id": "b",
        })
        self.create_policy.assert_not_called()

    def test_missing_or_playback_endpoint_is_rejected_without_setting_roles(self):
        with self.assertRaisesRegex(ValueError, "不可用"):
            mic_monitor.set_default_capture_device("playback-or-disconnected")
        self.create_policy.assert_not_called()

    def test_setting_general_default_also_aligns_communications_and_second_call_is_idle(self):
        self.assertEqual(mic_monitor.set_default_capture_device("a")["default_id"], "a")
        self.assertEqual(self.defaults, ["a", "a", "a"])
        mic_monitor.set_default_capture_device("a")
        self.assertEqual(self.write.call_count, 1)

    def test_partial_failure_rolls_back_every_role_including_os_coupled_roles(self):
        self.defaults = ["a", "a", "previous-comms"]

        def partially_apply(_policy, device_id, role):
            if role == 2 and device_id == "b":
                raise OSError("Windows 拒绝通讯设备切换")
            self.defaults[role] = device_id
            if role == 0 and device_id == "b":
                self.defaults[1] = device_id

        self.write.side_effect = partially_apply
        with self.assertRaisesRegex(OSError, "Windows 拒绝"):
            mic_monitor.set_default_capture_device("b")
        self.assertEqual(self.defaults, ["a", "a", "previous-comms"])

    def test_silent_windows_failure_is_detected_by_readback(self):
        self.write.side_effect = None
        with self.assertRaisesRegex(OSError, "未将"):
            mic_monitor.set_default_capture_device("a")
        self.assertEqual(self.defaults, ["a", "a", "b"])

    def test_no_devices_and_no_default(self):
        self.rows = []
        self.defaults = ["", "", ""]
        self.assertEqual(mic_monitor.list_capture_devices(), {
            "devices": [], "default_id": "", "communications_id": "",
        })
