"""Safe ESP32-C3 serial backup and firmware upgrade helper for AI Passport Studio."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable

FLASH_SIZE = 8 * 1024 * 1024
APP_OFFSET = 0x10000
APP_MAX_SIZE = 0x400000
PARTITION_TABLE_OFFSET = 0x8000
PARTITION_TABLE_SIZE = 0xC00
CARDID_OFFSET = 0x410000
CARDID_SIZE = 0x4000
STORAGE_OFFSET = 0x420000
STORAGE_SIZE = 0x200000
RECOVERY_OFFSET = 0x700000
RECOVERY_SIZE = 0x100000

ESP_IMAGE_MAGIC = 0xE9
ESP_APP_DESC_MAGIC = 0xABCD5432
PARTITION_ENTRY = struct.Struct("<HBBII16sI")
PROGRESS_RE = re.compile(r"\((\d{1,3})\s*%\)")
DEFAULT_BAUD = 460800

EXPECTED_PARTITIONS = {
    "nvs": (1, 2, 0x9000, 0x6000),
    "phy_init": (1, 1, 0xF000, 0x1000),
    "factory": (0, 0, APP_OFFSET, APP_MAX_SIZE),
    "cardid": (1, 2, CARDID_OFFSET, CARDID_SIZE),
    "storage": (1, 0x82, STORAGE_OFFSET, STORAGE_SIZE),
}

_RECOMMENDED_VIDS = {0x303A, 0x10C4, 0x1A86, 0x0403}


@dataclass(frozen=True)
class Partition:
    kind: int
    subtype: int
    offset: int
    size: int
    label: str

    @property
    def end(self) -> int:
        return self.offset + self.size


def _cstr(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace").strip()


def _parse_app_desc(data: bytes, offset: int) -> dict[str, str]:
    if len(data) < offset + 0xB0:
        raise ValueError("固件缺少应用描述头（esp_app_desc_t）")
    magic = struct.unpack_from("<I", data, offset)[0]
    if magic != ESP_APP_DESC_MAGIC:
        raise ValueError("未检测到有效的应用描述头（magic 不匹配）")
    return {
        "version": _cstr(data[offset + 0x10 : offset + 0x30]),
        "project_name": _cstr(data[offset + 0x30 : offset + 0x50]),
        "compile_time": _cstr(data[offset + 0x50 : offset + 0x60]),
        "compile_date": _cstr(data[offset + 0x60 : offset + 0x70]),
        "idf_version": _cstr(data[offset + 0x70 : offset + 0x90]),
    }


def _parse_and_verify_partitions(table: bytes) -> list[Partition]:
    if len(table) < PARTITION_TABLE_SIZE:
        raise ValueError("完整镜像分区表长度不足")
    partitions: list[Partition] = []
    found_md5 = False
    for cursor in range(0, PARTITION_TABLE_SIZE, PARTITION_ENTRY.size):
        magic = int.from_bytes(table[cursor : cursor + 2], "little")
        if magic == 0xFFFF:
            break
        if magic == 0xEBEB:
            expected = hashlib.md5(table[:cursor]).digest()
            actual = table[cursor + 16 : cursor + 32]
            if actual != expected:
                raise ValueError("完整镜像分区表 MD5 校验失败")
            found_md5 = True
            break
        if magic != 0x50AA:
            raise ValueError(f"完整镜像分区表项无效（偏移 0x{cursor:x}）")
        _, kind, subtype, offset, size, label_raw, _ = PARTITION_ENTRY.unpack_from(table, cursor)
        label = label_raw.split(b"\0", 1)[0].decode("ascii", errors="strict")
        if not label or not size or offset < 0x9000 or offset + size > FLASH_SIZE:
            raise ValueError(f"分区边界异常：{label!r}")
        partitions.append(Partition(kind, subtype, offset, size, label))

    if not partitions or not found_md5:
        raise ValueError("完整镜像缺少有效的分区表或 MD5 标记")

    by_label = {item.label: item for item in partitions}
    for label, spec in EXPECTED_PARTITIONS.items():
        part = by_label.get(label)
        if part is None or (part.kind, part.subtype, part.offset, part.size) != spec:
            raise ValueError(f"分区布局不匹配（{label}），该镜像不适用于当前 Passport OS 布局")

    ordered = sorted(partitions, key=lambda item: item.offset)
    for left, right in zip(ordered, ordered[1:]):
        if left.end > right.offset:
            raise ValueError(f"分区存在重叠：{left.label} 与 {right.label}")
    for item in partitions:
        if item.label != "recovery" and item.offset < RECOVERY_OFFSET + RECOVERY_SIZE and RECOVERY_OFFSET < item.end:
            raise ValueError(f"分区 {item.label} 侵入保留的 Recovery 区域")
    return partitions


def inspect_firmware_image(path: str | Path) -> dict[str, Any]:
    """Inspect a local .bin file and verify whether it is a valid Passport OS app or full image."""
    p = Path(path).expanduser()
    if not p.is_file():
        raise ValueError("固件文件不存在")
    if p.suffix.lower() != ".bin":
        raise ValueError("请选择 .bin 格式的固件文件")

    size = p.stat().st_size
    if size <= 0x1000:
        raise ValueError("固件文件过小，不是有效的 ESP32-C3 固件")
    if size > FLASH_SIZE:
        raise ValueError(f"固件超过 8 MB Flash 上限（{size:,} B）")

    data = p.read_bytes()
    if data[0] != ESP_IMAGE_MAGIC:
        raise ValueError("文件头缺少 ESP 镜像魔数（0xE9），请确认未选错文件")

    sha256 = hashlib.sha256(data).hexdigest()

    if size <= APP_MAX_SIZE and len(data) >= 0xD0:
        try:
            desc = _parse_app_desc(data, 0x20)
            return {
                "ok": True,
                "path": str(p.resolve()),
                "name": p.name,
                "kind": "app",
                "kind_label": "应用升级镜像（保留配置与资料）",
                "target_offset": "0x10000",
                "size": size,
                "sha256": sha256,
                **desc,
            }
        except ValueError:
            pass

    if size > APP_OFFSET + 0xD0 and len(data) >= PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE:
        _parse_and_verify_partitions(data[PARTITION_TABLE_OFFSET : PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE])
        if data[APP_OFFSET] != ESP_IMAGE_MAGIC:
            raise ValueError("完整镜像 0x10000 处缺少有效的应用程序头")
        desc = _parse_app_desc(data, APP_OFFSET + 0x20)
        return {
            "ok": True,
            "path": str(p.resolve()),
            "name": p.name,
            "kind": "full",
            "kind_label": "完整初始化镜像（写入 0x0）",
            "target_offset": "0x0",
            "size": size,
            "sha256": sha256,
            **desc,
        }

    raise ValueError("无法识别为 Passport OS 应用镜像（*-app.bin）或完整镜像（*-full.bin）")


def default_backup_dir() -> Path:
    if sys.platform == "darwin":
        return Path.home() / "Library/Application Support/AI Passport/backups"
    if getattr(sys, "frozen", False):
        local = os.environ.get("LOCALAPPDATA")
        base = Path(local) / "AI Passport" / "backups" if local else Path.home() / ".cache" / "ai-passport" / "backups"
        return base
    repo_out = Path(__file__).resolve().parent.parent / "output" / "backups"
    return repo_out


def list_serial_ports() -> list[dict[str, Any]]:
    """Return available serial ports sorted with Espressif USB-Serial/JTAG devices first."""
    try:
        from serial.tools import list_ports
    except ImportError:
        return []

    items: list[dict[str, Any]] = []
    for port in list_ports.comports():
        vid = getattr(port, "vid", None)
        pid = getattr(port, "pid", None)
        desc = str(getattr(port, "description", "") or port.device)
        mfg = str(getattr(port, "manufacturer", "") or "")
        low = f"{desc} {mfg}".lower()
        is_espressif = vid == 0x303A or "jtag/serial" in low or "espressif" in low
        recommended = is_espressif or (vid in _RECOMMENDED_VIDS) or any(
            kw in low for kw in ("usb", "ch340", "ch9102", "cp210", "ftdi", "uart", "serial")
        )
        items.append({
            "device": str(port.device),
            "description": desc,
            "manufacturer": mfg,
            "vid": f"0x{vid:04X}" if isinstance(vid, int) else "",
            "pid": f"0x{pid:04X}" if isinstance(pid, int) else "",
            "is_espressif": is_espressif,
            "recommended": recommended,
        })
    items.sort(key=lambda x: (0 if x["is_espressif"] else (1 if x["recommended"] else 2), x["device"]))
    return items


def resolve_esptool_command() -> list[str]:
    """Resolve esptool invocation for frozen Studio EXE or Python venv."""
    if getattr(sys, "frozen", False):
        return [sys.executable, "--esptool"]
    if importlib.util.find_spec("esptool") is not None:
        return [sys.executable, "-m", "esptool"]
    exe = shutil.which("esptool") or shutil.which("esptool.py")
    if exe:
        return [exe]
    raise RuntimeError("未检测到 esptool，请先运行 pip install -r companion/requirements.txt。")


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


class FirmwareFlasher:
    """Single-job background runner for safe serial backup and firmware flashing."""

    def __init__(
        self,
        command_resolver: Callable[[], list[str]] = resolve_esptool_command,
        baud: int = DEFAULT_BAUD,
    ) -> None:
        self._lock = threading.Lock()
        self._command_resolver = command_resolver
        self._baud = baud
        self._cached_prefix: tuple[str, ...] | None = None
        self._cached_v5: bool | None = None

        self._running = False
        self._studio_updating = False
        self._state = "idle"  # idle | running | done | error | cancelled
        self._operation = ""  # backup | upgrade | full_flash
        self._phase = ""
        self._message = "就绪"
        self._percent = 0
        self._port = ""
        self._backup_path = ""
        self._backup_sha256 = ""
        self._verified_sha256 = ""
        self._target_version = ""
        self._logs: deque[str] = deque(maxlen=250)
        self._proc: subprocess.Popen[str] | None = None
        self._cancel_requested = False
        self._thread: threading.Thread | None = None

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return {
                "running": self._running,
                "state": self._state,
                "operation": self._operation,
                "phase": self._phase,
                "message": self._message,
                "percent": self._percent,
                "port": self._port,
                "backup_path": self._backup_path,
                "backup_sha256": self._backup_sha256,
                "verified_sha256": self._verified_sha256,
                "target_version": self._target_version,
                "default_backup_dir": str(default_backup_dir()),
                "logs": list(self._logs),
            }

    def _append_log(self, line: str) -> None:
        cleaned = line.strip()
        if not cleaned:
            return
        with self._lock:
            self._logs.append(cleaned)

    def _set_progress(self, phase: str, message: str, percent: int | None = None) -> None:
        with self._lock:
            self._phase = phase
            self._message = message
            if percent is not None:
                self._percent = max(0, min(100, int(percent)))

    def _is_v5(self, prefix: list[str]) -> bool:
        key = tuple(prefix)
        with self._lock:
            if self._cached_prefix == key and self._cached_v5 is not None:
                return self._cached_v5
        is_v5 = True
        try:
            res = subprocess.run(
                [*prefix, "version"],
                capture_output=True,
                text=True,
                timeout=8.0,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                check=False,
            )
            out = (res.stdout or "") + "\n" + (res.stderr or "")
            m = re.search(r"\bv?(\d+)\.\d+", out)
            if m:
                is_v5 = int(m.group(1)) >= 5
        except Exception:
            is_v5 = True
        with self._lock:
            self._cached_prefix = key
            self._cached_v5 = is_v5
        return is_v5

    def _build_args(
        self,
        prefix: list[str],
        port: str,
        action: str,
        action_args: list[str],
        after: str,
    ) -> list[str]:
        v5 = self._is_v5(prefix)
        before_val = "default-reset" if v5 else "default_reset"
        after_map = {
            "no-reset": "no-reset" if v5 else "no_reset",
            "hard-reset": "hard-reset" if v5 else "hard_reset",
        }
        cmd_map = {
            "read-flash": "read-flash" if v5 else "read_flash",
            "write-flash": "write-flash" if v5 else "write_flash",
        }
        return [
            *prefix,
            "--chip",
            "esp32c3",
            "--port",
            port,
            "--baud",
            str(self._baud),
            "--before",
            before_val,
            "--after",
            after_map[after],
            cmd_map[action],
            *action_args,
        ]

    def _run_esptool(
        self,
        cmd: list[str],
        phase: str,
        phase_label: str,
        pct_start: int,
        pct_end: int,
    ) -> None:
        self._set_progress(phase, phase_label, pct_start)
        self._append_log("> " + " ".join(cmd))
        proc = subprocess.Popen(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        with self._lock:
            if self._cancel_requested:
                proc.terminate()
                raise InterruptedError("操作已取消")
            self._proc = proc
        try:
            assert proc.stdout is not None
            buf = ""
            while True:
                ch = proc.stdout.read(1)
                if ch == "" and proc.poll() is not None:
                    break
                if ch in ("\r", "\n"):
                    line = buf.strip()
                    buf = ""
                    if line:
                        self._append_log(line)
                        m = PROGRESS_RE.search(line)
                        if m:
                            inner = max(0, min(100, int(m.group(1))))
                            scaled = pct_start + int((pct_end - pct_start) * inner / 100)
                            self._set_progress(phase, f"{phase_label}（{inner}%）", scaled)
                elif ch:
                    buf += ch
            if buf.strip():
                self._append_log(buf.strip())
            rc = proc.wait()
            with self._lock:
                cancelled = self._cancel_requested
            if cancelled:
                raise InterruptedError("操作已取消")
            if rc != 0:
                raise RuntimeError(f"esptool 返回错误码 {rc}，请检查串口连接并重试")
        finally:
            with self._lock:
                if self._proc is proc:
                    self._proc = None

    def _do_backup(self, prefix: list[str], port: str, backup_dir: Path, after: str, pct_start: int, pct_end: int) -> Path:
        backup_dir.mkdir(parents=True, exist_ok=True)
        safe_port = re.sub(r"[^A-Za-z0-9_-]+", "_", port.strip()) or "port"
        stamp = time.strftime("%Y%m%d-%H%M%S")
        target = backup_dir / f"passport-backup-{safe_port}-{stamp}.bin"
        cmd = self._build_args(
            prefix,
            port,
            "read-flash",
            ["0x0", hex(FLASH_SIZE), str(target)],
            after=after,
        )
        self._run_esptool(cmd, "backup", "正在备份整片 Flash（8 MB）", pct_start, pct_end)
        if not target.is_file() or target.stat().st_size != FLASH_SIZE:
            raise RuntimeError("整片备份文件不完整，已中止后续写入以保护设备数据")
        sha = _sha256_file(target)
        with self._lock:
            self._backup_path = str(target)
            self._backup_sha256 = sha
        self._append_log(f"备份完成：{target} (SHA256: {sha[:12]}…)")
        return target

    def _do_flash_and_verify(
        self,
        prefix: list[str],
        port: str,
        image: dict[str, Any],
        offset_hex: str,
        pct_write_start: int,
        pct_write_end: int,
        pct_verify_end: int,
    ) -> None:
        write_cmd = self._build_args(
            prefix,
            port,
            "write-flash",
            ["-fm", "dio", "-ff", "80m", "-fs", "8MB", offset_hex, image["path"]],
            after="no-reset",
        )
        self._run_esptool(
            write_cmd,
            "write",
            f"正在写入 {offset_hex}（{image['name']}）",
            pct_write_start,
            pct_write_end,
        )

        with tempfile.TemporaryDirectory(prefix="passport-verify-") as tmp:
            verify_path = Path(tmp) / "readback.bin"
            verify_cmd = self._build_args(
                prefix,
                port,
                "read-flash",
                [offset_hex, hex(image["size"]), str(verify_path)],
                after="hard-reset",
            )
            self._run_esptool(
                verify_cmd,
                "verify",
                f"正在读回校验 {offset_hex}（SHA256）",
                pct_write_end,
                pct_verify_end,
            )
            if not verify_path.is_file() or verify_path.stat().st_size != image["size"]:
                raise RuntimeError("读回校验文件长度不匹配")
            actual_sha = _sha256_file(verify_path)
            if actual_sha != image["sha256"]:
                raise RuntimeError(
                    f"读回 SHA256 校验失败（期望 {image['sha256'][:12]}…，实际 {actual_sha[:12]}…）"
                )
            with self._lock:
                self._verified_sha256 = actual_sha
            self._append_log(f"读回校验一致：SHA256 {actual_sha}")

    def reserve_for_studio(self, reserve: bool) -> bool:
        with self._lock:
            if reserve and (self._running or self._studio_updating):
                return False
            self._studio_updating = reserve
            return True

    def _launch(self, operation: str, port: str, worker: Callable[[], None]) -> dict[str, Any]:
        clean_port = str(port or "").strip()
        if not clean_port:
            return {"ok": False, "error": "missing_port", "message": "请先选择设备串口。"}
        with self._lock:
            if self._running or self._studio_updating:
                return {"ok": False, "error": "busy", "message": "已有串口任务正在执行，请等待完成或先取消。"}
            self._running = True
            self._cancel_requested = False
            self._state = "running"
            self._operation = operation
            self._phase = "starting"
            self._message = "正在准备任务…"
            self._percent = 0
            self._port = clean_port
            self._verified_sha256 = ""
            self._target_version = ""
            self._logs.clear()

        def _runner() -> None:
            try:
                worker()
                with self._lock:
                    self._state = "done"
                    self._phase = "done"
                    self._percent = 100
                    if operation == "backup":
                        self._message = f"整片备份完成：{self._backup_path}"
                    elif operation == "upgrade":
                        self._message = "安全升级并读回校验通过，设备已重启！"
                    elif operation == "online_upgrade":
                        self._message = f"已升级到 {self._target_version}，读回校验通过，设备已重启！"
                    else:
                        self._message = "完整镜像烧录并读回校验通过，设备已重启！"
            except InterruptedError as exc:
                with self._lock:
                    self._state = "cancelled"
                    self._phase = "cancelled"
                    self._message = str(exc) or "操作已取消"
            except Exception as exc:
                self._append_log(f"错误：{exc}")
                with self._lock:
                    self._state = "error"
                    self._phase = "error"
                    self._message = str(exc) or "串口操作失败"
            finally:
                with self._lock:
                    self._running = False
                    self._proc = None

        t = threading.Thread(target=_runner, name=f"fw-{operation}", daemon=True)
        self._thread = t
        t.start()
        return {"ok": True, "status": self.snapshot()}

    def start_backup(self, port: str, backup_dir: str | Path | None = None) -> dict[str, Any]:
        target_dir = Path(backup_dir).expanduser() if backup_dir else default_backup_dir()

        def _work() -> None:
            prefix = self._command_resolver()
            self._do_backup(prefix, port.strip(), target_dir, after="hard-reset", pct_start=2, pct_end=98)

        return self._launch("backup", port, _work)

    def start_app_upgrade(
        self,
        port: str,
        image_path: str | Path,
        backup_dir: str | Path | None = None,
        skip_backup: bool = False,
    ) -> dict[str, Any]:
        try:
            image = inspect_firmware_image(image_path)
        except ValueError as exc:
            return {"ok": False, "error": "invalid_image", "message": str(exc)}
        if image["kind"] != "app":
            return {
                "ok": False,
                "error": "wrong_image_kind",
                "message": "「保留数据升级」仅允许应用镜像（*-app.bin）。若需刷完整镜像请使用下方高风险入口。",
            }
        target_dir = Path(backup_dir).expanduser() if backup_dir else default_backup_dir()

        def _work() -> None:
            prefix = self._command_resolver()
            if not skip_backup:
                self._do_backup(prefix, port.strip(), target_dir, after="no-reset", pct_start=2, pct_end=45)
                self._do_flash_and_verify(prefix, port.strip(), image, "0x10000", 45, 75, 99)
            else:
                self._do_flash_and_verify(prefix, port.strip(), image, "0x10000", 5, 55, 99)

        return self._launch("upgrade", port, _work)

    def start_online_upgrade(
        self,
        port: str,
        backup_dir: str | Path | None = None,
        skip_backup: bool = False,
        release_finder: Callable[[], dict[str, Any] | None] | None = None,
        downloader: Callable[..., Path] | None = None,
        download_dir: Path | None = None,
        expected_sha256: str | None = None,
        locale: str = "zh-CN",
        current_version: str = "",
    ) -> dict[str, Any]:
        """Download the newest GitHub release app image, then run the safe app-only upgrade."""
        from firmware_update import download_app_image, release_status, is_newer

        def find():
            if release_finder:
                return release_finder()
            result = release_status(channel=locale, live=True)
            if not result["ok"]:
                raise ValueError("暂时无法确认固件版本，请重新检查更新。")
            return result["release"]
        fetch = downloader or download_app_image
        target_dir = Path(backup_dir).expanduser() if backup_dir else default_backup_dir()
        ddir = download_dir or default_backup_dir().parent / "firmware-downloads"

        def _work() -> None:
            self._set_progress("download", "正在查询 GitHub 最新版本…", 1)
            info = find()
            if info and expected_sha256 is not None and (not expected_sha256 or info.get("sha256") != expected_sha256):
                raise ValueError("固件版本已变化，请重新检查更新并确认。")
            if not info:
                raise ValueError("GitHub 上没有找到可用的应用固件（*-app.bin）")
            if is_newer(current_version, info["version"]):
                raise ValueError("当前设备版本较新，已阻止在线降级。")
            with self._lock:
                self._target_version = info["version"]
            self._append_log(f"最新版本 {info['version']}：{info['asset_name']}（{info['size']:,} B）")

            def _progress(done: int, total: int) -> None:
                pct = done * 100 // total if total else 0
                self._set_progress("download", f"正在下载 {info['version']}（{pct}%）", 1 + pct * 13 // 100)

            path = fetch(info, ddir, cancelled=lambda: self._cancel_requested, progress=_progress)
            image = inspect_firmware_image(path)
            if image["kind"] != "app" or image.get("version") != info["version"] or image.get("project_name") != "passport-os":
                raise ValueError("下载的文件不是对应版本的 Passport OS 应用镜像，已停止升级")
            self._append_log(f"下载完成并校验 SHA256：{image['sha256']}")
            prefix = self._command_resolver()
            if not skip_backup:
                self._do_backup(prefix, port.strip(), target_dir, after="no-reset", pct_start=15, pct_end=50)
                self._do_flash_and_verify(prefix, port.strip(), image, "0x10000", 50, 78, 99)
            else:
                self._do_flash_and_verify(prefix, port.strip(), image, "0x10000", 15, 60, 99)

        return self._launch("online_upgrade", port, _work)

    def start_full_flash(
        self,
        port: str,
        image_path: str | Path,
        backup_dir: str | Path | None = None,
        confirm_text: str = "",
        skip_backup: bool = False,
    ) -> dict[str, Any]:
        if str(confirm_text or "").strip() != "FULL":
            return {
                "ok": False,
                "error": "confirm_required",
                "message": "请在确认框中输入 FULL 后再执行完整镜像烧录（0x0）。",
            }
        try:
            image = inspect_firmware_image(image_path)
        except ValueError as exc:
            return {"ok": False, "error": "invalid_image", "message": str(exc)}
        if image["kind"] != "full":
            return {
                "ok": False,
                "error": "app_on_zero_forbidden",
                "message": "严禁将应用镜像（*-app.bin）写入 0x0，否则设备将无法启动！请选择 *-full.bin。",
            }
        target_dir = Path(backup_dir).expanduser() if backup_dir else default_backup_dir()

        def _work() -> None:
            prefix = self._command_resolver()
            if not skip_backup:
                self._do_backup(prefix, port.strip(), target_dir, after="no-reset", pct_start=2, pct_end=45)
                self._do_flash_and_verify(prefix, port.strip(), image, "0x0", 45, 75, 99)
            else:
                self._do_flash_and_verify(prefix, port.strip(), image, "0x0", 5, 55, 99)

        return self._launch("full_flash", port, _work)

    def cancel(self, force: bool = False) -> dict[str, Any]:
        with self._lock:
            if not self._running:
                return {"ok": False, "error": "not_running", "message": "当前没有运行中的串口任务。"}
            # Killing esptool mid-write leaves a half-written partition the
            # device cannot boot from; only Studio shutdown may force it.
            if self._phase == "write" and not force:
                return {"ok": False, "error": "writing",
                        "message": "正在写入固件，中断会导致设备无法启动，请等待写入完成。"}
            self._cancel_requested = True
            proc = self._proc
        if proc is not None:
            try:
                proc.terminate()
                try:
                    proc.wait(timeout=2.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
            except OSError:
                pass
        return {"ok": True, "message": "正在取消操作…"}

    def shutdown(self) -> None:
        if self._running:
            self.cancel(force=True)
        t = self._thread
        if t is not None and t.is_alive():
            t.join(timeout=3.0)
