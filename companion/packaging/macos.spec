from pathlib import Path
import runpy
import certifi
from PyInstaller.utils.hooks import collect_all

root = Path(SPECPATH).resolve().parent
version = runpy.run_path(str(root / "studio_version.py"))["STUDIO_VERSION"]
name = "AI Passport Studio"
datas, binaries, imports = collect_all("esptool")
datas += [(str(root / "ui"), "ui"), (certifi.where(), "certifi")]
imports += ["webview.platforms.cocoa", "serial.tools.list_ports_osx", "zxingcpp"]
a = Analysis(
    [str(root / "studio_app.py")], pathex=[str(root)], binaries=binaries,
    datas=datas, hiddenimports=imports,
    excludes=["tkinter", "pystray", "pythonnet", "pet_overlay", "pet_gdip", "pet_paint"],
)
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, [], exclude_binaries=True, name=name, console=False, upx=False)
coll = COLLECT(exe, a.binaries, a.datas, name=name, upx=False)
app = BUNDLE(
    coll, name=name + ".app", icon=str(root / "ui/assets/logo_master.png"),
    bundle_identifier="com.manchunx7.passport.studio",
    info_plist={
        "CFBundleShortVersionString": version, "CFBundleVersion": version,
        "NSHighResolutionCapable": True,
        "NSLocalNetworkUsageDescription": "在同一局域网发现并配对 AI Passport，传输设备画面和语音。",
        "NSAppTransportSecurity": {"NSAllowsLocalNetworking": True},
    },
)
