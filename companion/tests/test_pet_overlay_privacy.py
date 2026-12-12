"""The first character after moving focus must use the new field's password flag."""

import io
import json
from pathlib import Path
import queue
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from pet_overlay import _OverlayHost


class OverlayPrivacyTests(unittest.TestCase):
    def setUp(self):
        self.host = _OverlayHost.__new__(_OverlayHost)
        self.host.inbox = queue.Queue()
        self.host.privacy = False
        self.host.privacy_guard = True
        self.host._automation_element = Mock()
        self.read_flag = self.host._automation_element.FocusedElement.GetCurrentPropertyValue

    def render(self, *states):
        messages = []
        self.host._post_js = messages.append
        stream = "\n".join(json.dumps(dict(type="state", **state)) for state in states)
        with patch("sys.stdin", io.StringIO(stream)):
            self.host._stdin_loop()
        self.host._drain_inbox()
        return messages

    def test_first_key_after_focus_moves_to_password(self):
        self.read_flag.side_effect = [False, True]
        keys = [{"vk": 65, "down": True}, {"vk": 66, "down": True}]
        normal, password = self.render({"keys": keys}, {"keys": keys, "key_pulse": 2})
        self.assertEqual(normal["keys"], keys)
        self.assertFalse(normal["privacy"])
        self.assertFalse(normal.get("suppress_glyphs"))
        self.assertEqual((password["keys"], password["key_pulse"], password["privacy"]), ([], 0, True))
        self.assertEqual(self.read_flag.call_count, 2)
        self.read_flag.assert_called_with(self.host._automation_element.IsPasswordProperty, True)

    def test_unknown_field_suppresses_glyphs(self):
        keys = [{"vk": 65, "down": True}]
        self.read_flag.side_effect = [object(), RuntimeError("UI Automation unavailable")]
        for state in self.render({"keys": keys}, {"keys": keys}):
            self.assertTrue(state["suppress_glyphs"])
            self.assertEqual(state["keys"], keys)
        self.host._automation_element.FocusedElement = None
        self.assertTrue(self.render({"keys": keys})[0]["suppress_glyphs"])
        self.host._automation_element = None
        self.assertTrue(self.render({"keys": keys})[0]["suppress_glyphs"])

    def test_no_lookup_for_idle_releases_or_disabled_guard(self):
        keys = [{"vk": 65, "down": True}]
        _, _, disabled = self.render({}, {"keys": [{"vk": 65, "down": False}]},
                                     {"keys": keys, "config": {"privacy_guard": False}})
        self.assertEqual(disabled["keys"], keys)
        self.assertFalse(disabled.get("suppress_glyphs"))
        self.read_flag.assert_not_called()
