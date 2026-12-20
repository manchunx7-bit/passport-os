import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import firmware_update as fw
from firmware_flasher import FirmwareFlasher
from studio_install import unpack
from studio_updater import BUNDLE, EXE, HELPER, install
from update_center import UpdateCenter


class CenterTests(unittest.TestCase):
    def setUp(self):
        self.enterContext(mock.patch("update_center.sys.platform", "win32"))
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.center = UpdateCenter(mock.Mock(), FirmwareFlasher(), self.root)
        self.tag = "v0.2.0-rc.78"
        url = f"https://github.com/{fw.STUDIO_REPO}/releases"
        self.digest = hashlib.sha256(b"zip").hexdigest()
        names = [fw.MANIFEST, fw.STUDIO_ZIP, *(fw._app_name(self.tag, c) for c in fw.LOCALES)]
        self.release = {"tag_name": self.tag, "html_url": url + "/tag/" + self.tag,
                        "assets": [dict(name=name, size=3, digest="sha256:" + self.digest,
                                        browser_download_url=f"{url}/download/{self.tag}/{name}") for name in names]}
        self.manifest = dict(version="2.0.0", size=3, sha256=self.digest)
        fw._recent.clear()
        self.addCleanup(fw._recent.clear)

    def check(self):
        with mock.patch.object(fw, "_fetch_json", return_value=[self.release]) as api, \
                mock.patch.object(fw, "_fetch_text", return_value=json.dumps(self.manifest)):
            self.center._check(False)
            api.assert_called_once()
        return self.center.results

    def test_independent_versions_late_device_and_dedup(self):
        results = self.check()
        self.assertEqual(results["studio"]["release"]["version"], "2.0.0")
        self.assertEqual(results["zh-TW"]["release"]["version"], self.tag[1:])
        self.assertIn("-zh-TW-", fw.release_status(channel="zh-TW", cache_dir=self.root)["release"]["asset_name"])
        self.assertNotIn("-zh-TW-", fw.release_status(cache_dir=self.root)["release"]["asset_name"])
        c = self.center
        c.notify = mock.Mock()
        c.device.snapshot.return_value = {"online": False}
        c._remind()
        c._remind()
        self.assertEqual(c.notify.call_count, 1)
        c.device.snapshot.return_value = {"online": True, "status": {"fw": "0.2.0-rc.76", "fw_locale": "zh-TW"}}
        c._remind()
        self.assertEqual(c.notify.call_args.args[0], "firmware")
        self.assertEqual(json.loads(c.seen_path.read_text()), {"studio": "2.0.0", "firmware": self.tag[1:]})
        results["zh-TW"]["ok"] = False
        self.assertNotIn("firmware", c.snapshot(c.device.snapshot())["available"])

    def test_legacy_and_invalid_manifest(self):
        self.release["assets"].pop(0)
        self.assertIsNone(self.check()["studio"]["release"])

    def test_digest_mismatch(self):
        self.manifest["sha256"] = "0"*64
        self.assertFalse(self.check()["studio"]["ok"])

    def test_download_and_confirmation(self):
        self.check()
        info = fw.release_status(channel="studio", cache_dir=self.root)["release"]
        with self.assertRaises(ValueError):
            fw.download_studio(info, self.root, mock.Mock(), opener=lambda url: io.BytesIO(b"bad"))
        self.assertFalse((self.root / fw.STUDIO_ZIP).exists())
        good = fw.download_studio(info, self.root, mock.Mock(), opener=lambda url: io.BytesIO(b"zip"))
        self.assertEqual(good.read_bytes(), b"zip")
        c = self.center
        c.quit = mock.Mock()
        with mock.patch.object(sys, "frozen", True, create=True):
            self.assertFalse(c.install(info)["ok"])
            self.assertFalse(c.install(dict(info, confirmed=True, sha256="a"*64))["ok"])
            self.assertTrue(c.flasher.reserve_for_studio(True))
            self.assertFalse(c.flasher.start_backup("COM3")["ok"])
            self.assertFalse(c.install(dict(info, confirmed=True))["ok"])

    def test_extraction_and_rollback(self):
        archive = self.root / "test.zip"
        stage = self.root / ".studio-update-test"
        for name in ["../outside", "C:/other", "bad:ads", "aux", "foo."]:
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr(f"{BUNDLE}/_internal/{name}", b"x")
            with self.assertRaises(ValueError):
                unpack(archive, stage)
        with zipfile.ZipFile(archive, "w") as z:
            for name in [EXE, "_internal/ui/index.html", "_internal/" + HELPER]:
                z.writestr(f"{BUNDLE}/{name}", b"new")
        unpack(archive, stage)
        root = self.root / "portable"
        (root / "_internal").mkdir(parents=True)
        (root / EXE).write_bytes(b"old")
        with self.assertRaises(RuntimeError):
            install(root, stage, "2.0.0", launch=mock.Mock(side_effect=RuntimeError("failed")))
        self.assertEqual((root / EXE).read_bytes(), b"old")
        install(root, stage, "2.0.0", launch=mock.Mock())
        self.assertEqual((root / EXE).read_bytes(), b"new")
        self.assertFalse(stage.exists())
