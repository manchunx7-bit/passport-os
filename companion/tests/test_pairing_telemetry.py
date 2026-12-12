"""Companion pairing / signed RPC against a simulated auth firmware, plus telemetry and alerts."""

from __future__ import annotations

import hashlib
import hmac
import json
import os
from pathlib import Path
import socket
import struct
import sys
import tempfile
import threading
import unittest

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))

from device_client import DeviceClient
from pairing import (
    HEADER_BYTES,
    PairingStore,
    build_envelope,
    derive_pairing,
    seal_key,
    unseal_key,
    x25519,
    x25519_public,
)
from telemetry import DeviceTelemetry, rssi_quality


class FakeAuthDevice:
    """Python model of main/companion_api.cc + companion_auth.cc (protocol v1)."""

    def __init__(self) -> None:
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.did = "a1b2c3d4e5f6"
        self.nonce = os.urandom(8)
        self.keys: dict[bytes, bytes] = {}
        self.windows: dict[bytes, int] = {}
        self.pending: dict | None = None
        self.shown_code = ""
        self.avatar = bytearray()
        self.plain_ops: list[str] = []
        self.signed_ops: list[str] = []
        self.last_status: dict = {}
        self.battery = 64
        self._stop = False
        self._t = threading.Thread(target=self._loop, daemon=True)
        self._t.start()

    def close(self) -> None:
        self._stop = True
        self.sock.close()

    def reboot(self) -> None:
        self.nonce = os.urandom(8)
        self.windows.clear()

    def _ident(self) -> dict:
        return {"auth": 1, "did": self.did, "dn": self.nonce.hex()}

    def _send(self, peer, obj) -> None:
        self.sock.sendto(json.dumps(obj).encode("utf-8"), peer)

    def _loop(self) -> None:
        self.sock.settimeout(0.1)
        while not self._stop:
            try:
                data, peer = self.sock.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if data[0] == 0xA5:
                self._envelope(data, peer)
            elif data[0] == 0xA1:
                self._send(peer, {"ok": False, "error": "auth_required", **self._ident()})
            else:
                self._plain(json.loads(data.decode("utf-8")), peer)

    def _plain(self, req: dict, peer) -> None:
        op = req.get("op")
        self.plain_ops.append(op)
        rid = req.get("id")
        if op == "discover":
            rep = {"id": rid, "ok": True, "fw": "test", "ip": "127.0.0.1", **self._ident(),
                   "pairing": self.pending is not None}
            if "cid" in req:
                rep["known"] = bytes.fromhex(req["cid"]) in self.keys
            self._send(peer, rep)
        elif op == "pair_begin":
            cid, pc_pub = bytes.fromhex(req["cid"]), bytes.fromhex(req["pub"])
            if self.pending and self.pending["cid"] == cid and self.pending["pc_pub"] == pc_pub:
                p = self.pending
            else:
                priv = os.urandom(32)
                p = {"cid": cid, "pc_pub": pc_pub, "dev_pub": x25519_public(priv),
                     "shared": x25519(priv, pc_pub), "code": f"{int.from_bytes(os.urandom(4), 'little') % 1000000:06d}",
                     "attempts": 0}
                self.pending = p
                self.shown_code = p["code"]
            self._send(peer, {"id": rid, "ok": True, "pub": p["dev_pub"].hex(), "ttl": 60})
        elif op == "pair_finish":
            p = self.pending
            if not p:
                self._send(peer, {"id": rid, "ok": False, "error": "no_pairing"})
                return
            proof, key, confirm = derive_pairing(p["shared"], p["code"], p["cid"], p["pc_pub"], p["dev_pub"])
            if not hmac.compare_digest(proof, bytes.fromhex(req["proof"])):
                p["attempts"] += 1
                left = 3 - p["attempts"]
                if left <= 0:
                    self.pending = None
                self._send(peer, {"id": rid, "ok": False, "error": "bad_code", "left": max(0, left)})
                return
            self.keys[p["cid"]] = key
            self.windows[p["cid"]] = 0
            self.pending = None
            self._send(peer, {"id": rid, "ok": True, "confirm": confirm.hex()})
        else:
            self._send(peer, {"id": rid, "ok": False, "error": "auth_required", **self._ident()})

    def _envelope(self, data: bytes, peer) -> None:
        _, cid, nonce, ctr = struct.unpack("<B8s8sQ", data[:25])
        inner = data[HEADER_BYTES:]
        rid = None
        if inner[:1] == b"{":
            rid = json.loads(inner.decode("utf-8")).get("id")

        def err(code: str, **extra) -> None:
            self._send(peer, {"id": rid, "ok": False, "error": code, **self._ident(), **extra})

        if nonce != self.nonce:
            return err("stale_session")
        key = self.keys.get(cid)
        if key is None:
            return err("unpaired")
        mac = hmac.new(key, b"PPv1-req" + data[:25] + inner, hashlib.sha256).digest()[:16]
        if not hmac.compare_digest(mac, data[25:41]):
            return err("bad_mac")
        if ctr <= self.windows.get(cid, 0):
            return err("replay", floor=self.windows[cid].to_bytes(8, "little").hex())
        self.windows[cid] = ctr
        if inner[0] == 0xA1:
            _, flags, seq, total, pay_len = struct.unpack("<BBHIH", inner[:10])
            self.avatar += inner[10 : 10 + pay_len]
            self.sock.sendto(json.dumps({"ok": True, "avatar_seq": seq, "done": bool(flags & 2)}).encode(), peer)
            return
        req = json.loads(inner.decode("utf-8"))
        self.signed_ops.append(req["op"])
        rep = {"id": rid, "ok": True}
        if req["op"] in ("status", "discover"):
            self.last_status = req
            if "voice_challenge" in req:
                rep["voice_salt"] = "a1" * 16
            rep.update({"fw": "test", "battery": self.battery, "battery_mv": 3900, "rssi": -58,
                        "free_heap": 50000, "reminders_rev": 1, "lists_rev": 1, "profile_ver": 1,
                        "muse": {"stage": 0, "reply_rev": 0}, "known": True, **self._ident()})
        elif req["op"] == "unpair":
            self.keys.pop(cid, None)
        self._send(peer, rep)


def _client(dev: FakeAuthDevice, cfg: dict | None = None) -> DeviceClient:
    store = PairingStore(cfg if cfg is not None else {})
    c = DeviceClient(port=dev.port, pairing=store)
    with c._lock:
        c._device_ip = "127.0.0.1"
    return c


class PairingCryptoTests(unittest.TestCase):
    def test_rfc7748_and_firmware_interop_vectors(self) -> None:
        s = bytes.fromhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4")
        u = bytes.fromhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c")
        self.assertEqual(x25519(s, u).hex(), "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552")
        a = bytes.fromhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a")
        b = bytes.fromhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb")
        shared = x25519(a, x25519_public(b))
        self.assertEqual(shared.hex(), "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")
        # Same expectations as tests/test_companion_auth.cc (firmware side).
        cid = bytes(range(1, 9))
        proof, key, confirm = derive_pairing(shared, "042137", cid, x25519_public(a), x25519_public(b))
        self.assertEqual(proof.hex(), "a820b78ae084933a382de38ebf7ac8924d9578419e3cc6352afeea87297d5de2")
        self.assertEqual(key.hex(), "6f4754ac38c8d03f0ab6b0964f9d64721085a22fa20ba1a830d7a327aa6fa800")
        self.assertEqual(confirm.hex(), "289a198d5313134c6eb6ec4e870c138ba3e87624c1049fcde38ee87d2c82ee07")
        env = build_envelope(key, cid, bytes(range(0x10, 0x18)), 1234567, b'{"id":7,"op":"status"}')
        self.assertEqual(env[:25].hex(), "a50102030405060708101112131415161787d6120000000000")
        self.assertEqual(env[25:41].hex(), "db908d3b363b9ae5d1f641fb1a274fd4")

    def test_key_sealing_round_trip_and_store(self) -> None:
        key = os.urandom(32)
        sealed = seal_key(key)
        if sys.platform == "win32":
            self.assertTrue(sealed.startswith("dpapi:"))
            self.assertNotIn(key.hex(), sealed)
        self.assertEqual(unseal_key(sealed), key)
        self.assertIsNone(unseal_key("dpapi:!!"))
        cfg: dict = {}
        saves: list[int] = []
        store = PairingStore(cfg, save_cb=lambda: saves.append(1))
        self.assertEqual(len(store.client_id), 8)
        store.remember("dev1", key)
        self.assertEqual(PairingStore(cfg).key_for("dev1"), key)  # survives reload from cfg
        self.assertEqual(PairingStore(cfg).client_id, store.client_id)
        store.forget("dev1")
        self.assertIsNone(store.key_for("dev1"))
        self.assertGreaterEqual(len(saves), 3)


class SignedRpcTests(unittest.TestCase):
    def setUp(self) -> None:
        self.dev = FakeAuthDevice()

    def tearDown(self) -> None:
        self.dev.close()

    def _pair(self, c: DeviceClient) -> None:
        self.assertTrue(c.pair_begin()["ok"])
        self.assertTrue(c.pair_finish(self.dev.shown_code)["ok"])

    def test_unpaired_client_is_refused_and_can_pair(self) -> None:
        c = _client(self.dev)
        res = c.rpc("status", {"epoch": 1700000000})
        self.assertEqual(res["error"], "not_paired")
        self.assertTrue(c.auth_snapshot()["required"])
        self.assertFalse(c.paired())
        # Refused locally from now on: no more unsigned control packets on the LAN.
        before = len(self.dev.plain_ops)
        self.assertEqual(c.rpc("bg_mic", {"active": True})["error"], "not_paired")
        self.assertEqual(len(self.dev.plain_ops), before)

        self.assertTrue(c.discover_once(timeout=0.1) or True)  # broadcast may not reach loopback
        c.refresh_all()  # unsigned discover keeps link + learns did/nonce
        snap = c.auth_snapshot()
        self.assertEqual(snap["did"], self.dev.did)
        self.assertFalse(snap["paired"])

        self.assertTrue(c.pair_begin()["ok"])
        bad = c.pair_finish("000000" if self.dev.shown_code != "000000" else "111111")
        self.assertEqual(bad["error"], "bad_code")
        self.assertEqual(bad["left"], 2)
        self.assertEqual(c.pair_finish("12 34")["error"], "bad_format")
        self.assertTrue(c.pair_finish(self.dev.shown_code)["ok"])
        self.assertTrue(c.paired())

        st = c.rpc("status", {"epoch": 1700000000})
        self.assertTrue(st["ok"])
        self.assertEqual(st["battery"], 64)
        self.assertIn("status", self.dev.signed_ops)

    def test_recovers_from_reboot_and_counter_reset(self) -> None:
        c = _client(self.dev)
        c.refresh_all()
        self._pair(c)
        self.dev.reboot()  # new nonce: first signed request is refused as stale
        self.assertTrue(c.rpc("status")["ok"])
        with c._lock:
            c._ctr = 5  # e.g. PC clock went backwards
        self.assertTrue(c.rpc("status")["ok"])  # replay floor resync
        self.assertTrue(c.rpc("settings_set", {"volume": 30})["ok"])

    def test_device_forgetting_pc_drops_local_key(self) -> None:
        cfg: dict = {}
        c = _client(self.dev, cfg)
        c.refresh_all()
        self._pair(c)
        self.dev.keys.clear()  # "restore defaults" on the device
        for _ in range(2):  # unsigned errors: one or two are not enough to drop the key
            self.assertEqual(c.rpc("status")["error"], "not_paired")
            self.assertTrue(c.paired())
        res = c.rpc("status")
        self.assertEqual(res["error"], "not_paired")
        self.assertFalse(c.paired())
        self.assertEqual(cfg["companion_auth"]["devices"], {})

    def test_signed_avatar_upload_and_unpair(self) -> None:
        c = _client(self.dev)
        c.refresh_all()
        self.assertEqual(c.upload_avatar(b"x" * 3000)["error"], "not_paired")
        self._pair(c)
        res = c.upload_avatar(bytes(range(256)) * 10)
        self.assertTrue(res["ok"])
        self.assertEqual(bytes(self.dev.avatar), bytes(range(256)) * 10)
        self.assertTrue(c.unpair()["ok"])
        self.assertFalse(self.dev.keys)
        self.assertFalse(c.paired())

    def test_lost_finish_reply_still_pairs(self) -> None:
        c = _client(self.dev)
        c.refresh_all()
        self.assertTrue(c.pair_begin()["ok"])
        # Device accepts the proof but the reply is lost: simulate by finishing out of band.
        p = self.dev.pending
        _, key, _ = derive_pairing(p["shared"], p["code"], p["cid"], p["pc_pub"], p["dev_pub"])
        self.dev.keys[p["cid"]] = key
        self.dev.pending = None
        self.assertTrue(c.pair_finish(self.dev.shown_code)["ok"])
        self.assertTrue(c.rpc("status")["ok"])

    def test_listener_receives_signed_status(self) -> None:
        c = _client(self.dev)
        got: list[dict] = []
        c.status_listener = got.append
        c.refresh_all()
        self.assertEqual(got, [])  # nothing recorded while unpaired
        self._pair(c)
        c.refresh_all()
        self.assertTrue(got and got[-1]["battery"] == 64)

    def test_idle_radio_keeps_hardware_ptt_session(self) -> None:
        c = _client(self.dev)
        c.refresh_all()
        self._pair(c)
        c.refresh_all()
        initial = c.voice_session()
        self.assertIsNotNone(initial)
        self.assertIs(self.dev.last_status["voice_realtime"], True)
        for realtime in (False, True):
            c.set_voice_realtime(realtime)
            c.refresh_all()
            self.assertIs(self.dev.last_status["voice_realtime"], realtime)
            self.assertIs(c.voice_session(), initial)


class TelemetryTests(unittest.TestCase):
    def test_low_battery_alerts_once_per_crossing_with_hysteresis(self) -> None:
        notes: list[tuple[str, str]] = []
        tel = DeviceTelemetry(notifier=lambda t, m: notes.append((t, m)))
        t0 = 1_800_000_000.0
        for i, bat in enumerate([30, 25, 21, 20, 20, 19, 15, 12, 10, 9]):
            tel.record({"battery": bat, "rssi": -60}, now=t0 + i * 120)
        self.assertEqual(len(notes), 2)
        self.assertIn("20%", notes[0][1])
        self.assertIn("严重", notes[1][0])
        # Small bounce does not re-alert; recharge past threshold + 5 re-arms.
        tel.record({"battery": 11, "rssi": -60}, now=t0 + 3000)
        tel.record({"battery": 9, "rssi": -60}, now=t0 + 3100)
        self.assertEqual(len(notes), 2)
        for i, bat in enumerate([40, 60, 80]):
            tel.record({"battery": bat}, now=t0 + 4000 + i * 600)
        for i, bat in enumerate([30, 20]):
            tel.record({"battery": bat}, now=t0 + 9000 + i * 600)
        self.assertEqual(len(notes), 3)
        self.assertEqual(len(tel.summary(now=t0 + 9600)["alerts"]), 3)

    def test_disabled_alerts_and_invalid_readings(self) -> None:
        notes: list = []
        tel = DeviceTelemetry(notifier=lambda t, m: notes.append(t), config={"low_battery_alert": False})
        tel.record({"battery": -1, "rssi": 0}, now=1_800_000_000.0)
        tel.record({"battery": 5}, now=1_800_000_100.0)
        self.assertEqual(notes, [])
        cfg = tel.update_config({"low_battery_alert": True, "thresholds": [15, "x", 80, 15]})
        self.assertEqual(cfg["thresholds"], [15])
        self.assertIsNone(tel.summary(now=1_800_000_100.0)["rssi"])

    def test_charging_rearms_without_repeat_alerts(self) -> None:
        notes: list = []
        tel = DeviceTelemetry(notifier=lambda t, m: notes.append(t))
        t0 = 1_800_000_000.0
        tel.record({"battery": 15}, now=t0)
        self.assertEqual(len(notes), 1)
        # Plugged in: rising readings never alert and re-arm once above the threshold.
        for i, bat in enumerate([17, 19, 21, 23]):
            tel.record({"battery": bat}, now=t0 + 120 * (i + 1))
        self.assertTrue(tel.summary(now=t0 + 480)["charging"])
        self.assertIsNone(tel.summary(now=t0 + 480)["drain_pct_per_h"])
        self.assertEqual(len(notes), 1)
        # Unplugged and draining again: crossing 20% alerts once more.
        for i, bat in enumerate([23, 22, 21, 20, 20]):
            tel.record({"battery": bat}, now=t0 + 2400 + 600 * i)
        self.assertEqual(len(notes), 2)

    def test_drain_rate_eta_history_and_persistence(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "telemetry.jsonl"
            tel = DeviceTelemetry(path=path)
            t0 = 1_800_000_000.0
            # 10%/h discharge for 2 h, one poll per minute, signal slowly degrading.
            for m in range(121):
                tel.record({"battery": round(90 - m / 6), "rssi": -55 - m // 10, "free_heap": 60000 - m,
                            "did": "dev"}, now=t0 + m * 60)
            s = tel.summary(now=t0 + 120 * 60)
            self.assertFalse(s["charging"])
            self.assertAlmostEqual(s["drain_pct_per_h"], 10.0, delta=1.0)
            self.assertAlmostEqual(s["eta_hours"], 7.0, delta=1.0)
            self.assertEqual(s["rssi"], -67)
            self.assertEqual(s["rssi_quality"], "good")
            h = tel.history(hours=2, max_points=60, now=t0 + 120 * 60)
            self.assertLessEqual(len(h["t"]), 61)
            self.assertEqual(h["step_sec"], 120)
            self.assertEqual(h["battery"][-1], 70)
            self.assertLess(h["rssi"][-1], h["rssi"][0])
            tel.flush()

            reloaded = DeviceTelemetry(path=path)
            h2 = reloaded.history(hours=3, now=t0 + 121 * 60)
            self.assertEqual(h2["battery"][-1], 70)
            self.assertEqual(len(h2["t"]), 121)  # every minute bucket survived the restart
            week = reloaded.history(hours=24 * 7, now=t0 + 121 * 60)
            self.assertLessEqual(len(week["t"]), 361)

    def test_weak_signal_flag_needs_sustained_low_rssi(self) -> None:
        tel = DeviceTelemetry()
        t0 = 1_800_000_000.0
        tel.record({"rssi": -82}, now=t0)
        tel.record({"rssi": -83}, now=t0 + 60)
        self.assertFalse(tel.summary(now=t0 + 60)["weak_signal"])
        tel.record({"rssi": -84}, now=t0 + 130)
        s = tel.summary(now=t0 + 130)
        self.assertTrue(s["weak_signal"])
        self.assertEqual(s["alerts"][-1]["kind"], "weak_signal")
        tel.record({"rssi": -60}, now=t0 + 200)
        self.assertFalse(tel.summary(now=t0 + 200)["weak_signal"])
        self.assertEqual(rssi_quality(-50), "excellent")
        self.assertEqual(rssi_quality(None), "unknown")


if __name__ == "__main__":
    unittest.main()
