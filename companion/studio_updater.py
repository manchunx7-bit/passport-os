"""Standalone Windows helper. Run outside the portable directory while swapping it."""

import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

EXE = "AI-Passport-Studio.exe"
BUNDLE = "AI-Passport-Studio"
HELPER = "StudioUpdater.exe"


def rename(source, dest):
    for attempt in range(40):
        try:
            source.rename(dest)
            return
        except PermissionError:
            if attempt == 39:
                raise
            time.sleep(.25)


def start_and_verify(root, stage, version):
    marker = stage / "started"
    env = dict(os.environ, PYINSTALLER_RESET_ENVIRONMENT="1",
               PASSPORT_UPDATE_MARKER=str(marker))
    child = subprocess.Popen([str(root / EXE)], cwd=root, env=env)
    try:
        for _ in range(240):
            if child.poll() is not None:
                raise RuntimeError("新版提前退出")
            if marker.is_file() and marker.read_text(encoding="ascii") == version:
                return
            time.sleep(.25)
        raise RuntimeError("新版窗口启动超时")
    except Exception:
        if child.poll() is None:
            child.terminate()
            child.wait(timeout=10)
        raise


def install(root, stage, version, launch=start_and_verify):
    previous = stage / "previous"
    new = stage / BUNDLE
    if (stage.parent != root.parent or not stage.name.startswith(".studio-update-")
            or not (root / EXE).is_file() or not (new / EXE).is_file()
            or {p.name for p in root.iterdir()} != {EXE, "_internal"}):
        raise ValueError("便携目录结构已变化，无法替换")
    rename(root, previous)
    try:
        rename(new, root)
        launch(root, stage, version)
    except Exception:
        if root.exists():
            rename(root, new)
        rename(previous, root)
        raise
    shutil.rmtree(stage, ignore_errors=True)


def wait_for_parent(pid, stage):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = ctypes.c_void_p
    handle = kernel.OpenProcess(0x00100000, False, pid)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        (stage / "waiting").touch()
        return kernel.WaitForSingleObject(ctypes.c_void_p(handle), 60000) == 0
    finally:
        kernel.CloseHandle(ctypes.c_void_p(handle))


def main():
    pid, root, stage, version = sys.argv[1:]
    root, stage = Path(root).resolve(), Path(stage).resolve()
    if not wait_for_parent(int(pid), stage):
        return 1
    try:
        install(root, stage, version)
    except Exception as exc:
        message = f"客户端更新失败。{exc}\n旧版本备份位置：{stage / 'previous'}"
        if (root / EXE).is_file() and not (stage / "previous").exists():
            message = f"客户端更新失败，已保留旧版。{exc}"
            subprocess.Popen([str(root / EXE)], cwd=root,
                             env=dict(os.environ, PYINSTALLER_RESET_ENVIRONMENT="1"))
        ctypes.windll.user32.MessageBoxW(None, message, "AI Passport Studio", 0x10)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
