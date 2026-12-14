# -*- mode: python ; coding: utf-8 -*-
from pathlib import Path
from PyInstaller.utils.hooks import collect_all, collect_data_files, collect_submodules

spec_dir = Path(SPECPATH).resolve()
companion_dir = spec_dir.parent

datas = [(str(companion_dir / "ui"), "ui")]
binaries = []
hiddenimports = [
    "desktop_pet",
    "device_client",
    "firmware_flasher",
    "firmware_update",
    "mic_monitor",
    "muse_hub",
    "pairing",
    "pet_gdip",
    "pet_overlay",
    "pet_paint",
    "pet_sim",
    "portrait_encoder",
    "qqmusic_device",
    "telemetry",
    "voice_auth",
    "voice_dsp",
    "voice_engine",
    "serial.tools.list_ports",
]

for pkg in ("webview", "esptool", "sounddevice", "clr_loader", "pythonnet", "pystray", "zxingcpp", "PIL"):
    d, b, h = collect_all(pkg)
    datas += d
    binaries += b
    hiddenimports += h

datas += collect_data_files("_sounddevice_data", include_py_files=False)
hiddenimports += collect_submodules("esptool")

a = Analysis(
    [str(companion_dir / "studio_app.py")],
    pathex=[str(companion_dir)],
    binaries=binaries,
    datas=datas,
    hiddenimports=hiddenimports,
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=["qqmusic_api", "tkinter", "test", "unittest"],
    noarchive=False,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name="AI-Passport-Studio",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=False,
    console=False,
    icon=str(companion_dir / "ui" / "assets" / "logo.ico"),
)
coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=False,
    name="AI-Passport-Studio",
)
