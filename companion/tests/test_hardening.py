"""Release hardening: Muse CONNECT allowlist, LAN reply validation, pairing downgrade/forget, config I/O."""

from __future__ import annotations

import json
import os
from pathlib import Path
import socket
import sys
import tempfile
import threading
import unittest
from unittest import mock

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))

import device_client
from device_client import DeviceClient, _parse_reply
from muse_hub import (
    MUSE_CLOUD_HOST,
    MUSE_CLOUD_PORT,
    MuseProxyMonitor,
    is_allowed_connect_target,
    is_private_client_ip,
)
from pairing import PairingStore, derive_pairing
import studio_app

DID = "a1b2c3d4e5f6"


class MuseConnectPolicyTests(unittest.TestCase):
    def test_target_allowlist(self) -> None:
        self.assertTrue(is_allowed_connect_target(MUSE_CLOUD_HOST, MUSE_CLOUD_PORT))
        self.assertTrue(is_allowed_connect_target("HATCH.metaaivm.com.", 443))
        self.assertTrue(is_allowed_connect_target("api.muse.ai", 443))  # account login, before the chat link
        self.assertFalse(is_allowed_connect_target("api.muse.ai", 80))
        self.assertFalse(is_allowed_connect_target(MUSE_CLOUD_HOST, 80))
        self.assertFalse(is_allowed_connect_target(MUSE_CLOUD_HOST, 22))
        self.assertFalse(is_allowed_connect_target("evil.metaaivm.com", 443))
        self.assertFalse(is_allowed_connect_target("hatch.metaaivm.com.evil.net", 443))
        self.assertFalse(is_allowed_connect_target("127.0.0.1", 443))
        self.assertFalse(is_allowed_connect_target("192.168.1.1", 443))
        self.assertFalse(is_allowed_connect_target("", 443))
        self.assertFalse(is_allowed_connect_target(MUSE_CLOUD_HOST, "x"))  # type: ignore[arg-type]

    def test_private_client_ip(self) -> None:
        for ip in ("127.0.0.1", "127.8.9.10", "10.1.2.3", "172.16.0.1", "172.31.255.254",
                   "192.168.31.7", "169.254.3.4", "::1", "::ffff:192.168.1.5"):
            self.assertTrue(is_private_client_ip(ip), ip)
        for ip in ("8.8.8.8", "172.32.0.1", "172.15.255.255", "100.64.0.1", "198.18.0.1",
                   "1.2.3.4", "::ffff:8.8.8.8", "2001:db8::1", "", "not-an-ip"):
            self.assertFalse(is_private_client_ip(ip), ip)

    def test_disallowed_target_gets_403_without_upstream_connect(self) -> None:
        mon = MuseProxyMonitor(listen_port=0, upstream_port=0)
        port = mon.start(0)
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=2.0) as s, \
                    mock.patch("muse_hub.socket.create_connection") as create:
                s.sendall(b"CONNECT 10.0.0.1:22 HTTP/1.1\r\nHost: 10.0.0.1:22\r\n\r\n")
                self.assertIn(b"403", s.recv(256))
                create.assert_not_called()
            self.assertEqual(mon.snapshot()["last_status"], "403")
        finally:
            mon.stop()

    def test_public_client_is_rejected(self) -> None:
        mon = MuseProxyMonitor(listen_port=0, upstream_port=0)
        port = mon.start(0)
        try:
            with mock.patch("muse_hub.is_private_client_ip", return_value=False), \
                    socket.create_connection(("127.0.0.1", port), timeout=2.0) as s, \
                    mock.patch("muse_hub.socket.create_connection") as create:
                s.sendall(f"CONNECT {MUSE_CLOUD_HOST}:443 HTTP/1.1\r\n\r\n".encode("ascii"))
                self.assertIn(b"403", s.recv(256))
                create.assert_not_called()
        finally:
            mon.stop()


class _JunkUdpServer:
    """Answers every datagram with a fixed payload (e.g. valid JSON that is not an object)."""

    def __init__(self, payload: bytes) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.1)
        self.port = self.sock.getsockname()[1]
        self.payload = payload
        self._stop = False
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self) -> None:
        while not self._stop:
            try:
                _, peer = self.sock.recvfrom(4096)
                self.sock.sendto(self.payload, peer)
            except socket.timeout:
                continue
            except OSError:
                break

    def close(self) -> None:
        self._stop = True
        self.sock.close()


def _paired_client(cfg: dict | None = None) -> tuple[DeviceClient, PairingStore]:
    store = PairingStore(cfg if cfg is not None else {})
    store.remember(DID, os.urandom(32))
    c = DeviceClient(port=1, pairing=store)
    with c._lock:
        c._device_ip = "127.0.0.1"
        c._did = DID
        c._auth_required = True
        c._nonce = os.urandom(8)
        c._status = {"battery": 50, "auth": 1}
        c._view_peer = ("paired", DID)
    return c, store


class ReplyValidationTests(unittest.TestCase):
    def test_parse_reply_ignores_non_objects(self) -> None:
        for raw in (b"[]", b"1", b'"x"', b"null", b"{bad", b"\xff\xfe"):
            self.assertIsNone(_parse_reply(raw), raw)
        self.assertEqual(_parse_reply(b'{"ok": true}'), {"ok": True})

    def test_rpc_ignores_non_dict_reply(self) -> None:
        srv = _JunkUdpServer(b"[]")
        try:
            c = DeviceClient(port=srv.port)
            with c._lock:
                c._device_ip = "127.0.0.1"
            self.assertEqual(c.rpc("discover", timeout=0.2, retries=2)["error"], "timeout")
        finally:
            srv.close()

    def test_refresh_all_tolerates_malformed_fields(self) -> None:
        c = DeviceClient(port=1)
        with c._lock:
            c._device_ip = "127.0.0.1"

        def fake_rpc(op, params=None, **_kw):
            if op == "status":
                return {"ok": True, "reminders_rev": "abc", "lists_rev": [1], "profile_ver": None,
                        "muse": [], "voice_salt": 5}
            return {"ok": True, "rev": {"x": 1}, "version": "v", "reply_rev": "", "lists": []}

        with mock.patch.object(c, "rpc", side_effect=fake_rpc):
            c.refresh_all()
            c.refresh_all()
        self.assertEqual(c._last_rem_rev, -1)

    def test_poll_loop_survives_exceptions(self) -> None:
        c = DeviceClient(port=1)
        calls: list[int] = []

        def step() -> None:
            calls.append(1)
            if len(calls) == 1:
                raise AttributeError("'list' object has no attribute 'get'")
            c._running = False

        c._running = True
        with mock.patch.object(c, "_poll_once", side_effect=step), \
                mock.patch.object(device_client.time, "sleep"), \
                mock.patch.object(device_client.sys, "stderr"):
            c._poll_loop()
        self.assertEqual(len(calls), 2)


class DowngradeTests(unittest.TestCase):
    def test_unsigned_reply_without_auth_does_not_downgrade_when_key_held(self) -> None:
        c, _ = _paired_client()
        c._apply_status("127.0.0.1", {"id": 1, "ok": True, "fw": "evil", "battery": 1})
        self.assertTrue(c.auth_snapshot()["required"])
        with c._lock:
            self.assertEqual(c._status.get("battery"), 50)  # forged status not adopted
            self.assertEqual(c._view_peer, ("paired", DID))

    def test_legacy_device_without_key_still_downgrades(self) -> None:
        c = DeviceClient(port=1, pairing=PairingStore({}))
        with c._lock:
            c._did = DID
            c._auth_required = True
        c._apply_status("127.0.0.1", {"id": 1, "ok": True, "fw": "old", "battery": 77})
        with c._lock:
            self.assertFalse(c._auth_required)
            self.assertEqual(c._status.get("battery"), 77)


class LostPairingTests(unittest.TestCase):
    ERR = {"ok": False, "auth": 1, "error": "bad_mac", "did": DID}

    def test_needs_three_consecutive_errors(self) -> None:
        c, store = _paired_client()
        c._absorb_auth_error(dict(self.ERR))
        c._absorb_auth_error(dict(self.ERR, error="unpaired"))
        self.assertIsNotNone(store.key_for(DID))
        c._absorb_auth_error(dict(self.ERR))
        self.assertIsNone(store.key_for(DID))

    def test_success_resets_counter(self) -> None:
        c, store = _paired_client()
        for _ in range(2):
            c._absorb_auth_error(dict(self.ERR))
        c._note_auth_success()
        for _ in range(2):
            c._absorb_auth_error(dict(self.ERR))
        self.assertIsNotNone(store.key_for(DID))

    def test_errors_outside_window_expire(self) -> None:
        c, store = _paired_client()
        with mock.patch.object(device_client.time, "monotonic", return_value=1000.0):
            c._absorb_auth_error(dict(self.ERR))
            c._absorb_auth_error(dict(self.ERR))
        with mock.patch.object(device_client.time, "monotonic", return_value=1061.0):
            c._absorb_auth_error(dict(self.ERR))
        self.assertIsNotNone(store.key_for(DID))

    def test_all_zero_shared_secret_rejected(self) -> None:
        with self.assertRaises(ValueError):
            derive_pairing(bytes(32), "123456", bytes(8), bytes(32), bytes(32))


class ConfigFileTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        self.path = self.dir / "studio-config.json"
        p = mock.patch("studio_app._config_path", return_value=self.path)
        p.start()
        self.addCleanup(p.stop)
        q = mock.patch("studio_app._log_warning")
        self.warn = q.start()
        self.addCleanup(q.stop)

    def test_atomic_save_round_trip_and_no_temp_leftovers(self) -> None:
        cfg = studio_app._load_config()
        cfg["companion_auth"] = {"client_id": "00" * 8, "devices": {DID: "k"}}
        studio_app._save_config(cfg)
        self.assertEqual(json.loads(self.path.read_text(encoding="utf-8"))["companion_auth"]["devices"],
                         {DID: "k"})
        self.assertEqual(studio_app._load_config()["companion_auth"]["devices"], {DID: "k"})
        self.assertEqual([p.name for p in self.dir.iterdir()], ["studio-config.json"])

    def test_concurrent_saves_leave_valid_json(self) -> None:
        def worker(n: int) -> None:
            for i in range(20):
                studio_app._save_config({"lan_ip": f"10.0.{n}.{i}", "pad": "x" * 4000})

        threads = [threading.Thread(target=worker, args=(n,)) for n in range(4)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        self.assertIn("lan_ip", json.loads(self.path.read_text(encoding="utf-8")))
        self.assertEqual([p.name for p in self.dir.iterdir()], ["studio-config.json"])

    def test_replace_failure_keeps_old_file(self) -> None:
        studio_app._save_config({"lan_ip": "10.0.0.1"})
        with mock.patch("studio_app.os.replace", side_effect=OSError("locked")):
            studio_app._save_config({"lan_ip": "10.0.0.2"})
        self.assertEqual(json.loads(self.path.read_text(encoding="utf-8"))["lan_ip"], "10.0.0.1")
        self.assertEqual([p.name for p in self.dir.iterdir()], ["studio-config.json"])
        self.warn.assert_called()

    def test_corrupt_file_is_backed_up_not_overwritten(self) -> None:
        garbage = '{"companion_auth": {"devices": {"a1": "dpapi:...'
        self.path.write_text(garbage, encoding="utf-8")
        cfg = studio_app._load_config()
        self.assertEqual(cfg["upstream_port"], 7897)  # defaults
        self.assertNotIn("companion_auth", cfg)
        backups = [p for p in self.dir.iterdir() if p.name.startswith("studio-config.json.corrupt-")]
        self.assertEqual(len(backups), 1)
        self.assertEqual(backups[0].read_text(encoding="utf-8"), garbage)
        self.warn.assert_called()
        studio_app._save_config(cfg)  # a later save must not clobber the backup
        self.assertEqual(backups[0].read_text(encoding="utf-8"), garbage)
        # A second corruption in the same second gets its own backup name.
        self.path.write_text("[]", encoding="utf-8")
        studio_app._load_config()
        backups = [p for p in self.dir.iterdir() if p.name.startswith("studio-config.json.corrupt-")]
        self.assertEqual(len(backups), 2)


if __name__ == "__main__":
    unittest.main()
