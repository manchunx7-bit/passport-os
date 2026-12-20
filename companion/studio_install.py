"""Validate and stage a confirmed Studio update before handing off to the helper."""

import os
from pathlib import Path, PureWindowsPath
import shutil
import stat
import subprocess
import sys
import tempfile
import time
import zipfile

import firmware_update as releases
from studio_updater import BUNDLE, EXE, HELPER
from studio_version import STUDIO_VERSION


def unpack(archive, stage):
    total = 0
    with zipfile.ZipFile(archive) as bundle:
        if len(bundle.infolist()) > 20000:
            raise ValueError("更新包文件过多")
        for entry in bundle.infolist():
            parts = entry.filename.replace("\\", "/").rstrip("/").split("/")
            total += entry.file_size
            if (parts[0] != BUNDLE or (len(parts) > 1 and parts[1] not in (EXE, "_internal"))
                    or any(not s or s.endswith((" ", ".")) or ":" in s or PureWindowsPath(s).is_reserved()
                           for s in parts)
                    or stat.S_ISLNK(entry.external_attr >> 16) or total > 768 * 1024 * 1024):
                raise ValueError("更新包包含异常路径或大小")
            target = stage.joinpath(*parts)
            if entry.is_dir() or entry.filename.endswith("\\"):
                target.mkdir(parents=True, exist_ok=True)
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                with bundle.open(entry) as src, target.open("xb") as out:
                    shutil.copyfileobj(src, out)
    root = stage / BUNDLE
    for name in (EXE, "_internal/ui/index.html", "_internal/" + HELPER):
        if not (root / name).is_file():
            raise ValueError("更新包缺少必要文件")
    return root


def prepare(expected, report, helper_dir):
    root = Path(sys.executable).resolve().parent
    if (not getattr(sys, "frozen", False) or sys.platform != "win32"
            or {p.name for p in root.iterdir()} != {EXE, "_internal"}):
        raise ValueError("请在独立的 Studio 便携目录中更新，移出额外文件后重试。")
    result = releases.release_status(channel="studio", live=True)
    info = result.get("release")
    if (not result["ok"] or not info or (info["version"], info["sha256"]) != expected
            or not releases.is_newer(info["version"], STUDIO_VERSION)):
        raise ValueError("无法核实已确认的版本，请重新检查更新。")
    stage = Path(tempfile.mkdtemp(prefix=".studio-update-", dir=root.parent))
    helper = None
    try:
        archive = releases.download_studio(info, stage, lambda n, t: report(f"正在下载客户端 {n * 100 // t}%"))
        report("校验通过，正在解压并自检…")
        new = unpack(archive, stage)
        archive.unlink()
        env = dict(os.environ, PYINSTALLER_RESET_ENVIRONMENT="1")
        subprocess.run([str(new / EXE), "--headless-check"], cwd=new, check=True,
                       timeout=60, env=dict(env, PASSPORT_CHECK_VERSION=info["version"]))
        helper_dir.mkdir(parents=True, exist_ok=True)
        path = helper_dir / HELPER
        shutil.copyfile(root / "_internal" / HELPER, path)
        helper = subprocess.Popen([str(path), str(os.getpid()), str(root), str(stage), info["version"]],
                                  cwd=helper_dir, env=env)
        for _ in range(150):
            if helper.poll() is not None:
                break
            if (stage / "waiting").exists():
                return
            time.sleep(.1)
        raise ValueError("更新助手未能启动，请稍后重试。")
    except Exception:
        if helper is not None and helper.poll() is None:
            helper.terminate()
        shutil.rmtree(stage, ignore_errors=True)
        raise
