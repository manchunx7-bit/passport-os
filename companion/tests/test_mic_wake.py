from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from studio_app import StudioBackend
from voice_engine import _PcHotkeyWatcher


class MicWakeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        with mock.patch('studio_app._config_path', return_value=Path(temp.name) / 'config.json'):
            self.studio = StudioBackend(start_background=False)
        self.session = object()
        self.status = {'online': True, 'status': {'app': 6, 'bg_mic_ready': True}}
        self.wave = {'enabled': True, 'paired_voice': True, 'linked': True, 'bind_error': '', 'loopback_active': False}
        self.dev = self.studio.device = mock.Mock()
        self.dev.snapshot.return_value = self.status
        self.dev.voice_session.return_value = self.session
        self.dev.rpc.return_value = {'ok': True}
        self.engine = self.studio.voice
        self.engine.snapshot = mock.Mock(return_value=self.wave)
        self.engine.send_external_ptt = mock.Mock(return_value=True)
        self.apps = []
        self.studio.mic_monitor.snapshot = lambda: {'apps': self.apps}

    def test_shortcut_immediately_after_exiting_voice_uses_background_and_releases(self):
        key_down = True
        self.engine._pc_watcher = _PcHotkeyWatcher('right-shift', lambda vk: vk == 0xa1 and key_down)
        self.engine._last_rx_ts = 10
        peer = ('192.0.2.1', 33333)
        self.engine._poll_pc_hotkey(10, peer)
        self.engine._poll_pc_hotkey(10.13, peer)
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'bg_mic')
        self.assertIs(self.dev.rpc.call_args.args[1]['active'], True)
        key_down = False
        self.engine._poll_pc_hotkey(10.2, peer)
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.assertIs(self.dev.rpc.call_args.args[1]['active'], False)
        self.engine.send_external_ptt.assert_not_called()

    def test_manual_stop_in_voice_with_ime_still_capturing(self):
        self.studio.cfg['voice']['auto_virtual_mic'] = True
        self.status['status'] = {'app': 2, 'bg_mic_ready': False}
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.engine.send_external_ptt.assert_called_once_with(True)
        self.apps.append('call.exe')
        state = self.studio.set_manual_bg_mic(False)['state']
        self.assertFalse(state['active'])
        self.assertFalse(state['manual_active'])
        self.status['status'] = {'app': 6, 'bg_mic_ready': True}
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.apps.clear()
        self.studio._last_capture_ts -= 1
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.assertEqual(self.engine.send_external_ptt.call_args_list, [mock.call(True), mock.call(False), mock.call(False)])
        self.dev.rpc.assert_not_called()
        self.apps.append('call.exe')
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'bg_mic')

    def test_input_method_capture_cannot_reopen_hardware_dictation(self):
        self.studio.cfg['voice']['auto_virtual_mic'] = True
        self.apps.append('ime.exe')
        self.wave['ime_mic_settling'] = True
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.wave['ime_mic_settling'] = False
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.dev.rpc.assert_not_called()

    @unittest.skipUnless(sys.platform == 'darwin', 'macOS voice defaults')
    def test_mac_uses_manual_capture_without_windows_wake(self):
        self.apps.append('call.exe')
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.assertTrue(self.studio._sync_pc_mic()['manual_active'])
        self.assertFalse(self.studio.set_manual_bg_mic(False)['state']['active'])

    def test_manual_does_not_survive_disconnection_or_transfer_to_a_different_device(self):
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.dev.voice_session.return_value = object()
        state = self.studio._sync_pc_mic()
        self.assertFalse(state['manual_active'])
        self.assertFalse(state['active'])
        self.assertEqual(self.dev.rpc.call_count, 1)
        self.dev.voice_session.return_value = None
        self.assertFalse(self.studio.set_manual_bg_mic(True)['ok'])
        self.assertEqual(self.dev.rpc.call_count, 1)

    def test_lost_start_reply_accepts_only_confirmed_background_audio_for_this_session(self):
        self.dev.rpc.return_value = {'ok': False, 'error': 'timeout'}
        self.engine._session = self.session
        self.engine._handle_event(b'{"type":"voice.start","source":"bg_mic","inject":false}')
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.assertFalse(self.engine.receiving_background_mic(object()))
        self.engine._handle_event(b'{"type":"voice.end"}')
        self.assertFalse(self.engine.receiving_background_mic(self.session))
        self.engine._handle_event(b'{"type":"voice.start","source":"hw_ptt","inject":false}')
        self.assertFalse(self.engine.receiving_background_mic(self.session))

    def test_unconfirmed_start_timeout_is_released_even_if_manual_start_reported_failure(self):
        self.dev.rpc.return_value = {'ok': False, 'error': 'timeout'}
        self.assertFalse(self.studio.set_manual_bg_mic(True)['ok'])
        self.dev.rpc.return_value = {'ok': True}
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'idle')
        self.assertEqual([c.args[1]['active'] for c in self.dev.rpc.call_args_list], [True, False])

    def test_lost_stop_reply_is_retried_without_restarting_capture(self):
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.dev.rpc.return_value = {'ok': False, 'error': 'timeout'}
        stop = self.studio.set_manual_bg_mic(False)
        self.assertFalse(stop['ok'])
        self.assertEqual(stop['state']['mode'], 'stopping')
        self.dev.rpc.return_value = {'ok': True}
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'idle')
        self.assertEqual([c.args[1]['active'] for c in self.dev.rpc.call_args_list], [True, False, False])

    def test_busy_or_unlinked_does_not_hijack_audio_or_report_recording(self):
        for app, connected, error in ((2, False, 'voice_connecting'), (13, True, 'audio_busy')):
            with self.subTest(app=app):
                self.status['status'] = {'app': app, 'bg_mic_ready': False}
                self.wave['linked'] = connected
                res = self.studio.set_manual_bg_mic(True)
                self.assertEqual(res['error'], error)
                self.assertFalse(res['state']['active'])
                self.assertFalse(res['state']['manual_active'])
                self.assertFalse(self.studio.start_mic_test(5)['ok'])
        self.dev.rpc.assert_not_called()
        self.engine.send_external_ptt.assert_not_called()
        self.wave['linked'] = True
        self.status['status']['app'] = 2
        self.engine.send_external_ptt.return_value = False
        self.assertFalse(self.studio.set_manual_bg_mic(True)['state']['active'])

    def test_test_recording_requests_a_bounded_lease_and_does_not_cancel_manual(self):
        self.engine.start_loopback_check = mock.Mock(return_value={'ok': True})
        for seconds in (0, 11, float('nan'), -1, True, 'x'):
            self.assertFalse(self.studio.start_mic_test(seconds)['ok'])
        self.engine.start_loopback_check.assert_not_called()
        self.assertTrue(self.studio.start_mic_test(5)['ok'])
        self.engine.start_loopback_check.assert_called_once_with(5)
        self.wave['loopback_active'] = True
        self.assertEqual(self.studio._sync_pc_mic()['reason'], 'loopback')
        self.assertTrue(self.studio.set_manual_bg_mic(True)['ok'])
        self.wave['loopback_active'] = False
        self.assertEqual(self.studio._sync_pc_mic()['reason'], 'manual')
        self.assertFalse(self.studio.set_manual_bg_mic(False)['state']['active'])
        self.assertEqual([c.args[1]['active'] for c in self.dev.rpc.call_args_list], [True, False])

    def test_switch_with_key_held_moves_lease_and_release_to_the_correct_transport(self):
        self.studio._on_pc_hotkey_ptt(True)
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'bg_mic')
        self.status['status'] = {'app': 2, 'bg_mic_ready': False}
        self.assertEqual(self.studio._sync_pc_mic()['mode'], 'voice_ptt')
        self.assertEqual([c.args[1]['active'] for c in self.dev.rpc.call_args_list], [True, False])
        self.studio._on_pc_hotkey_ptt(False)
        self.assertFalse(self.studio._sync_pc_mic()['active'])
        self.assertEqual(self.engine.send_external_ptt.call_args_list, [mock.call(True), mock.call(False), mock.call(False)])


if __name__ == '__main__':
    unittest.main()
