import hashlib
import json
from pathlib import Path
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

from studio_app import StudioBackend, create_http_server

from firmware_flasher import (
    APP_MAX_SIZE,
    APP_OFFSET,
    CARDID_OFFSET,
    CARDID_SIZE,
    ESP_APP_DESC_MAGIC,
    ESP_IMAGE_MAGIC,
    FLASH_SIZE,
    PARTITION_ENTRY,
    PARTITION_TABLE_OFFSET,
    PARTITION_TABLE_SIZE,
    STORAGE_OFFSET,
    STORAGE_SIZE,
    FirmwareFlasher,
    inspect_firmware_image,
    resolve_esptool_command,
)


def _make_app_desc(version: str = "0.2.0-rc.71", project: str = "passport-os") -> bytes:
    buf = bytearray(0xB0)
    struct.pack_into("<I", buf, 0x0, ESP_APP_DESC_MAGIC)
    v = version.encode("ascii")[:31]
    p = project.encode("ascii")[:31]
    buf[0x10 : 0x10 + len(v)] = v
    buf[0x30 : 0x30 + len(p)] = p
    buf[0x50 : 0x58] = b"22:00:00"
    buf[0x60 : 0x6B] = b"Dec 12 2026"
    buf[0x70 : 0x76] = b"v5.5.3"
    return bytes(buf)


def _make_app_image(version: str = "0.2.0-rc.71", size: int = 0x4000) -> bytes:
    data = bytearray(b"\xAA" * size)
    data[0] = ESP_IMAGE_MAGIC
    desc = _make_app_desc(version)
    data[0x20 : 0x20 + len(desc)] = desc
    return bytes(data)


def _make_partition_table(bad_md5: bool = False, wrong_factory: bool = False) -> bytes:
    rows = [
        (1, 2, 0x9000, 0x6000, b"nvs"),
        (1, 1, 0xF000, 0x1000, b"phy_init"),
        (0, 0, APP_OFFSET, APP_MAX_SIZE - (0x1000 if wrong_factory else 0), b"factory"),
        (1, 2, CARDID_OFFSET, CARDID_SIZE, b"cardid"),
        (1, 0x82, STORAGE_OFFSET, STORAGE_SIZE, b"storage"),
    ]
    raw = bytearray(b"\xFF" * PARTITION_TABLE_SIZE)
    cursor = 0
    for kind, subtype, offset, size, label in rows:
        PARTITION_ENTRY.pack_into(raw, cursor, 0x50AA, kind, subtype, offset, size, label, 0)
        cursor += PARTITION_ENTRY.size
    md5_digest = hashlib.md5(raw[:cursor]).digest()
    if bad_md5:
        md5_digest = bytes([md5_digest[0] ^ 0xFF]) + md5_digest[1:]
    raw[cursor : cursor + 2] = b"\xEB\xEB"
    raw[cursor + 16 : cursor + 32] = md5_digest
    return bytes(raw)


def _make_full_image(version: str = "0.2.0-rc.71", bad_md5: bool = False, wrong_factory: bool = False) -> bytes:
    app = _make_app_image(version, size=0x4000)
    buf = bytearray(b"\xFF" * (APP_OFFSET + len(app)))
    buf[0] = ESP_IMAGE_MAGIC
    buf[PARTITION_TABLE_OFFSET : PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE] = _make_partition_table(
        bad_md5=bad_md5, wrong_factory=wrong_factory
    )
    buf[APP_OFFSET : APP_OFFSET + len(app)] = app
    return bytes(buf)


class _FakePopen:
    def __init__(self, output_lines: list[str], returncode: int = 0, side_effect=None) -> None:
        self._text = "".join(output_lines)
        self._pos = 0
        self.returncode = None
        self._final_rc = returncode
        self._side_effect = side_effect
        self._ran_effect = False
        self.stdout = self

    def read(self, n: int = 1) -> str:
        if not self._ran_effect:
            self._ran_effect = True
            if self._side_effect:
                self._side_effect()
        if self._pos >= len(self._text):
            return ""
        chunk = self._text[self._pos : self._pos + n]
        self._pos += len(chunk)
        return chunk

    def poll(self):
        if self._pos >= len(self._text):
            self.returncode = self._final_rc
        return self.returncode

    def wait(self, timeout=None) -> int:
        self.returncode = self._final_rc
        return self._final_rc

    def terminate(self) -> None:
        self._final_rc = -15

    def kill(self) -> None:
        self._final_rc = -9


class FirmwareImageInspectionTests(unittest.TestCase):
    def test_inspect_valid_app_and_full_images(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_path = Path(tmp) / "passport-os.bin"
            full_path = Path(tmp) / "FoloToy-AI-Passport-full.bin"
            app_bytes = _make_app_image("0.2.0")
            full_bytes = _make_full_image("0.2.0")
            app_path.write_bytes(app_bytes)
            full_path.write_bytes(full_bytes)

            app_info = inspect_firmware_image(app_path)
            self.assertEqual(app_info["kind"], "app")
            self.assertEqual(app_info["target_offset"], "0x10000")
            self.assertEqual(app_info["version"], "0.2.0")
            self.assertEqual(app_info["sha256"], hashlib.sha256(app_bytes).hexdigest())

            full_info = inspect_firmware_image(full_path)
            self.assertEqual(full_info["kind"], "full")
            self.assertEqual(full_info["target_offset"], "0x0")
            self.assertEqual(full_info["version"], "0.2.0")
            self.assertEqual(full_info["sha256"], hashlib.sha256(full_bytes).hexdigest())

    def test_inspect_rejects_bad_md5_wrong_layout_and_non_esp(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            bad_magic = Path(tmp) / "junk.bin"
            bad_magic.write_bytes(b"\x00" * 0x3000)
            with self.assertRaises(ValueError):
                inspect_firmware_image(bad_magic)

            bad_md5 = Path(tmp) / "bad-md5.bin"
            bad_md5.write_bytes(_make_full_image(bad_md5=True))
            with self.assertRaises(ValueError):
                inspect_firmware_image(bad_md5)

            bad_layout = Path(tmp) / "bad-layout.bin"
            bad_layout.write_bytes(_make_full_image(wrong_factory=True))
            with self.assertRaises(ValueError):
                inspect_firmware_image(bad_layout)


class FirmwareFlasherFlowTests(unittest.TestCase):
    def _wait_done(self, flasher: FirmwareFlasher, timeout: float = 4.0) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            snap = flasher.snapshot()
            if not snap["running"] and snap["state"] != "idle":
                return snap
            time.sleep(0.02)
        self.fail("flasher did not finish in time")

    def test_app_upgrade_backs_up_writes_0x10000_and_verifies_sha256(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_bytes = _make_app_image("0.2.0-rc.71")
            app_path = Path(tmp) / "passport-os.bin"
            app_path.write_bytes(app_bytes)
            backup_dir = Path(tmp) / "backups"
            commands: list[list[str]] = []

            def fake_popen(cmd, **kwargs):
                commands.append(list(cmd))
                if "read-flash" in cmd:
                    addr = cmd[cmd.index("read-flash") + 1]
                    out_file = Path(cmd[-1])
                    if addr == "0x0":
                        return _FakePopen(
                            ["Reading 8388608 bytes...\r(50 %)\n(100 %)\n"],
                            side_effect=lambda: out_file.write_bytes(b"\xAA" * FLASH_SIZE),
                        )
                    return _FakePopen(
                        ["Reading...\n(100 %)\n"],
                        side_effect=lambda: out_file.write_bytes(app_bytes),
                    )
                if "write-flash" in cmd:
                    return _FakePopen(["Writing...\r(40 %)\r(100 %)\n"])
                raise AssertionError(f"unexpected command: {cmd}")

            flasher = FirmwareFlasher(command_resolver=lambda: ["esptool"])
            with mock.patch("firmware_flasher.subprocess.run", return_value=mock.Mock(stdout="esptool v5.4.0\n", stderr="")), \
                    mock.patch("firmware_flasher.subprocess.Popen", side_effect=fake_popen):
                res = flasher.start_app_upgrade("COM3", app_path, backup_dir=backup_dir, skip_backup=False)
                self.assertTrue(res["ok"])
                snap = self._wait_done(flasher)

            self.assertEqual(snap["state"], "done")
            self.assertEqual(snap["percent"], 100)
            self.assertEqual(snap["verified_sha256"], hashlib.sha256(app_bytes).hexdigest())
            self.assertTrue(Path(snap["backup_path"]).is_file())
            self.assertEqual(len(commands), 3)
            self.assertIn("read-flash", commands[0])
            self.assertEqual(commands[0][-3:-1], ["0x0", hex(FLASH_SIZE)])
            self.assertIn("write-flash", commands[1])
            self.assertIn("0x10000", commands[1])
            self.assertIn("read-flash", commands[2])
            self.assertIn("0x10000", commands[2])

    def test_guards_prevent_app_on_0x0_and_full_on_0x10000_and_sha_mismatch(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_path = Path(tmp) / "passport-os.bin"
            full_path = Path(tmp) / "full.bin"
            app_bytes = _make_app_image("0.2.0")
            app_path.write_bytes(app_bytes)
            full_path.write_bytes(_make_full_image("0.2.0"))

            flasher = FirmwareFlasher(command_resolver=lambda: ["esptool"])
            # Refuses full image in app upgrade path
            wrong_upgrade = flasher.start_app_upgrade("COM3", full_path, skip_backup=True)
            self.assertFalse(wrong_upgrade["ok"])
            self.assertEqual(wrong_upgrade["error"], "wrong_image_kind")

            # Refuses full flash without FULL confirmation
            no_confirm = flasher.start_full_flash("COM3", full_path, confirm_text="yes", skip_backup=True)
            self.assertFalse(no_confirm["ok"])
            self.assertEqual(no_confirm["error"], "confirm_required")

            # Hard-refuses app image on 0x0 even with FULL confirmation
            app_on_zero = flasher.start_full_flash("COM3", app_path, confirm_text="FULL", skip_backup=True)
            self.assertFalse(app_on_zero["ok"])
            self.assertEqual(app_on_zero["error"], "app_on_zero_forbidden")

            # Readback SHA256 mismatch is caught as an error
            def fake_popen_mismatch(cmd, **kwargs):
                if "write-flash" in cmd:
                    return _FakePopen(["(100 %)\n"])
                out_file = Path(cmd[-1])
                corrupted = bytearray(app_bytes)
                corrupted[123] ^= 0xFF
                return _FakePopen(["(100 %)\n"], side_effect=lambda: out_file.write_bytes(bytes(corrupted)))

            with mock.patch("firmware_flasher.subprocess.run", return_value=mock.Mock(stdout="esptool v5.4.0\n", stderr="")), \
                    mock.patch("firmware_flasher.subprocess.Popen", side_effect=fake_popen_mismatch):
                res = flasher.start_app_upgrade("COM3", app_path, skip_backup=True)
                self.assertTrue(res["ok"])
                snap = self._wait_done(flasher)
            self.assertEqual(snap["state"], "error")
            self.assertIn("SHA256", snap["message"])

    def test_frozen_esptool_command_uses_self_flag(self) -> None:
        with mock.patch.object(sys, "frozen", True, create=True):
            self.assertEqual(resolve_esptool_command(), [sys.executable, "--esptool"])

    def test_busy_rejection_and_cancel_stops_running_process(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_path = Path(tmp) / "passport-os.bin"
            app_path.write_bytes(_make_app_image("0.2.0-rc.71"))
            started = threading.Event()
            release = threading.Event()

            class _SlowPopen(_FakePopen):
                def read(self, n: int = 1) -> str:
                    started.set()
                    release.wait(2.0)
                    return super().read(n)

                def terminate(self) -> None:
                    super().terminate()
                    release.set()

            flasher = FirmwareFlasher(command_resolver=lambda: ["esptool"])
            with mock.patch("firmware_flasher.subprocess.run", return_value=mock.Mock(stdout="esptool v5.4.0\n", stderr="")), \
                    mock.patch("firmware_flasher.subprocess.Popen", return_value=_SlowPopen(["(10 %)\n"])):
                first = flasher.start_backup("COM3")
                self.assertTrue(first["ok"])
                self.assertTrue(started.wait(2.0))
                second = flasher.start_app_upgrade("COM3", app_path, skip_backup=True)
                self.assertFalse(second["ok"])
                self.assertEqual(second["error"], "busy")
                cancel_res = flasher.cancel()
                self.assertTrue(cancel_res["ok"])
                snap = self._wait_done(flasher)
            self.assertEqual(snap["state"], "cancelled")

    def test_cancel_is_refused_while_writing(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            app_path = Path(tmp) / "passport-os.bin"
            app_path.write_bytes(_make_app_image("0.2.0-rc.71"))
            started = threading.Event()
            release = threading.Event()

            class _SlowPopen(_FakePopen):
                def read(self, n: int = 1) -> str:
                    started.set()
                    release.wait(2.0)
                    return super().read(n)

            flasher = FirmwareFlasher(command_resolver=lambda: ["esptool"])
            with mock.patch("firmware_flasher.subprocess.run", return_value=mock.Mock(stdout="esptool v5.4.0\n", stderr="")), \
                    mock.patch("firmware_flasher.subprocess.Popen", return_value=_SlowPopen(["(10 %)\n"])):
                self.assertTrue(flasher.start_app_upgrade("COM3", app_path, skip_backup=True)["ok"])
                self.assertTrue(started.wait(2.0))
                self.assertEqual(flasher.snapshot()["phase"], "write")
                refused = flasher.cancel()
                self.assertFalse(refused["ok"])
                self.assertEqual(refused["error"], "writing")
                release.set()
                snap = self._wait_done(flasher)
            self.assertNotEqual(snap["state"], "cancelled")


class StudioFirmwareHttpTests(unittest.TestCase):
    def test_firmware_http_routes_and_origin_guard(self) -> None:
        backend = StudioBackend(start_background=False)
        server = create_http_server(backend, port=0)
        port = server.server_address[1]
        origin = f"http://127.0.0.1:{port}"
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as tmp:
                app_path = Path(tmp) / "passport-os.bin"
                app_path.write_bytes(_make_app_image("0.2.0"))

                with mock.patch("studio_app.list_serial_ports", return_value=[{"device": "COM3", "is_espressif": True}]):
                    with urllib.request.urlopen(f"{origin}/api/firmware/ports", timeout=2) as resp:
                        ports = json.load(resp)
                    self.assertTrue(ports["ok"])
                    self.assertEqual(ports["ports"][0]["device"], "COM3")

                with urllib.request.urlopen(f"{origin}/api/firmware/status", timeout=2) as resp:
                    status = json.load(resp)
                self.assertTrue(status["ok"])
                self.assertEqual(status["state"], "idle")

                def post(path: str, payload: dict, site: str = origin):
                    req = urllib.request.Request(
                        origin + path,
                        data=json.dumps(payload).encode("utf-8"),
                        headers={"Content-Type": "application/json", "Origin": site},
                    )
                    return urllib.request.urlopen(req, timeout=2)

                with post("/api/firmware/inspect", {"path": str(app_path)}) as resp:
                    info = json.load(resp)
                self.assertTrue(info["ok"])
                self.assertEqual(info["kind"], "app")
                self.assertEqual(info["version"], "0.2.0")

                with post("/api/firmware/full-flash", {"port": "COM3", "path": str(app_path), "confirm_text": "FULL"}) as resp:
                    blocked = json.load(resp)
                self.assertFalse(blocked["ok"])
                self.assertEqual(blocked["error"], "app_on_zero_forbidden")

                with self.assertRaises(urllib.error.HTTPError) as err:
                    post("/api/firmware/upgrade", {"port": "COM3", "path": str(app_path)}, site="https://other.invalid")
                self.assertEqual(err.exception.code, 403)
        finally:
            server.shutdown()
            server.server_close()
            backend.stop()


if __name__ == "__main__":
    unittest.main()
