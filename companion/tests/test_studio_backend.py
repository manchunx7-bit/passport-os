"""Unit and integration tests for AI Passport Studio desktop backend."""

from __future__ import annotations

import hmac
import json
from pathlib import Path
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from unittest import mock

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))

from PIL import Image

import device_client
from device_client import DeviceClient
from mic_monitor import WindowsMicMonitor, filter_active_sessions
from muse_hub import MuseProxyMonitor, _is_usable_lan_ipv4
from portrait_encoder import (
    decode_portrait_to_png,
    encode_pt35_mono,
    encode_pt37_rgb565,
    render_preset_image,
)
from studio_app import LOGO_ICO_PATH, StudioBackend, _save_window_screenshot, build_tray_icon_image, create_http_server
from voice_auth import VoiceSession
from voice_engine import TYPE_EVENT, VoiceEngine, compute_pcm_bars, decode_adpcm_block, resolve_key_spec, upsample_16k_to_48k


class ScreenshotSaveTests(unittest.TestCase):
    def test_native_save_confirms_write_and_preserves_existing_file_on_failure(self) -> None:
        window, device = mock.Mock(), mock.Mock()
        device.capture_wifi_screen.return_value = (b"new image", {})
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "screen.png"
            path.write_bytes(b"original")
            window.create_file_dialog.return_value = None
            self.assertTrue(_save_window_screenshot(device, window)["cancelled"])
            window.create_file_dialog.return_value = (str(path),)
            with mock.patch("studio_app.os.replace", side_effect=PermissionError("fixture")):
                self.assertFalse(_save_window_screenshot(device, window)["ok"])
            self.assertEqual(path.read_bytes(), b"original")
            self.assertEqual(list(path.parent.iterdir()), [path])
            self.assertEqual(_save_window_screenshot(device, window), {"ok": True, "path": str(path)})
            self.assertEqual(path.read_bytes(), b"new image")

    def test_capture_failure_skips_save_dialog(self) -> None:
        window, device = mock.Mock(), mock.Mock()
        device.capture_wifi_screen.return_value = (None, {})
        with mock.patch("studio_app.capture_serial_screenshot", return_value=(None, "未检测到串口设备")):
            result = _save_window_screenshot(device, window)
        self.assertEqual(result, {"ok": False, "error": "未检测到串口设备"})
        window.create_file_dialog.assert_not_called()


class PortraitEncoderTests(unittest.TestCase):
    def test_pt37_and_pt35_exact_sizes_and_headers(self) -> None:
        img = render_preset_image("cat", size=128)
        pt37 = encode_pt37_rgb565(img, zoom_pct=115, pan_x_pct=10, pan_y_pct=-5)
        self.assertEqual(len(pt37), 28160)
        self.assertEqual(pt37[:4], b"PT37")
        self.assertEqual(pt37[4], 0)
        self.assertEqual(pt37[5], 100)
        self.assertEqual(pt37[6:8], b"\x00\x00")

        for style, preset in (("dither", 1), ("flat", 2), ("flat_dither", 3)):
            pt35 = encode_pt35_mono(img, style=style)  # type: ignore[arg-type]
            self.assertEqual(len(pt35), 4976)
            self.assertEqual(pt35[:4], b"PT35")
            self.assertEqual(pt35[4], preset)
            self.assertEqual(pt35[5:8], b"\x00\x00\x00")

        png37 = decode_portrait_to_png(pt37)
        self.assertTrue(png37.startswith(b"\x89PNG"))
        png35 = decode_portrait_to_png(encode_pt35_mono(img, style="dither"))
        self.assertTrue(png35.startswith(b"\x89PNG"))


class DeviceClientTests(unittest.TestCase):
    def test_slow_power_saving_replies_keep_the_device_online(self) -> None:
        # Two lost polls in a row (1.2 s apart, each waiting out its timeout).
        client = DeviceClient()
        client._apply_status("127.0.0.2", {"ok": True, "battery": 80})
        seen = client._last_seen_ts
        self.assertGreater(device_client.STATUS_TIMEOUT_SEC, 1.03)  # listen interval 10
        with mock.patch("device_client.time.monotonic", return_value=seen + 8.0):
            self.assertTrue(client.online() and client.snapshot()["online"])
        with mock.patch("device_client.time.monotonic", return_value=seen + 10.5):
            self.assertFalse(client.online() or client.snapshot()["online"])

    def test_switch_devices_with_equal_revisions_drops_previous_content(self) -> None:
        for authenticated in (False, True):
            with self.subTest(authenticated=authenticated):
                client = DeviceClient()
                first = {"ok": True, "battery": 80, "lists_rev": 1}
                if authenticated:
                    first.update(auth=True, did="first")
                second = dict(first)
                if authenticated:
                    second["did"] = "second"
                client._apply_status("127.0.0.2", first)
                client._lists = {"rev": 1, "active_list": {"id": 1, "title": "First"}}
                client._profile = {"ok": True, "name": "First"}
                client._last_avatar_png = b"first"
                client._last_list_rev = 1
                client._apply_status("127.0.0.2", first)
                self.assertEqual(client.snapshot()["lists"]["active_list"]["title"], "First")
                client._apply_status("127.0.0.2" if authenticated else "127.0.0.3", second)
                self.assertIsNone(client.snapshot()["lists"]["active_list"])
                self.assertEqual(client.snapshot()["profile"], {})
                self.assertIsNone(client.cached_avatar())
                self.assertEqual(client._last_list_rev, -1)

    def test_udp_rpc_and_chunked_avatar_upload(self) -> None:
        received_chunks: dict[int, bytes] = {}
        expected_total = 0

        srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        srv.bind(("127.0.0.1", 0))
        port = srv.getsockname()[1]
        stop_flag = False

        def _loop() -> None:
            nonlocal expected_total
            srv.settimeout(0.1)
            while not stop_flag:
                try:
                    data, peer = srv.recvfrom(2048)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if data[0] == 0xA1:
                    _, flags, seq, total, pay_len = struct.unpack("<BBHIH", data[:10])
                    expected_total = total
                    received_chunks[seq] = data[10 : 10 + pay_len]
                    ack = json.dumps({"ok": True, "avatar_seq": seq, "done": bool(flags & 2)}).encode("utf-8")
                    srv.sendto(ack, peer)
                else:
                    req = json.loads(data.decode("utf-8"))
                    rep = {"id": req["id"], "ok": True, "op": req["op"]}
                    if req["op"] == "status":
                        rep.update({"fw": "0.2.0-rc.62", "battery": 88, "reminders_rev": 1, "lists_rev": 1, "profile_ver": 1, "muse": {"stage": 4, "reply_rev": 1}})
                    srv.sendto(json.dumps(rep).encode("utf-8"), peer)

        t = threading.Thread(target=_loop, daemon=True)
        t.start()
        try:
            client = DeviceClient(port=port)
            st = client.rpc("status", {"epoch": 1700000100}, target_ip="127.0.0.1")
            self.assertTrue(st["ok"])
            self.assertEqual(st["battery"], 88)

            blob = encode_pt37_rgb565(render_preset_image("astro", size=96))
            res = client.upload_avatar(blob)
            self.assertTrue(res["ok"])
            self.assertEqual(expected_total, len(blob))
            reassembled = b"".join(received_chunks[i] for i in sorted(received_chunks))
            self.assertEqual(reassembled, blob)
        finally:
            stop_flag = True
            srv.close()

    def test_wifi_screen_capture_strips(self) -> None:
        srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        srv.bind(("127.0.0.1", 0))
        port = srv.getsockname()[1]
        stop_flag = False

        def _loop() -> None:
            srv.settimeout(0.1)
            while not stop_flag:
                try:
                    data, peer = srv.recvfrom(2048)
                except socket.timeout:
                    continue
                except OSError:
                    break
                req = json.loads(data.decode("utf-8"))
                if req["op"] == "screen_capture":
                    fid = req["frame_id"]
                    # Stream 160 two-row RGB565 strips (bright green)
                    row_bytes = struct.pack("<H", 0x07E0) * 240 * 2
                    for y in range(0, 320, 2):
                        pkt = struct.pack("<BBHB", 0xA2, fid, y, 2) + row_bytes
                        srv.sendto(pkt, peer)
                    ack = json.dumps({"id": req["id"], "ok": True, "frame_id": fid, "packets": 160, "screen_on": True}).encode("utf-8")
                    srv.sendto(ack, peer)

        t = threading.Thread(target=_loop, daemon=True)
        t.start()
        try:
            client = DeviceClient(port=port)
            png, meta = client.capture_wifi_screen(timeout=2.0, target_ip="127.0.0.1")
            self.assertIsNotNone(png)
            assert png is not None
            self.assertTrue(png.startswith(b"\x89PNG"))
            self.assertEqual(meta["packets"], 160)
        finally:
            stop_flag = True
            srv.close()


class MuseHubTests(unittest.TestCase):
    def test_lan_ip_filtering(self) -> None:
        self.assertTrue(_is_usable_lan_ipv4("192.168.5.12"))
        self.assertTrue(_is_usable_lan_ipv4("10.0.0.5"))
        self.assertFalse(_is_usable_lan_ipv4("127.0.0.1"))
        self.assertFalse(_is_usable_lan_ipv4("169.254.10.2"))
        self.assertFalse(_is_usable_lan_ipv4("198.18.0.1"))

    def test_connect_monitor_forwards_local_tunnel(self) -> None:
        echo = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        echo.bind(("127.0.0.1", 0))
        echo.listen(2)
        echo_port = echo.getsockname()[1]

        def _echo_srv() -> None:
            try:
                conn, _ = echo.accept()
                data = conn.recv(64)
                conn.sendall(b"ECHO:" + data)
                conn.close()
            except OSError:
                pass

        threading.Thread(target=_echo_srv, daemon=True).start()
        mon = MuseProxyMonitor(listen_port=0, upstream_port=0)
        mport = mon.start(0)
        allow = mock.patch("muse_hub.MUSE_CONNECT_ALLOWLIST", frozenset({("127.0.0.1", echo_port)}))
        allow.start()
        self.addCleanup(allow.stop)
        try:
            with socket.create_connection(("127.0.0.1", mport), timeout=2.0) as s:
                s.sendall(f"CONNECT 127.0.0.1:{echo_port} HTTP/1.1\r\nHost: 127.0.0.1:{echo_port}\r\n\r\n".encode("ascii"))
                hdr = s.recv(512)
                self.assertIn(b"200 Connection Established", hdr)
                s.sendall(b"hello")
                self.assertEqual(s.recv(64), b"ECHO:hello")
            snap = mon.snapshot()
            self.assertEqual(snap["total_requests"], 1)
            self.assertEqual(snap["bytes_tx"], 5)
            self.assertEqual(snap["bytes_rx"], 10)
        finally:
            mon.stop()
            echo.close()


    def test_connect_monitor_survives_a_slow_reader(self) -> None:
        # More than the socket buffers hold: writes must wait, not drop the tunnel.
        size = 4 * 1024 * 1024
        with socket.create_server(("127.0.0.1", 0)) as upstream:
            target = upstream.getsockname()[1]

            def _send() -> None:
                conn, _ = upstream.accept()
                with conn:
                    conn.sendall(b"x" * size)

            threading.Thread(target=_send, daemon=True).start()
            mon = MuseProxyMonitor(listen_port=0, upstream_port=0)
            port = mon.start(0)
            try:
                with mock.patch("muse_hub.MUSE_CONNECT_ALLOWLIST", frozenset({("127.0.0.1", target)})), \
                        socket.create_connection(("127.0.0.1", port), timeout=5.0) as s:
                    s.sendall(f"CONNECT 127.0.0.1:{target} HTTP/1.1\r\n\r\n".encode("ascii"))
                    got = s.recv(39)
                    self.assertTrue(got.startswith(b"HTTP/1.1 200"), got)
                    time.sleep(0.5)
                    total = 0
                    while chunk := s.recv(65536):
                        self.assertEqual(chunk.strip(b"x"), b"")
                        total += len(chunk)
                    self.assertEqual(total, size)
            finally:
                mon.stop()


class VoiceAndHttpTests(unittest.TestCase):
    def test_studio_uses_virtual_cable_with_legacy_audio_preferences(self) -> None:
        legacy = {"voice_mode": "monitor", "audio_device": "USB speaker", "hotkey_key": "f9"}
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "studio-config.json"
            path.write_text(json.dumps({"voice": legacy}), encoding="utf-8")
            with mock.patch("studio_app._config_path", return_value=path), mock.patch("voice_engine._VirtualCableSink"):
                backend = StudioBackend(start_background=False)
                try:
                    cfg = backend.voice.snapshot()["config"]
                    self.assertEqual((cfg["voice_mode"], cfg["audio_device"]), ("cable", "CABLE Input"))
                    self.assertEqual(cfg["hotkey_key"], "f9")

                    result = backend.save_voice_config({**legacy, "hotkey_mode": "tap"})
                    self.assertTrue(result["ok"])
                    saved = json.loads(path.read_text(encoding="utf-8"))["voice"]
                    self.assertEqual(saved, result["config"])
                    self.assertEqual((saved["voice_mode"], saved["audio_device"]), ("cable", "CABLE Input"))
                    self.assertEqual((saved["hotkey_key"], saved["hotkey_mode"]), ("f9", "tap"))
                finally:
                    backend.stop()

    def test_adpcm_and_rms_bars(self) -> None:
        # 4B header (predictor=1000, index=10) + 800B zero codes -> 1600 samples
        block = struct.pack("<hBB", 1000, 10, 0) + b"\x00" * 800
        pcm = decode_adpcm_block(block)
        self.assertEqual(len(pcm), 1600)
        self.assertEqual(pcm[0], 1000)
        bars, dbfs = compute_pcm_bars(pcm, num_bars=24)
        self.assertEqual(len(bars), 24)
        self.assertGreater(dbfs, -96.0)

    def test_upsample_16k_to_48k_length_and_continuity(self) -> None:
        src = [0, 300, 600, -300]
        up, tail = upsample_16k_to_48k(src, prev_sample=0)
        self.assertEqual(len(up), 12)
        self.assertEqual(up[0:6], [0, 0, 0, 100, 200, 300])
        self.assertEqual(tail, -300)
        big = list(range(1600))
        up_big, _ = upsample_16k_to_48k(big, prev_sample=0)
        self.assertEqual(len(up_big), 4800)

    def test_pc_status_packet_uses_firmware_boolean_keys(self) -> None:
        engine = VoiceEngine()
        engine._config["voice_mode"] = "off"
        pkt = engine._build_pc_status_packet()
        self.assertEqual(pkt[0], TYPE_EVENT)
        body = pkt[1:].decode("utf-8")
        self.assertTrue(body.endswith("\n"))
        payload = json.loads(body)
        self.assertEqual(payload["type"], "pc.status")
        self.assertIs(payload["audioReady"], True)
        self.assertIs(payload["hotkeyReady"], True)
        self.assertNotIn("ready", payload)

        # In cable mode with no opened sink, audioReady must be False
        engine._config["voice_mode"] = "cable"
        engine._sink = None
        payload2 = json.loads(engine._build_pc_status_packet()[1:].decode("utf-8"))
        self.assertIs(payload2["audioReady"], False)
        self.assertIs(payload2["hotkeyReady"], True)

    def test_voice_interrupt_releases_only_owned_shortcut_once(self) -> None:
        for action in ("disable", "shutdown", "timeout", "hotkey_change", "peer_change", "end"):
            with self.subTest(action=action):
                engine = VoiceEngine()
                injector = engine._injector = mock.Mock()
                engine._handle_event(b'{"type":"voice.start","inject":false}')
                for _ in range(2):
                    engine._handle_event(b'{"type":"voice.start","inject":true}')
                if action == "disable":
                    engine.set_enabled(False)
                elif action == "shutdown":
                    engine.stop()
                elif action == "timeout":
                    engine._last_rx_ts = engine._rec_started_ts + 9  # heartbeat only
                    engine._sync_session(engine._last_rx_ts)
                elif action == "hotkey_change":
                    engine.update_config({"hotkey_mode": "tap"})
                elif action == "peer_change":
                    engine._session = mock.Mock()
                    engine._sync_session(engine._rec_started_ts)
                else:
                    engine._handle_event(b'{"type":"voice.end"}')
                self.assertFalse(engine.snapshot()["recording"])
                engine._handle_event(b'{"type":"voice.end"}')
                injector.start.assert_called_once()
                injector.stop.assert_called_once()

    def test_only_authenticated_fresh_events_reach_keyboard(self) -> None:
        session = VoiceSession("192.0.2.1", bytes(32), bytes(8), bytes(16), bytes(16))
        engine = VoiceEngine(voice_session=lambda: session)
        engine._sync_session(1)
        injector = engine._injector = mock.Mock()
        payload = bytes([TYPE_EVENT]) + b'{"type":"key.action","action":"enter"}'
        body = payload + bytes.fromhex("01000000")
        msg = body + hmac.digest(session.key, b"D" + body, "sha256")[:16]
        peer = (session.ip, 49152)  # background mic port
        for packet, source in [(payload, peer), (session.seal(payload), peer),
                               (msg, ("192.0.2.2", 33333)), (msg[:-1], peer)]:
            engine._receive_voice(packet, source)
        injector.click_enter.assert_not_called()
        engine._receive_voice(msg, peer)
        engine._receive_voice(msg, peer)
        injector.click_enter.assert_called_once()
        self.assertIsNone(engine._device_addr)

    def test_voice_event_respects_inject_flag(self) -> None:
        class _DummyInjector:
            def __init__(self) -> None:
                self.starts = 0
                self.stops = 0

            def start(self) -> None:
                self.starts += 1

            def stop(self) -> None:
                self.stops += 1

            def click_enter(self) -> None:
                pass

        engine = VoiceEngine()
        dummy = _DummyInjector()
        engine._injector = dummy  # type: ignore[assignment]
        engine._config["inject_enabled"] = True

        # Background PC-triggered session: inject=false must NOT press PC hotkeys
        engine._handle_event(json.dumps({"type": "voice.start", "inject": False, "source": "bg_mic"}).encode("utf-8"))
        engine._handle_event(json.dumps({"type": "voice.end"}).encode("utf-8"))
        self.assertEqual(dummy.starts, 0)
        self.assertEqual(dummy.stops, 0)

        # Hardware Home PTT session: inject=true must trigger PC hotkey start & stop
        engine._handle_event(json.dumps({"type": "voice.start", "inject": True, "source": "hw_ptt"}).encode("utf-8"))
        engine._handle_event(json.dumps({"type": "voice.end"}).encode("utf-8"))
        self.assertEqual(dummy.starts, 1)
        self.assertEqual(dummy.stops, 1)

    def test_mic_monitor_filter_ignores_system_settings_and_self(self) -> None:
        raw = [
            {"pid": 0, "name": "Idle", "state": 1, "is_system_sounds": False},
            {"pid": 999, "name": "svchost.exe", "state": 1, "is_system_sounds": True},
            {"pid": 1234, "name": "studio.exe", "state": 1, "is_system_sounds": False},
            {"pid": 2222, "name": "SystemSettings.exe", "state": 1, "is_system_sounds": False},
            {"pid": 3333, "name": "WeChat.exe", "state": 0, "is_system_sounds": False},
            {"pid": 4444, "name": "chrome.exe", "state": 1, "is_system_sounds": False},
        ]
        apps, ignored, norm = filter_active_sessions(raw, ignore_system_settings=True, self_pid=1234)
        self.assertEqual(apps, ["chrome.exe"])
        self.assertEqual(ignored, ["SystemSettings.exe"])
        self.assertEqual(len(norm), 2)

        apps2, ignored2, _ = filter_active_sessions(raw, ignore_system_settings=False, self_pid=1234)
        self.assertEqual(apps2, ["SystemSettings.exe", "chrome.exe"])
        self.assertEqual(ignored2, [])

        mon = WindowsMicMonitor(ignore_system_settings=True)
        snap = mon.snapshot()
        self.assertIn("active", snap)
        self.assertIn("apps", snap)

    def test_studio_http_api_routes(self) -> None:
        calls: list[str] = []
        mock_win_ctrl = {"minimize": lambda: calls.append("minimize") or {"ok": True, "maximized": False}}
        backend = StudioBackend(start_background=False)
        srv = create_http_server(backend, port=0, window_ctrl=mock_win_ctrl)
        port = srv.server_address[1]
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/state", timeout=2.0) as resp:
                data = json.loads(resp.read().decode("utf-8"))
            self.assertIn("device", data)
            self.assertIn("voice", data)
            self.assertIn("muse_monitor", data)
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=2.0) as resp:
                html = resp.read().decode("utf-8")
            self.assertIn("AI Passport Studio", html)
            self.assertIn("cropStage", html)
            self.assertIn("/assets/logo.svg", html)
            self.assertIn("/favicon.ico", html)
            self.assertNotIn("museDiagSteps", html)
            markup = html.split("<script", 1)[0]
            self.assertNotIn("`", markup)
            for forbidden in ("方案 B", "方案B", "PT37", "PT35", "heap_ok=1", "像素猫", "极简人像", "宇航员", "panXSlider", "panYSlider"):
                self.assertNotIn(forbidden, html)
            self.assertEqual(backend.push_avatar({}), {"ok": False, "error": "请先上传一张照片"})

            with urllib.request.urlopen(f"http://127.0.0.1:{port}/assets/logo.svg", timeout=2.0) as resp:
                self.assertEqual(resp.status, 200)
                self.assertIn("<svg", resp.read().decode("utf-8"))
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/assets/logo.png", timeout=2.0) as resp:
                self.assertEqual(resp.status, 200)
                self.assertTrue(resp.read().startswith(b"\x89PNG\r\n\x1a\n"))
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/assets/home_band.png", timeout=2.0) as resp:
                self.assertEqual(resp.status, 200)
                band_raw = resp.read()
                self.assertTrue(band_raw.startswith(b"\x89PNG\r\n\x1a\n"))
                import io
                with Image.open(io.BytesIO(band_raw)) as hb:
                    self.assertEqual(hb.size, (240, 80))
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/favicon.ico", timeout=2.0) as resp:
                self.assertEqual(resp.status, 200)
                self.assertTrue(resp.read().startswith(b"\x00\x00\x01\x00"))
            with Image.open(LOGO_ICO_PATH) as ico:
                sizes = set(ico.info.get("sizes") or ())
                self.assertIn((16, 16), sizes)
                self.assertIn((256, 256), sizes)
            tray = build_tray_icon_image(64)
            self.assertEqual(tray.size, (64, 64))
            self.assertEqual(tray.mode, "RGBA")
            req = urllib.request.Request(
                f"http://127.0.0.1:{port}/api/window/action",
                data=json.dumps({"action": "minimize"}).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                wres = json.loads(resp.read().decode("utf-8"))
            self.assertTrue(wres["ok"])
            self.assertEqual(calls, ["minimize"])
        finally:
            srv.shutdown()
            srv.server_close()
            backend.stop()

    def test_common_http_guard_precedes_dispatch(self) -> None:
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend, port=0)
        origin = f"http://127.0.0.1:{server.server_address[1]}"
        threading.Thread(target=server.serve_forever, daemon=True).start()
        cases = [
            ("/api/remote/settings", b'{}', {"Origin": "http://example.invalid"}, 403),
            ("/api/state", None, {"Sec-Fetch-Site": "cross-site"}, 403),
            ("/api/state", None, {"Host": "example.invalid"}, 403),
            ("/api/remote/settings", b'{}', {"Content-Type": "text/plain"}, 415),
            ("/api/remote/settings", b'[]', {}, 400),
            ("/api/remote/settings", b'', {}, 400),
        ]
        try:
            with mock.patch.object(backend.device, "rpc") as dispatch:
                for path, data, headers, code in cases:
                    request = urllib.request.Request(origin + path, data=data, headers={
                        "Content-Type": "application/json", **headers})
                    with self.subTest(path=path, headers=headers), self.assertRaises(urllib.error.HTTPError) as err:
                        urllib.request.urlopen(request, timeout=2)
                    self.assertEqual(err.exception.code, code)
                    err.exception.close()
                dispatch.assert_not_called()
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()

    def test_xiaozhi_conversation_uses_dedicated_rpc_from_local_ui(self) -> None:
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend, port=0)
        origin = f"http://127.0.0.1:{server.server_address[1]}"
        threading.Thread(target=server.serve_forever, daemon=True).start()

        def post(path, **headers):
            request = urllib.request.Request(origin + path, data=b'{}', headers=headers)
            return urllib.request.urlopen(request, timeout=2)

        try:
            with mock.patch.object(backend.device, "rpc", return_value={"ok": True}) as rpc:
                with post("/api/remote/xiaozhi", **{"Origin": origin, "Content-Type": "application/json"}) as resp:
                    self.assertEqual(json.load(resp), {"ok": True})
                rpc.assert_called_once_with("xiaozhi_converse")
                for headers, expected in (
                    ({"Origin": "https://other.invalid", "Content-Type": "application/json"}, 403),
                    ({"Host": "other.invalid", "Content-Type": "application/json"}, 403),
                    ({"Content-Type": "text/plain"}, 415),
                ):
                    with self.assertRaises(urllib.error.HTTPError) as err:
                        post("/api/remote/xiaozhi", **headers)
                    self.assertEqual(err.exception.code, expected)
                rpc.assert_called_once_with("xiaozhi_converse")
                rpc.reset_mock()
                with post("/api/remote/xiaozhi/end", **{"Origin": origin, "Content-Type": "application/json"}) as resp:
                    self.assertTrue(json.load(resp)["ok"])
                rpc.assert_called_once_with("xiaozhi_end")
                with self.assertRaises(urllib.error.HTTPError) as err:
                    post("/api/remote/xiaozhi/end", **{"Origin": "https://other.invalid", "Content-Type": "application/json"})
                self.assertEqual(err.exception.code, 403)
                rpc.assert_called_once_with("xiaozhi_end")
                rpc.return_value = {"ok": False, "error": "unknown_op"}
                with post("/api/remote/xiaozhi", **{"Content-Type": "application/json"}) as resp:
                    self.assertEqual(json.load(resp)["error"], "unknown_op")
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()

    def test_qq_open_and_netease_routes_handle_direct_and_older_firmware(self) -> None:
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend)
        port = server.server_address[1]
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            with mock.patch.object(backend.device, "online", return_value=True), \
                    mock.patch.object(backend.device, "auth_snapshot", return_value={"required": True, "paired": True}), \
                    mock.patch.object(backend.device, "rpc") as rpc:
                rpc.side_effect = [{"ok": True, "fw": "0.2.0", "qq_direct": True}, {"ok": True}]
                req = urllib.request.Request(f"http://127.0.0.1:{port}/api/remote/music/qq/open",
                                             data=b"{}", headers={"Content-Type": "application/json"})
                with urllib.request.urlopen(req, timeout=2) as res:
                    data = json.load(res)
                self.assertTrue(data["ok"])
                self.assertEqual(rpc.call_args_list, [mock.call("status", {}, retries=1),
                                                      mock.call("app_open", {"app": 18}, retries=1)])
                rpc.reset_mock()
                rpc.side_effect = [{"ok": False, "error": "unknown_op"}, {"ok": True}]
                req = urllib.request.Request(f"http://127.0.0.1:{port}/api/remote/music/netease",
                                             data=b"{}", headers={"Content-Type": "application/json"})
                with urllib.request.urlopen(req, timeout=2) as res:
                    self.assertTrue(json.load(res)["ok"])
                self.assertEqual(rpc.call_args_list, [mock.call("music_netease", {}, retries=1),
                                                      mock.call("app_open", {"app": 13}, retries=1)])
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()

    def test_app_switch_sends_explicit_state_to_paired_device(self) -> None:
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend, port=0)
        origin = f"http://127.0.0.1:{server.server_address[1]}"
        threading.Thread(target=server.serve_forever, daemon=True).start()
        def post(body, site=origin):
            req = urllib.request.Request(origin + "/api/remote/app/enabled", data=json.dumps(body).encode(),
                                         headers={"Content-Type": "application/json", "Origin": site})
            return urllib.request.urlopen(req, timeout=2)
        try:
            with mock.patch.object(backend.device, "rpc", return_value={"ok": True, "disabled_apps": 1024}) as rpc:
                for body, site, code in (({"app": 10, "enabled": "false"}, origin, 400),
                                         ({"app": 10, "enabled": False}, "https://other.invalid", 403)):
                    with self.assertRaises(urllib.error.HTTPError) as err:
                        post(body, site)
                    self.assertEqual(err.exception.code, code)
                rpc.assert_not_called()
                with post({"app": 10, "enabled": False}) as resp:
                    self.assertEqual(json.load(resp)["disabled_apps"], 1024)
                rpc.assert_called_once_with("app_set_enabled", {"app": 10, "enabled": False})
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()

    def test_automatic_screen_capture_yields_to_interactive_control(self) -> None:
        device = DeviceClient()
        host = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        host.bind(("127.0.0.1", 0))
        host.settimeout(2)
        device._port = host.getsockname()[1]
        result = []
        def capture():
            result.append(device.capture_wifi_screen(target_ip="127.0.0.1", automatic=True))

        worker = threading.Thread(target=capture)
        try:
            worker.start()
            data, _ = host.recvfrom(4096)
            self.assertTrue(json.loads(data)["automatic"])
            answer = []
            control = threading.Thread(target=lambda: answer.append(device.rpc(
                "xiaozhi_end", target_ip="127.0.0.1", retries=1)))
            control.start()
            data, peer = host.recvfrom(4096)
            op = json.loads(data)
            self.assertEqual(op["op"], "xiaozhi_end")
            host.sendto(json.dumps({"id": op["id"], "ok": True}).encode(), peer)
            control.join(2)
            self.assertTrue(answer[0]["ok"])
            worker.join(2)
            self.assertEqual(result, [(None, {"ok": False, "error": "capture_yielded"})])
        finally:
            host.close()
            worker.join(3)

    def test_voice_save_failure_preserves_current_and_persisted_settings(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "studio-config.json"
            with mock.patch("studio_app._config_path", return_value=path):
                backend = StudioBackend(start_background=False)
                try:
                    self.assertTrue(backend.save_voice_config({"hotkey_key": "f9"})["ok"])
                    with mock.patch("studio_app.os.replace", side_effect=PermissionError("fixture")), \
                         mock.patch("studio_app._log_warning"):
                        result = backend.save_voice_config({"hotkey_key": "f10", "pc_ptt": False})
                    self.assertEqual(result, {"ok": False, "error": "config_write_failed"})
                    for config in (backend.cfg["voice"], backend.voice.snapshot()["config"],
                                   json.loads(path.read_text(encoding="utf-8"))["voice"]):
                        self.assertEqual(config["hotkey_key"], "f9")
                        self.assertTrue(config["pc_ptt"])
                finally:
                    backend.stop()

    def test_muse_pre_connect_ready_and_auto_sync(self) -> None:
        import tempfile
        from unittest.mock import patch

        with tempfile.TemporaryDirectory() as tmp:
            cfg_file = Path(tmp) / "studio-config.json"
            cfg_file.write_text(json.dumps({"muse_auto_push": False}), encoding="utf-8")
            fake_adapters = [{"name": "Wi-Fi", "ip": "192.168.5.10", "broadcast": "192.168.5.255", "priority": 0}]
            with patch("studio_app._config_path", return_value=cfg_file), patch(
                "studio_app.discover_lan_adapters", return_value=fake_adapters
            ):
                backend = StudioBackend(start_background=False)
                try:
                    st = backend.state_payload()
                    mcfg = st["muse_cfg"]
                    mauto = st["muse_auto_sync"]
                    self.assertTrue(mcfg["auto_push"])
                    self.assertEqual(mauto["status"], "ready_waiting_device")
                    if st["adapters"]:
                        self.assertEqual(mcfg["lan_ip"], st["adapters"][0]["ip"])
                        self.assertTrue(mcfg["effective_addr"].startswith(f"{mcfg['lan_ip']}:"))
                    else:
                        self.assertEqual(mcfg["lan_ip"], "")

                    # Mock online device needing proxy sync
                    backend.cfg["lan_ip"] = "192.168.5.10"
                    backend.cfg["monitor_port"] = 17897
                    backend.cfg["muse_use_monitor"] = True
                    backend.cfg["muse_auto_push"] = True
                    rpc_calls: list[tuple[str, dict]] = []

                    def fake_rpc(op: str, params=None, timeout: float = 1.0, retries: int = 1):
                        rpc_calls.append((op, dict(params or {})))
                        return {"ok": True, "proxy_host": params["proxy_host"], "proxy_port": params["proxy_port"]}

                    backend.device.rpc = fake_rpc  # type: ignore[method-assign]
                    backend.device.refresh_all = lambda: None  # type: ignore[method-assign]

                    # Case 1: User is inside Muse app (app == 11) -> waits instead of interrupting
                    backend._maybe_auto_sync_muse({
                        "online": True,
                        "ip": "192.168.5.8",
                        "status": {"app": 11},
                        "muse": {"proxy_host": "", "proxy_port": 0},
                    })
                    self.assertEqual(backend._muse_auto_sync["status"], "muse_active_wait")
                    self.assertEqual(len(rpc_calls), 0)

                    # Case 2: User is on Home (app == 6) -> automatically pushes proxy
                    backend._maybe_auto_sync_muse({
                        "online": True,
                        "ip": "192.168.5.8",
                        "status": {"app": 6},
                        "muse": {"proxy_host": "", "proxy_port": 0},
                    })
                    self.assertEqual(len(rpc_calls), 1)
                    self.assertEqual(rpc_calls[0][0], "muse_proxy_set")
                    self.assertEqual(rpc_calls[0][1]["proxy_host"], "192.168.5.10")
                    self.assertEqual(rpc_calls[0][1]["proxy_port"], 17897)
                    self.assertEqual(backend._muse_auto_sync["status"], "synced")
                    self.assertEqual(backend._muse_auto_sync["synced_target"], "192.168.5.10:17897")

                    # Explicit opt-out persists across reloads
                    backend.save_muse_config({"auto_push": False})
                finally:
                    backend.stop()

                backend2 = StudioBackend(start_background=False)
                try:
                    self.assertFalse(backend2.state_payload()["muse_cfg"]["auto_push"])
                finally:
                    backend2.stop()

    def test_pet_3d_routes_and_action_api(self) -> None:
        import urllib.error

        config_dir = tempfile.TemporaryDirectory()
        self.addCleanup(config_dir.cleanup)
        config_path = mock.patch("studio_app._config_path", return_value=Path(config_dir.name) / "studio.json")
        config_path.start()
        self.addCleanup(config_path.stop)
        backend = StudioBackend(start_background=False)
        srv = create_http_server(backend, port=0)
        port = srv.server_address[1]
        th = threading.Thread(target=srv.serve_forever, daemon=True)
        th.start()
        try:
            for route, needle in (
                ("/pet", b"AI Passport 3D Pet"),
                ("/assets/vendor/three.module.min.js", b"WebGLRenderer"),
                ("/assets/pet/pet_app.js", b"RongrongCat3D"),
                ("/assets/pet/pet_behavior.js", b"PetBehavior"),
                ("/assets/pet/pet_characters.js", b"CHARACTER_META"),
                ("/assets/pet/portraits.webp", b"WEBP"),
                ("/assets/pet/pet_plush.js", b"PlushFurSystem"),
                ("/assets/pet/char_cat.js", b"RongrongCat3D"),
                ("/assets/pet/char_shiba.js", b"ShibaDog3D"),
                ("/assets/pet/char_rabbit.js", b"LopRabbit3D"),
                ("/assets/pet/char_penguin.js", b"AuroraPenguin3D"),
                ("/assets/pet/char_xiaozhi.js", b"XiaozhiBot3D"),
                ("/assets/pet/char_redpanda.js", b"RedPanda3D"),
                ("/assets/pet/char_duck.js", b"CallDuck3D"),
                ("/assets/pet/char_ghost.js", b"JellyGhost3D"),
                ("/assets/pet/pet_props.js", b"Desk3D"),
                ("/assets/pet/pet_audio.js", b"PetAudio"),
            ):
                with urllib.request.urlopen(f"http://127.0.0.1:{port}{route}", timeout=2.0) as resp:
                    self.assertEqual(resp.status, 200)
                    body = resp.read()
                    self.assertIn(needle, body)

            with self.assertRaises(urllib.error.HTTPError) as ctx:
                urllib.request.urlopen(f"http://127.0.0.1:{port}/assets/pet/../studio_app.py", timeout=2.0)
            self.assertEqual(ctx.exception.code, 404)

            req_cfg = urllib.request.Request(
                f"http://127.0.0.1:{port}/api/pet/config",
                data=json.dumps({"character": "shiba", "skin": "black", "pet_name": "旺财"}).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(req_cfg, timeout=2.0) as resp:
                cfg_res = json.loads(resp.read().decode("utf-8"))
            self.assertEqual(cfg_res["config"]["character"], "shiba")
            self.assertEqual(cfg_res["config"]["skins"]["shiba"], "black")
            self.assertEqual(cfg_res["config"]["pet_names"]["shiba"], "旺财")

            req = urllib.request.Request(
                f"http://127.0.0.1:{port}/api/pet/action",
                data=json.dumps({"action": "pet"}).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                res = json.loads(resp.read().decode("utf-8"))
            self.assertTrue(res["ok"])
        finally:
            srv.shutdown()
            srv.server_close()
            backend.stop()

    def test_resolve_key_spec_supports_f13_to_f24(self) -> None:
        expected_scans = [0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x76]
        for idx, scan in enumerate(expected_scans):
            name = f"f{13 + idx}"
            self.assertEqual(resolve_key_spec(name), [(name, 0x7C + idx, scan, False)])

    def test_save_voice_config_validates_hotkey_key(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "studio-config.json"
            with mock.patch("studio_app._config_path", return_value=path), mock.patch("voice_engine._VirtualCableSink"):
                backend = StudioBackend(start_background=False)
                try:
                    ok_res = backend.save_voice_config({"hotkey_key": "f13", "hotkey_mode": "tap"})
                    self.assertTrue(ok_res["ok"])
                    self.assertEqual(ok_res["config"]["hotkey_key"], "f13")

                    bad_res = backend.save_voice_config({"hotkey_key": "invalid-key", "hotkey_mode": "hold"})
                    self.assertEqual(bad_res, {"ok": False, "error": "invalid_hotkey"})
                    saved = json.loads(path.read_text(encoding="utf-8"))["voice"]
                    self.assertEqual(saved["hotkey_key"], "f13")
                    self.assertEqual(saved["hotkey_mode"], "tap")
                    self.assertEqual(backend.voice.snapshot()["config"]["hotkey_key"], "f13")
                finally:
                    backend.stop()

    def test_voice_engine_tap_hotkey_immediate_delayed_recording_and_stop(self) -> None:
        sent: list[tuple[int, int, bool, bool]] = []

        def fake_send(vk: int, scan: int, ext: bool, up: bool) -> None:
            sent.append((vk, scan, ext, up))

        with mock.patch("voice_engine._send_key_vk", side_effect=fake_send):
            engine = VoiceEngine()
            try:
                engine.update_config({"hotkey_key": "f13", "hotkey_mode": "tap"})
                self.assertEqual(engine.tap_hotkey(0.0), {"ok": True, "hotkey_key": "f13", "delay_sec": 0.0})
                self.assertEqual(sent, [(0x7C, 0x64, False, False), (0x7C, 0x64, False, True)])

                sent.clear()
                engine._recording = True
                self.assertEqual(engine.tap_hotkey(0.0), {"ok": False, "error": "recording_active"})
                self.assertEqual(sent, [])
                engine._recording = False

                self.assertEqual(engine.tap_hotkey(0.05), {"ok": True, "hotkey_key": "f13", "delay_sec": 0.05})
                deadline = threading.Event()
                deadline.wait(0.25)
                self.assertEqual(sent, [(0x7C, 0x64, False, False), (0x7C, 0x64, False, True)])

                sent.clear()
                self.assertEqual(engine.tap_hotkey(2.0), {"ok": True, "hotkey_key": "f13", "delay_sec": 2.0})
                engine.stop()
                self.assertIsNone(engine._test_tap_timer)
                self.assertEqual(sent, [])
            finally:
                engine.stop()

    def test_http_voice_hotkey_test_endpoint(self) -> None:
        sent: list[tuple[int, int, bool, bool]] = []
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "studio-config.json"
            with mock.patch("studio_app._config_path", return_value=path), \
                 mock.patch("voice_engine._VirtualCableSink"), \
                 mock.patch("voice_engine._send_key_vk", side_effect=lambda vk, scan, ext, up: sent.append((vk, scan, ext, up))):
                backend = StudioBackend(start_background=False)
                backend.save_voice_config({"hotkey_key": "f13"})
                srv = create_http_server(backend, port=0)
                port = srv.server_address[1]
                th = threading.Thread(target=srv.serve_forever, daemon=True)
                th.start()
                try:
                    req = urllib.request.Request(
                        f"http://127.0.0.1:{port}/api/voice/hotkey-test",
                        data=json.dumps({"delay_sec": 0}).encode("utf-8"),
                        headers={"Content-Type": "application/json"},
                        method="POST",
                    )
                    with urllib.request.urlopen(req, timeout=2.0) as resp:
                        self.assertEqual(resp.status, 200)
                        body = json.loads(resp.read().decode("utf-8"))
                    self.assertEqual(body, {"ok": True, "hotkey_key": "f13", "delay_sec": 0.0})
                    self.assertEqual(sent, [(0x7C, 0x64, False, False), (0x7C, 0x64, False, True)])

                    for bad_payload in ({"delay_sec": "abc"}, {"delay_sec": -1}, {"delay_sec": 11}, {"delay_sec": True}):
                        bad_req = urllib.request.Request(
                            f"http://127.0.0.1:{port}/api/voice/hotkey-test",
                            data=json.dumps(bad_payload).encode("utf-8"),
                            headers={"Content-Type": "application/json"},
                            method="POST",
                        )
                        with self.assertRaises(urllib.error.HTTPError) as ctx:
                            urllib.request.urlopen(bad_req, timeout=2.0)
                        self.assertEqual(ctx.exception.code, 400)
                finally:
                    srv.shutdown()
                    srv.server_close()
                    backend.stop()


if __name__ == "__main__":
    unittest.main()
