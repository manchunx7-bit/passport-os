import hashlib
import io
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest import mock

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from firmware_flasher import FLASH_SIZE, FirmwareFlasher  # noqa: E402
from firmware_update import download_app_image, is_newer, latest_release, version_key  # noqa: E402
from studio_app import firmware_latest_payload  # noqa: E402
from test_firmware_flasher import _FakePopen, _make_app_image  # noqa: E402


def _asset(name: str, data: bytes = b"", digest: bool = True) -> dict:
    a = {"name": name, "size": len(data),
         "browser_download_url": f"https://github.com/me/passport-os/releases/download/x/{name}"}
    if digest:
        a["digest"] = "sha256:" + hashlib.sha256(data).hexdigest()
    return a


def _release(tag: str, assets: list, draft: bool = False, prerelease: bool = True) -> dict:
    return {"tag_name": tag, "name": tag, "draft": draft, "prerelease": prerelease, "assets": assets,
            "body": "notes " + tag, "html_url": f"https://github.com/me/passport-os/releases/tag/{tag}",
            "published_at": "2026-12-14T00:00:00Z"}


class _Resp(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


class VersionTests(unittest.TestCase):
    def test_ordering(self) -> None:
        order = ["0.1.0", "0.2.0-rc.9", "0.2.0-rc.73", "0.2.0-rc.74", "0.2.0", "0.2.1", "1.0.0-rc.1"]
        keys = [version_key(v) for v in order]
        self.assertEqual(keys, sorted(keys))
        self.assertTrue(is_newer("0.2.0-rc.74", "0.2.0-rc.73"))
        self.assertFalse(is_newer("0.2.0-rc.73", "0.2.0-rc.73"))
        self.assertIsNone(is_newer("0.2.0-rc.74", ""))
        self.assertIsNone(version_key("0.2.0-beta"))


class LatestReleaseTests(unittest.TestCase):
    def test_picks_newest_app_image_across_releases(self) -> None:
        old = b"old-app"
        new = b"new-app"
        releases = [
            _release("v0.2.0-rc.75-draft", [_asset("FoloToy-AI-Passport-v0.2.0-rc.75-app.bin", b"x")], draft=True),
            _release("v0.2.0-rc.73", [_asset("FoloToy-AI-Passport-v0.2.0-rc.73-app.bin", old)]),
            _release("v0.2.0-rc.74", [_asset("FoloToy-AI-Passport-v0.2.0-rc.74-full.bin", b"full"),
                                      _asset("FoloToy-AI-Passport-v0.2.0-rc.74-app.bin", new)]),
            _release("v0.1.0", [_asset("FoloToy-AI-Passport-full.bin", b"full")], prerelease=False),
        ]
        info = latest_release("me/passport-os", fetch_json=lambda url: releases, fetch_text=lambda url: "")
        self.assertEqual(info["version"], "0.2.0-rc.74")
        self.assertEqual(info["asset_name"], "FoloToy-AI-Passport-v0.2.0-rc.74-app.bin")
        self.assertEqual(info["sha256"], hashlib.sha256(new).hexdigest())
        self.assertEqual(info["size"], len(new))
        self.assertTrue(info["url"].endswith("v0.2.0-rc.74"))

    def test_sha256_from_checksum_file_and_missing(self) -> None:
        data = b"app"
        name = "FoloToy-AI-Passport-v0.2.0-rc.74-app.bin"
        sums = f"{hashlib.sha256(data).hexdigest()}  {name}\n{'0' * 64}  other.bin\n"
        releases = [_release("v0.2.0-rc.74", [_asset(name, data, digest=False), _asset("SHA256.txt", digest=False)])]
        info = latest_release("me/x", fetch_json=lambda url: releases, fetch_text=lambda url: sums)
        self.assertEqual(info["sha256"], hashlib.sha256(data).hexdigest())
        info = latest_release("me/x", fetch_json=lambda url: [_release("v1", [_asset(name, data, digest=False)])],
                              fetch_text=lambda url: "")
        self.assertIsNone(info["sha256"])

    def test_no_app_image(self) -> None:
        releases = [_release("v0.1.0", [_asset("FoloToy-AI-Passport-full.bin", b"f")])]
        self.assertIsNone(latest_release("me/x", fetch_json=lambda url: releases, fetch_text=lambda url: ""))


class DownloadTests(unittest.TestCase):
    def _info(self, data: bytes, **over) -> dict:
        info = {"version": "0.2.0-rc.74", "asset_name": "FoloToy-AI-Passport-v0.2.0-rc.74-app.bin",
                "download_url": "https://github.com/me/passport-os/releases/download/v/x.bin",
                "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
        info.update(over)
        return info

    def test_download_verifies_and_reports_progress(self) -> None:
        data = b"\x01" * 200_000
        seen = []
        with tempfile.TemporaryDirectory() as tmp:
            path = download_app_image(self._info(data), Path(tmp), progress=lambda d, t: seen.append((d, t)),
                                      opener=lambda url: _Resp(data))
            self.assertEqual(path.read_bytes(), data)
            self.assertEqual(seen[-1], (len(data), len(data)))
            self.assertEqual(sorted(p.name for p in Path(tmp).iterdir()), [path.name])

    def test_rejections_leave_no_files(self) -> None:
        data = b"\x02" * 1000
        cases = [
            (self._info(data, sha256="0" * 64), data, ValueError),                     # wrong hash
            (self._info(data), data + b"extra", ValueError),                          # longer than declared
            (self._info(data), data[:10], ValueError),                                # truncated
            (self._info(data, sha256=None), data, ValueError),                         # no hash published
            (self._info(data, download_url="https://evil.invalid/x.bin"), data, ValueError),
            (self._info(data, asset_name="other.bin"), data, ValueError),
        ]
        for info, body, err in cases:
            with tempfile.TemporaryDirectory() as tmp, self.subTest(info=info):
                with self.assertRaises(err):
                    download_app_image(info, Path(tmp), opener=lambda url, b=body: _Resp(b))
                self.assertEqual(list(Path(tmp).iterdir()), [])
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(InterruptedError):
                download_app_image(self._info(data), Path(tmp), cancelled=lambda: True, opener=lambda url: _Resp(data))
            self.assertEqual(list(Path(tmp).iterdir()), [])


class OnlineUpgradeTests(unittest.TestCase):
    def _wait_done(self, flasher: FirmwareFlasher) -> dict:
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            snap = flasher.snapshot()
            if not snap["running"] and snap["state"] != "idle":
                return snap
            time.sleep(0.02)
        self.fail("flasher did not finish")

    def _run(self, app_bytes: bytes, version: str = "0.2.0-rc.74"):
        commands = []
        info = {"version": version, "asset_name": f"FoloToy-AI-Passport-v{version}-app.bin", "size": len(app_bytes)}

        def downloader(i, ddir, cancelled, progress):
            ddir.mkdir(parents=True, exist_ok=True)
            p = ddir / i["asset_name"]
            p.write_bytes(app_bytes)
            progress(len(app_bytes), len(app_bytes))
            return p

        def fake_popen(cmd, **kwargs):
            commands.append(list(cmd))
            out_file = Path(cmd[-1])
            if "read-flash" in cmd and cmd[cmd.index("read-flash") + 1] == "0x0":
                return _FakePopen(["(100 %)\n"], side_effect=lambda: out_file.write_bytes(b"\xAA" * FLASH_SIZE))
            if "read-flash" in cmd:
                return _FakePopen(["(100 %)\n"], side_effect=lambda: out_file.write_bytes(app_bytes))
            return _FakePopen(["(100 %)\n"])

        with tempfile.TemporaryDirectory() as tmp:
            flasher = FirmwareFlasher(command_resolver=lambda: ["esptool"])
            with mock.patch("firmware_flasher.subprocess.run", return_value=mock.Mock(stdout="esptool v5.4.0\n", stderr="")), \
                    mock.patch("firmware_flasher.subprocess.Popen", side_effect=fake_popen):
                res = flasher.start_online_upgrade("COM3", backup_dir=Path(tmp) / "b", release_finder=lambda: info,
                                                   downloader=downloader, download_dir=Path(tmp) / "d")
                self.assertTrue(res["ok"])
                return self._wait_done(flasher), commands

    def test_downloads_backs_up_writes_app_partition_and_verifies(self) -> None:
        app = _make_app_image("0.2.0-rc.74")
        snap, commands = self._run(app)
        self.assertEqual(snap["state"], "done", snap["message"])
        self.assertIn("0.2.0-rc.74", snap["message"])
        self.assertEqual(snap["verified_sha256"], hashlib.sha256(app).hexdigest())
        self.assertEqual([c[c.index("read-flash") if "read-flash" in c else c.index("write-flash")] for c in commands],
                         ["read-flash", "write-flash", "read-flash"])
        self.assertIn("0x10000", commands[1])

    def test_refuses_image_that_is_not_the_announced_version(self) -> None:
        snap, commands = self._run(_make_app_image("0.2.0-rc.73"))
        self.assertEqual(snap["state"], "error")
        self.assertEqual(commands, [])

    def test_latest_payload_reports_network_failure(self) -> None:
        def boom():
            raise OSError("timed out")
        self.assertFalse(firmware_latest_payload(boom)["ok"])
        empty = firmware_latest_payload(lambda: None)
        self.assertTrue(empty["ok"])
        self.assertIsNone(empty["release"])


if __name__ == "__main__":
    unittest.main()
