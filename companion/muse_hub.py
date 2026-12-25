"""Muse LAN proxy discovery, connectivity diagnostics, and local HTTP CONNECT monitor."""

from __future__ import annotations

from collections import deque
import ipaddress
import platform
import select
import socket
import socketserver
import ssl
import subprocess
import threading
import time
from typing import Any

MUSE_CLOUD_HOST = "hatch.metaaivm.com"
MUSE_CLOUD_PORT = 443
# The LAN CONNECT forwarder only tunnels to Muse cloud endpoints.
# The device asks the account API which cloud VM to use before it opens the chat
# link, so both must pass (VM_API_DEFAULT_BASE_URL in the firmware's vm_api.h).
MUSE_API_HOST = "api.muse.ai"
MUSE_CONNECT_ALLOWLIST: frozenset[tuple[str, int]] = frozenset({
    (MUSE_CLOUD_HOST, MUSE_CLOUD_PORT), (MUSE_API_HOST, MUSE_CLOUD_PORT)})
_ALLOWED_CLIENT_NETS = tuple(
    ipaddress.ip_network(n)
    for n in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16", "127.0.0.0/8", "::1/128")
)


def is_allowed_connect_target(host: str, port: int) -> bool:
    """True only for allowlisted Muse cloud host:port CONNECT targets."""
    h = str(host or "").strip().strip("[]").rstrip(".").lower()
    try:
        p = int(port)
    except (TypeError, ValueError):
        return False
    return (h, p) in MUSE_CONNECT_ALLOWLIST


def is_private_client_ip(ip_str: str) -> bool:
    """True for loopback / RFC1918 / link-local client source addresses."""
    try:
        ip = ipaddress.ip_address(str(ip_str or "").split("%", 1)[0])
    except ValueError:
        return False
    mapped = getattr(ip, "ipv4_mapped", None)
    if mapped is not None:
        ip = mapped
    return any(ip.version == net.version and ip in net for net in _ALLOWED_CLIENT_NETS)
COMMON_PROXY_PORTS = (7897, 7890, 10809, 10808, 7891)

_VIRTUAL_KEYWORDS = (
    "wsl",
    "hyper-v",
    "vethernet",
    "docker",
    "vmware",
    "virtualbox",
    "vbox",
    "loopback",
    "bluetooth",
    "npcap",
    "tun",
    "tap",
    "mihomo",
    "clash",
    "meta",
    "utun",
    "teredo",
    "isatap",
)


def _is_usable_lan_ipv4(ip_str: str) -> bool:
    try:
        addr = ipaddress.IPv4Address(ip_str)
    except ValueError:
        return False
    if addr.is_loopback or addr.is_link_local or addr.is_multicast or addr.is_unspecified:
        return False
    # Exclude Mihomo/Clash fake-IP range 198.18.0.0/15
    if addr in ipaddress.IPv4Network("198.18.0.0/15"):
        return False
    return addr.is_private


_ADAPTER_CACHE_LOCK = threading.Lock()
_ADAPTER_CACHE_TS = 0.0
_ADAPTER_CACHE: list[dict[str, Any]] = []
_PROXY_PORT_CACHE_TS = 0.0
_PROXY_PORT_CACHE: list[int] = []
_PROXY_PORT_CACHE_EXTRA = -1
_CACHE_TTL_SEC = 30.0


def _compute_lan_adapters() -> list[dict[str, Any]]:
    """Probe physical LAN IPv4 candidates sorted by suitability without PowerShell WMI stalls."""
    results: list[dict[str, Any]] = []
    seen_ips: set[str] = set()

    if platform.system() == "Windows":
        import re

        try:
            proc = subprocess.run(
                ["ipconfig"],
                capture_output=True,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                timeout=2.0,
                check=False,
            )
            raw = proc.stdout or b""
            try:
                text = raw.decode("utf-8")
            except UnicodeDecodeError:
                text = raw.decode("gbk", errors="replace")

            cur_name = "LAN"
            cur_ip = ""
            cur_mask = "255.255.255.0"

            def _flush() -> None:
                if cur_ip and cur_ip not in seen_ips and _is_usable_lan_ipv4(cur_ip):
                    low = cur_name.lower()
                    if any(k in low for k in _VIRTUAL_KEYWORDS):
                        return
                    seen_ips.add(cur_ip)
                    try:
                        net = ipaddress.IPv4Network(f"{cur_ip}/{cur_mask}", strict=False)
                        bcast = str(net.broadcast_address)
                    except ValueError:
                        bcast = "255.255.255.255"
                    prio = 0 if ("wi-fi" in low or "wlan" in low or "无线" in cur_name) else 1
                    results.append({
                        "name": cur_name,
                        "ip": cur_ip,
                        "broadcast": bcast,
                        "priority": prio,
                    })

            for line in text.splitlines():
                if line and not line[0].isspace() and line.rstrip().endswith(":"):
                    _flush()
                    cur_name = line.rstrip()[:-1].strip()
                    for prefix in ("无线局域网适配器 ", "以太网适配器 ", "Wireless LAN adapter ", "Ethernet adapter "):
                        if cur_name.startswith(prefix):
                            cur_name = cur_name[len(prefix) :].strip()
                    cur_ip = ""
                    cur_mask = "255.255.255.0"
                elif ":" in line:
                    low_line = line.lower()
                    m = re.search(r"(\d+\.\d+\.\d+\.\d+)", line)
                    if not m:
                        continue
                    if "ipv4" in low_line:
                        cur_ip = m.group(1)
                    elif "子网掩码" in line or "subnet mask" in low_line:
                        cur_mask = m.group(1)
            _flush()
        except Exception:
            pass

    # Fallback via outbound UDP socket + hostname resolution
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.settimeout(0.3)
        sock.connect(("223.5.5.5", 53))
        primary_ip = sock.getsockname()[0]
        sock.close()
        if primary_ip and primary_ip not in seen_ips and _is_usable_lan_ipv4(primary_ip):
            seen_ips.add(primary_ip)
            net = ipaddress.IPv4Interface(f"{primary_ip}/24").network
            results.append({
                "name": "主网卡",
                "ip": primary_ip,
                "broadcast": str(net.broadcast_address),
                "priority": 0,
            })
    except OSError:
        pass

    if not results:
        try:
            for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
                ip_str = info[4][0]
                if ip_str and ip_str not in seen_ips and _is_usable_lan_ipv4(ip_str):
                    seen_ips.add(ip_str)
                    net = ipaddress.IPv4Interface(f"{ip_str}/24").network
                    results.append({
                        "name": "本机网卡",
                        "ip": ip_str,
                        "broadcast": str(net.broadcast_address),
                        "priority": 2,
                    })
        except OSError:
            pass

    results.sort(key=lambda r: (r["priority"], r["ip"]))
    return results


def discover_lan_adapters(force_refresh: bool = False) -> list[dict[str, Any]]:
    """Return physical LAN IPv4 candidates (cached for 30s to avoid spamming PowerShell)."""
    global _ADAPTER_CACHE_TS, _ADAPTER_CACHE
    now = time.monotonic()
    with _ADAPTER_CACHE_LOCK:
        if not force_refresh and _ADAPTER_CACHE and (now - _ADAPTER_CACHE_TS) < _CACHE_TTL_SEC:
            return [dict(item) for item in _ADAPTER_CACHE]
    fresh = _compute_lan_adapters()
    with _ADAPTER_CACHE_LOCK:
        _ADAPTER_CACHE = fresh
        _ADAPTER_CACHE_TS = time.monotonic()
        return [dict(item) for item in _ADAPTER_CACHE]


def probe_tcp(host: str, port: int, timeout: float = 0.6) -> tuple[bool, float, str]:
    t0 = time.perf_counter()
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True, round((time.perf_counter() - t0) * 1000.0, 1), ""
    except OSError as exc:
        return False, 0.0, str(exc)


def detect_windows_system_proxy_port() -> int | None:
    """Read Windows HKCU Internet Settings HTTP proxy port when enabled."""
    if platform.system() != "Windows":
        return None
    try:
        import re
        import winreg

        key_path = r"Software\Microsoft\Windows\CurrentVersion\Internet Settings"
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key_path) as key:
            enabled, _ = winreg.QueryValueEx(key, "ProxyEnable")
            if not enabled:
                return None
            server, _ = winreg.QueryValueEx(key, "ProxyServer")
    except Exception:
        return None

    if not isinstance(server, str) or not server.strip():
        return None
    # Supports "127.0.0.1:7897" and "http=127.0.0.1:7897;https=127.0.0.1:7897"
    parts = [p.strip() for p in server.split(";") if p.strip()]
    ordered = sorted(parts, key=lambda s: 0 if ("=" not in s or s.lower().startswith("https=") or s.lower().startswith("http=")) else 1)
    for part in ordered:
        addr = part.split("=", 1)[-1].strip()
        m = re.search(r":(\d{1,5})$", addr)
        if m:
            port = int(m.group(1))
            if 1 <= port <= 65535:
                return port
    return None


def probe_local_proxy_ports(extra_port: int = 7897, force_refresh: bool = False) -> list[int]:
    global _PROXY_PORT_CACHE_TS, _PROXY_PORT_CACHE, _PROXY_PORT_CACHE_EXTRA
    sys_port = detect_windows_system_proxy_port() or 0
    cache_key = extra_port * 100000 + sys_port
    now = time.monotonic()
    with _ADAPTER_CACHE_LOCK:
        if (
            not force_refresh
            and _PROXY_PORT_CACHE_EXTRA == cache_key
            and (now - _PROXY_PORT_CACHE_TS) < _CACHE_TTL_SEC
        ):
            return list(_PROXY_PORT_CACHE)
    candidates = []
    for p in [sys_port, extra_port, *COMMON_PROXY_PORTS]:
        if p and 1 <= p <= 65535 and p not in candidates:
            candidates.append(p)
    from concurrent.futures import ThreadPoolExecutor

    with ThreadPoolExecutor(max_workers=max(1, len(candidates))) as pool:
        results = list(pool.map(lambda port: (port, probe_tcp("127.0.0.1", port, timeout=0.15)[0]), candidates))
    ports = [port for port, ok in results if ok]
    with _ADAPTER_CACHE_LOCK:
        _PROXY_PORT_CACHE = ports
        _PROXY_PORT_CACHE_EXTRA = cache_key
        _PROXY_PORT_CACHE_TS = time.monotonic()
        return list(_PROXY_PORT_CACHE)


def probe_muse_connect(
    upstream_host: str,
    upstream_port: int,
    target_host: str = MUSE_CLOUD_HOST,
    target_port: int = MUSE_CLOUD_PORT,
    timeout: float = 4.0,
) -> tuple[bool, float, str]:
    """Perform a real HTTP CONNECT (when proxy configured) + TLS handshake to Muse cloud."""
    t0 = time.perf_counter()
    sock = None
    try:
        if upstream_host and upstream_port > 0:
            sock = socket.create_connection((upstream_host, upstream_port), timeout=timeout)
            req = (
                f"CONNECT {target_host}:{target_port} HTTP/1.1\r\n"
                f"Host: {target_host}:{target_port}\r\n"
                "Proxy-Connection: Keep-Alive\r\n\r\n"
            ).encode("ascii")
            sock.sendall(req)
            buf = b""
            while b"\r\n\r\n" not in buf:
                chunk = sock.recv(1024)
                if not chunk:
                    return False, 0.0, "代理在 CONNECT 阶段断开连接"
                buf += chunk
                if len(buf) > 8192:
                    return False, 0.0, "代理响应头过长"
            status_line = buf.split(b"\r\n", 1)[0].decode("latin-1", errors="replace")
            parts = status_line.split()
            code = int(parts[1]) if len(parts) >= 2 and parts[1].isdigit() else 0
            if code == 407:
                return False, 0.0, "代理返回 407 需要认证（设备端固件不支持带密码代理）"
            if code != 200:
                return False, 0.0, f"代理 CONNECT 返回 {status_line}"
        else:
            sock = socket.create_connection((target_host, target_port), timeout=timeout)

        ctx = ssl.create_default_context()
        with ctx.wrap_socket(sock, server_hostname=target_host) as ssock:
            _ = ssock.version()
        ms = round((time.perf_counter() - t0) * 1000.0, 1)
        return True, ms, "TLS 握手正常"
    except Exception as exc:
        return False, 0.0, str(exc)
    finally:
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass


def diagnose_muse_link(
    lan_ip: str,
    upstream_port: int,
    monitor_port: int,
    use_monitor: bool = True,
) -> dict[str, Any]:
    """Run 5 real layer checks for Passport -> PC Proxy -> Muse Cloud."""
    adapters = discover_lan_adapters(force_refresh=True)
    matched = next((a for a in adapters if a["ip"] == lan_ip), None)
    if not lan_ip and adapters:
        matched = adapters[0]
        lan_ip = matched["ip"]

    steps: list[dict[str, Any]] = []
    # Step 1: physical LAN adapter
    steps.append({
        "title": "1. 物理网卡识别",
        "ok": bool(lan_ip),
        "detail": f"{lan_ip} ({matched['name']})" if matched else (lan_ip or "未发现有效局域网网卡"),
    })
    # Step 2: virtual adapters filtered
    steps.append({
        "title": "2. 虚拟网卡过滤",
        "ok": True,
        "detail": f"已跳过 WSL/VPN，保留 {len(adapters)} 个物理网口",
    })

    # Step 3: Upstream proxy port + Allow LAN
    if upstream_port > 0:
        local_ok, _, local_err = probe_tcp("127.0.0.1", upstream_port, timeout=0.5)
        lan_ok, lan_ms, lan_err = (
            probe_tcp(lan_ip, upstream_port, timeout=0.5) if lan_ip else (False, 0.0, "无 LAN IP")
        )
        if use_monitor:
            step3_ok = local_ok
            if local_ok and lan_ok:
                step3_detail = f"上游 127.0.0.1:{upstream_port} 与局域网 {lan_ip}:{upstream_port} 均正常 ({lan_ms} ms)"
            elif local_ok:
                step3_detail = f"本机上游 127.0.0.1:{upstream_port} 正常（经伴侣中转，无需代理软件开启 Allow LAN）"
            else:
                step3_detail = f"上游端口 {upstream_port} 未监听 ({local_err or lan_err})"
        else:
            step3_ok = local_ok and lan_ok
            if local_ok and not lan_ok:
                step3_detail = f"仅监听 127.0.0.1:{upstream_port}，请在代理软件开启 Allow LAN 或启用伴侣中转"
            elif step3_ok:
                step3_detail = f"Allow LAN {lan_ip}:{upstream_port} 正常 ({lan_ms} ms)"
            else:
                step3_detail = f"端口 {upstream_port} 未监听 ({local_err or lan_err})"
    else:
        step3_ok = True
        step3_detail = "直连模式（不使用上游代理）"
    steps.append({"title": "3. 代理端口检测", "ok": step3_ok, "detail": step3_detail})

    # Step 4: Local monitor port reachable
    mon_ok, _, mon_err = probe_tcp("127.0.0.1", monitor_port, timeout=0.4) if monitor_port > 0 else (True, 0.0, "")
    steps.append({
        "title": "4. 伴侣中转口",
        "ok": mon_ok,
        "detail": f"0.0.0.0:{monitor_port} 就绪（请确保防火墙放行）" if mon_ok else f"端口 {monitor_port} 未监听: {mon_err}",
    })

    # Step 5: Real CONNECT + TLS to hatch.metaaivm.com
    cloud_ok, cloud_ms, cloud_detail = probe_muse_connect(
        "127.0.0.1" if upstream_port > 0 else "",
        upstream_port if upstream_port > 0 else 0,
    )
    steps.append({
        "title": "5. 云端 CONNECT",
        "ok": cloud_ok,
        "detail": f"{MUSE_CLOUD_HOST} ({cloud_ms} ms)" if cloud_ok else cloud_detail,
    })

    all_ok = all(s["ok"] for s in steps)
    return {
        "ok": all_ok,
        "lan_ip": lan_ip,
        "effective_port": monitor_port if use_monitor else upstream_port,
        "upstream_port": upstream_port,
        "monitor_port": monitor_port,
        "use_monitor": use_monitor,
        "checked_at": int(time.time()),
        "cloud_latency_ms": cloud_ms if cloud_ok else None,
        "steps": steps,
    }


def _explain_proxy_error(err: str) -> str:
    low = err.lower()
    if "407" in low:
        return "代理要求账号密码，Passport 固件仅支持无认证局域网代理。"
    if "refused" in low or "10061" in low:
        return "目标代理端口未开启或代理软件未启动。"
    if "timed out" in low or "timeout" in low:
        return "连接超时，请检查代理节点出口与路由器 AP 隔离设置。"
    if "502" in low or "503" in low:
        return "上游代理节点无法到达 Muse 云端，请切换代理节点重试。"
    return err


class _ConnectHandler(socketserver.StreamRequestHandler):
    def handle(self) -> None:
        server: _MonitorTCPServer = self.server  # type: ignore[assignment]
        monitor: MuseProxyMonitor = server.monitor
        remote_sock = None
        target = ""
        try:
            client_ip = self.client_address[0] if self.client_address else ""
            if not is_private_client_ip(client_ip):
                monitor.record_event(f"from {client_ip}", "403", "client not on LAN")
                self.wfile.write(b"HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n")
                self.wfile.flush()
                return
            line = self.rfile.readline(4096)
            if not line:
                return
            text = line.decode("latin-1", errors="replace").strip()
            parts = text.split()
            if len(parts) < 2 or parts[0].upper() != "CONNECT":
                self.wfile.write(b"HTTP/1.1 405 Method Not Allowed\r\nConnection: close\r\n\r\n")
                return
            target = parts[1]
            # Drain HTTP headers
            while True:
                hdr = self.rfile.readline(4096)
                if not hdr or hdr in (b"\r\n", b"\n"):
                    break

            host, _, port_str = target.rpartition(":")
            if not host or not port_str.isdigit():
                self.wfile.write(b"HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n")
                return
            port = int(port_str)
            if not is_allowed_connect_target(host, port):
                monitor.record_event(target, "403", "target not allowed")
                self.wfile.write(b"HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n")
                self.wfile.flush()
                return

            up_host, up_port = monitor.upstream()
            if up_port > 0:
                remote_sock = socket.create_connection((up_host, up_port), timeout=8.0)
                req = (
                    f"CONNECT {host}:{port} HTTP/1.1\r\n"
                    f"Host: {host}:{port}\r\n"
                    "Proxy-Connection: Keep-Alive\r\n\r\n"
                ).encode("ascii")
                remote_sock.sendall(req)
                buf = b""
                while b"\r\n\r\n" not in buf:
                    chunk = remote_sock.recv(1024)
                    if not chunk:
                        raise OSError("upstream closed during CONNECT")
                    buf += chunk
                status_line = buf.split(b"\r\n", 1)[0].decode("latin-1", errors="replace")
                sp = status_line.split()
                code = int(sp[1]) if len(sp) >= 2 and sp[1].isdigit() else 502
                if code != 200:
                    raise OSError(f"upstream HTTP {status_line}")
            else:
                remote_sock = socket.create_connection((host, port), timeout=8.0)

            monitor.record_event(target, "200 OK", "")
            self.wfile.write(b"HTTP/1.1 200 Connection Established\r\n\r\n")
            self.wfile.flush()

            client_sock = self.connection
            # select() says when to read. Writes may wait for a slow peer: a
            # non-blocking sendall() fails once the socket buffer is full.
            client_sock.settimeout(15.0)
            remote_sock.settimeout(15.0)
            with monitor.tunnel_scope():
                socks = [client_sock, remote_sock]
                while monitor.running():
                    readable, _, exceptional = select.select(socks, [], socks, 0.5)
                    if exceptional:
                        break
                    for s in readable:
                        data = s.recv(8192)
                        if not data:
                            return
                        if s is client_sock:
                            remote_sock.sendall(data)
                            monitor.add_bytes(len(data), 0)
                        else:
                            client_sock.sendall(data)
                            monitor.add_bytes(0, len(data))
        except Exception as exc:
            err = str(exc)
            if target:
                monitor.record_event(target, "ERR", err)
            try:
                self.wfile.write(b"HTTP/1.1 502 Bad Gateway\r\nConnection: close\r\n\r\n")
            except OSError:
                pass
        finally:
            if remote_sock is not None:
                try:
                    remote_sock.close()
                except OSError:
                    pass


class _MonitorTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, server_address: tuple[str, int], monitor: "MuseProxyMonitor") -> None:
        self.monitor = monitor
        super().__init__(server_address, _ConnectHandler)


class MuseProxyMonitor:
    """Thread-safe local HTTP CONNECT monitoring forwarder for Passport Muse."""

    def __init__(self, listen_port: int = 17897, upstream_port: int = 7897) -> None:
        self._lock = threading.Lock()
        self._listen_port = listen_port
        self._upstream_host = "127.0.0.1"
        self._upstream_port = upstream_port
        self._server: _MonitorTCPServer | None = None
        self._thread: threading.Thread | None = None
        self._running = False

        self._active_tunnels = 0
        self._total_requests = 0
        self._bytes_tx = 0
        self._bytes_rx = 0
        self._last_host = ""
        self._last_status = "待机"
        self._last_error = ""
        self._last_error_hint = ""
        self._events: deque[dict[str, Any]] = deque(maxlen=15)

    def start(self, listen_port: int | None = None) -> int:
        with self._lock:
            if listen_port is not None:
                self._listen_port = listen_port
            if self._server is not None:
                return self._listen_port
            srv = _MonitorTCPServer(("0.0.0.0", self._listen_port), self)
            self._listen_port = int(srv.server_address[1])
            self._server = srv
            self._running = True
            self._thread = threading.Thread(target=srv.serve_forever, name="muse-proxy-mon", daemon=True)
            self._thread.start()
            return self._listen_port

    def stop(self) -> None:
        with self._lock:
            self._running = False
            srv = self._server
            self._server = None
        if srv is not None:
            srv.shutdown()
            srv.server_close()

    def running(self) -> bool:
        return self._running

    def set_upstream(self, upstream_port: int, upstream_host: str = "127.0.0.1") -> None:
        with self._lock:
            self._upstream_host = upstream_host or "127.0.0.1"
            self._upstream_port = max(0, min(65535, int(upstream_port)))

    def upstream(self) -> tuple[str, int]:
        with self._lock:
            return self._upstream_host, self._upstream_port

    def tunnel_scope(self):
        monitor = self

        class _Scope:
            def __enter__(self_inner):
                with monitor._lock:
                    monitor._active_tunnels += 1

            def __exit__(self_inner, exc_type, exc, tb):
                with monitor._lock:
                    monitor._active_tunnels = max(0, monitor._active_tunnels - 1)

        return _Scope()

    def add_bytes(self, tx: int, rx: int) -> None:
        with self._lock:
            self._bytes_tx += tx
            self._bytes_rx += rx

    def record_event(self, host: str, status: str, err: str) -> None:
        now = time.strftime("%H:%M:%S")
        with self._lock:
            self._total_requests += 1
            self._last_host = host
            self._last_status = status
            if err:
                self._last_error = err
                self._last_error_hint = _explain_proxy_error(err)
            else:
                self._last_error = ""
                self._last_error_hint = ""
            self._events.appendleft({
                "time": now,
                "host": host,
                "status": status,
                "error": err,
                "hint": _explain_proxy_error(err) if err else "",
            })

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return {
                "running": self._running,
                "listen_port": self._listen_port,
                "upstream_port": self._upstream_port,
                "active_tunnels": self._active_tunnels,
                "total_requests": self._total_requests,
                "bytes_tx": self._bytes_tx,
                "bytes_rx": self._bytes_rx,
                "last_host": self._last_host,
                "last_status": self._last_status,
                "last_error": self._last_error,
                "last_error_hint": self._last_error_hint,
                "events": list(self._events),
            }
