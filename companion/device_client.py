"""UDP 33334 LAN sync client and optional serial screenshot capture for Passport OS."""

from __future__ import annotations

import hmac
import io
import json
import os
import socket
import struct
import sys
import threading
import time
import traceback
from contextlib import contextmanager
from typing import Any

from PIL import Image
from muse_hub import discover_lan_adapters
from pairing import (
    NONCE_BYTES,
    PairingStore,
    build_envelope,
    derive_pairing,
    normalize_code,
    x25519,
    x25519_public,
)
from voice_auth import VoiceSession
from portrait_encoder import decode_portrait_to_png

COMPANION_UDP_PORT = 33334
_AVATAR_MAGIC = 0xA1
_SCREEN_MAGIC = 0xA2
_AVATAR_PULL_MAGIC = 0xA3
_FLAG_FIRST = 0x01
_FLAG_LAST = 0x02
SCREEN_W = 240
SCREEN_H = 320
_CONTROL_OPS = {"app_open", "app_set_enabled", "settings_set", "xiaozhi_converse", "xiaozhi_end",
                "music_netease"}

# Errors the client fixes by itself (refresh nonce / counter) before retrying.
_RECOVERABLE_AUTH = {"stale_session", "replay"}
# Errors meaning this PC's key is no longer accepted by the device.
_LOST_PAIRING = {"unpaired", "bad_mac"}
# Replies are unsigned: only forget a key after repeated lost-pairing evidence.
_LOST_PAIRING_THRESHOLD = 3
_LOST_PAIRING_WINDOW_S = 60.0


def _parse_reply(data: bytes) -> dict[str, Any] | None:
    """Decodes a JSON reply; anything that is not a JSON object is ignored."""
    try:
        obj = json.loads(data.decode("utf-8", errors="replace"))
    except ValueError:
        return None
    return obj if isinstance(obj, dict) else None


def _as_int(value: Any, default: int) -> int:
    try:
        return int(value)
    except (TypeError, ValueError, OverflowError):
        return default


def _as_dict(value: Any) -> dict[str, Any]:
    return value if isinstance(value, dict) else {}


def _pc_name() -> str:
    try:
        raw = socket.gethostname()
    except OSError:
        raw = ""
    keep = "".join(ch for ch in raw if ch.isascii() and (ch.isalnum() or ch in "-_. "))
    return keep[:20] or "PC"


class DeviceClient:
    """Discovers Passport OS on UDP 33334, syncs state/Muse/tasks/profile, and mirrors screen.

    Firmware with companion auth (status carries "auth": 1) only answers signed
    envelopes after pairing; older firmware keeps the plain JSON protocol.
    """

    def __init__(self, port: int = COMPANION_UDP_PORT, pairing: PairingStore | None = None) -> None:
        self._port = port
        self._lock = threading.Lock()
        self._rpc_lock = threading.Lock()
        self._control_waiters = 0
        self._poll_wake = threading.Event()
        self._running = False
        self._thread: threading.Thread | None = None

        self._device_ip: str = ""
        self._last_seen_ts = 0.0
        self._next_id = 10
        self._frame_seq = 1

        self._view_peer: tuple[str, str] | None = None
        self._status: dict[str, Any] = {}
        self._muse: dict[str, Any] = {}
        self._reminders: dict[str, Any] = {"items": [], "rev": -1}
        self._lists: dict[str, Any] = {"lists": [], "active_list": None, "rev": -1}
        # Studio 当前查看/写入的清单;0 = 让固件自己选(第一个清单)。
        self._active_list_id: int = 0
        self._profile: dict[str, Any] = {}

        self._screen_rgb = bytearray(SCREEN_W * SCREEN_H * 3)
        self._last_screen_png: bytes | None = None
        self._last_screen_meta: dict[str, Any] = {}
        self._last_avatar_png: bytes | None = None

        self._last_rem_rev = -1
        self._last_list_rev = -1
        self._last_prof_ver = -1
        self._last_muse_rev = -1

        # Companion auth state.
        self._pairing = pairing
        self._auth_required = False
        self._did = ""
        self._nonce = b""
        self._known: bool | None = None
        self._device_pairing_open = False
        self._auth_error = ""
        self._lost_pairing_hits: list[float] = []
        self._ctr = time.time_ns() // 1000  # microseconds: stays fresh across PC restarts
        self._pending: dict[str, Any] | None = None
        self._voice_identity = None
        self._voice_challenge = os.urandom(16)
        self._voice_session: VoiceSession | None = None
        self._voice_until = 0.0
        self._voice_enabled = True
        self._voice_realtime = True
        self.status_listener = None  # callable(dict) after each successful status refresh

    # ---- lifecycle ----

    def start(self) -> None:
        with self._lock:
            if self._running:
                return
            self._running = True
            self._thread = threading.Thread(target=self._poll_loop, name="passport-udp-sync", daemon=True)
            self._thread.start()

    def stop(self) -> None:
        with self._lock:
            self._running = False

    @property
    def device_ip(self) -> str:
        with self._lock:
            return self._device_ip

    def online(self) -> bool:
        with self._lock:
            return bool(self._device_ip) and (time.monotonic() - self._last_seen_ts) < 6.0

    def _alloc_id(self) -> int:
        with self._lock:
            self._next_id += 1
            return self._next_id

    # ---- auth helpers ----

    def _key(self) -> bytes | None:
        if not self._pairing:
            return None
        with self._lock:
            did = self._did
        return self._pairing.key_for(did) if did else None

    def paired(self) -> bool:
        with self._lock:
            required = self._auth_required
        return (not required) or self._key() is not None

    def _note_auth_fields(self, resp: dict[str, Any]) -> None:
        if not resp.get("auth"):
            return
        with self._lock:
            self._auth_required = True
            did = str(resp.get("did") or "")
            if did:
                self._did = did
            try:
                nonce = bytes.fromhex(str(resp.get("dn") or ""))
            except ValueError:
                nonce = b""
            if len(nonce) == NONCE_BYTES:
                self._nonce = nonce
            if "known" in resp:
                self._known = bool(resp.get("known"))
            if "pairing" in resp:
                self._device_pairing_open = bool(resp.get("pairing"))

    def _wrap(self, inner: bytes) -> bytes:
        """Signs inner with a fresh counter when this PC holds a key for the device."""
        key = self._key()
        with self._lock:
            if not (self._auth_required and key and len(self._nonce) == NONCE_BYTES and self._pairing):
                return inner
            self._ctr += 1
            ctr = self._ctr
            nonce = self._nonce
        return build_envelope(key, self._pairing.client_id, nonce, ctr, inner)

    def _absorb_auth_error(self, resp: dict[str, Any]) -> bool:
        """Records auth fields from an error reply. True when a retry may now succeed."""
        if resp.get("ok") or not resp.get("auth"):
            return False
        self._note_auth_fields(resp)
        err = str(resp.get("error") or "")
        with self._lock:
            self._auth_error = err
        if err == "replay":
            try:
                floor = int.from_bytes(bytes.fromhex(str(resp.get("floor") or "")), "little")
            except ValueError:
                floor = 0
            with self._lock:
                if 0 < floor < (1 << 62):
                    self._ctr = max(self._ctr, floor + 1)
            return True
        if err == "stale_session":
            return True
        if err == "auth_required":
            return self._key() is not None  # we sent plain JSON but do hold a key
        if err in _LOST_PAIRING:
            now = time.monotonic()
            with self._lock:
                hits = [t for t in self._lost_pairing_hits if now - t < _LOST_PAIRING_WINDOW_S]
                hits.append(now)
                confirmed = len(hits) >= _LOST_PAIRING_THRESHOLD
                self._lost_pairing_hits = [] if confirmed else hits
                if not confirmed:
                    return False
                self._reset_voice_locked()
                did = self._did
                self._known = False
            if self._pairing and did:
                self._pairing.forget(did)
            return False
        return False

    def _note_auth_success(self) -> None:
        with self._lock:
            self._lost_pairing_hits = []

    @staticmethod
    def _auth_failure(resp: dict[str, Any]) -> dict[str, Any]:
        err = str(resp.get("error") or "")
        if err in _LOST_PAIRING or err == "auth_required":
            return {"ok": False, "error": "not_paired", "detail": err}
        return resp

    # ---- RPC ----

    @contextmanager
    def _rpc_turn(self, interactive: bool):
        if interactive:
            with self._lock:
                self._control_waiters += 1
        try:
            with self._rpc_lock:
                yield
        finally:
            if interactive:
                with self._lock:
                    self._control_waiters -= 1
                self._poll_wake.set()

    @contextmanager
    def _capture_turn(self, automatic: bool):
        acquired = self._rpc_lock.acquire(blocking=not automatic)
        try:
            yield acquired
        finally:
            if acquired:
                self._rpc_lock.release()

    def _capture_should_yield(self) -> bool:
        with self._lock:
            return self._control_waiters > 0 or self._status.get("screen_on") is False


    def rpc(
        self,
        op: str,
        params: dict[str, Any] | None = None,
        timeout: float = 1.2,
        retries: int = 2,
        target_ip: str | None = None,
    ) -> dict[str, Any]:
        ip = target_ip or self.device_ip
        if not ip:
            return {"ok": False, "error": "device_offline"}
        req_id = self._alloc_id()
        payload = {"id": req_id, "op": op}
        if params:
            payload.update(params)
        raw = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        plain = op in ("discover", "pair_begin", "pair_finish")
        if not plain and not self.paired():
            return {"ok": False, "error": "not_paired"}

        attempts = max(1, retries)
        auth_retries = 2
        last_auth: dict[str, Any] | None = None
        with self._rpc_turn(op in _CONTROL_OPS):
            i = 0
            while i < attempts:
                i += 1
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.settimeout(timeout)
                try:
                    sock.sendto(raw if plain else self._wrap(raw), (ip, self._port))
                    data, src = sock.recvfrom(4096)
                    resp = _parse_reply(data)
                    if resp is None or src != (ip, self._port) or resp.get("id") != req_id:
                        continue
                    with self._lock:
                        self._device_ip = src[0]
                        self._last_seen_ts = time.monotonic()
                    if not plain and not resp.get("ok") and resp.get("auth"):
                        last_auth = resp
                        if self._absorb_auth_error(resp) and auth_retries > 0:
                            auth_retries -= 1
                            i -= 1  # auth hiccups don't use up network retries
                            continue
                        return self._auth_failure(resp)
                    self._note_auth_fields(resp)
                    if not plain and resp.get("ok"):
                        self._note_auth_success()
                    if op == "settings_set" and resp.get("ok"):
                        with self._lock:
                            for key, kind in (("volume", int), ("brightness", int), ("timeout", int),
                                              ("theme", int), ("key_sound", bool), ("voice_tap", bool)):
                                if type(resp.get(key)) is kind:
                                    self._status[key] = resp[key]
                    if op == "app_set_enabled" and resp.get("ok") and "disabled_apps" in resp:
                        with self._lock:
                            self._status["disabled_apps"] = resp["disabled_apps"]
                    return resp
                except (OSError, ValueError):
                    pass
                finally:
                    sock.close()
        if last_auth is not None:
            return self._auth_failure(last_auth)
        return {"ok": False, "error": "timeout"}

    def discover_once(self, timeout: float = 1.6) -> bool:
        req_id = self._alloc_id()
        req: dict[str, Any] = {"id": req_id, "op": "discover", "epoch": int(time.time())}
        if self._pairing:
            req["cid"] = self._pairing.client_id.hex()
        raw = json.dumps(req).encode("utf-8")
        adapters = discover_lan_adapters()
        sockets: list[tuple[socket.socket, str]] = []

        for ad in adapters:
            ip = ad.get("ip")
            bcast = ad.get("broadcast") or "255.255.255.255"
            if not ip:
                continue
            try:
                s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
                s.bind((ip, 0))
                s.setblocking(False)
                sockets.append((s, bcast))
            except OSError:
                pass

        # Fallback generic broadcast socket if no bound adapter succeeded
        if not sockets:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            s.setblocking(False)
            sockets.append((s, "255.255.255.255"))

        import select

        try:
            deadline = time.monotonic() + timeout
            next_tx = 0.0
            raw_socks = [pair[0] for pair in sockets]
            while time.monotonic() < deadline:
                now = time.monotonic()
                if now >= next_tx:
                    next_tx = now + 0.35
                    for s, bcast in sockets:
                        for dst in {bcast, "255.255.255.255"}:
                            try:
                                s.sendto(raw, (dst, self._port))
                            except OSError:
                                pass
                wait = min(0.15, max(0.02, deadline - time.monotonic()))
                readable, _, _ = select.select(raw_socks, [], [], wait)
                for s in readable:
                    try:
                        data, src = s.recvfrom(4096)
                        resp = _parse_reply(data)
                        if resp and resp.get("ok") and resp.get("id") == req_id:
                            self._apply_status(src[0], resp)
                            return True
                    except (OSError, ValueError):
                        continue
            return False
        finally:
            for s, _ in sockets:
                try:
                    s.close()
                except OSError:
                    pass

    def _apply_status(self, src_ip: str, resp: dict[str, Any]) -> None:
        self._note_auth_fields(resp)
        # Unsigned discover replies on auth firmware carry no telemetry; keep the
        # last full status only while this PC is still paired.
        public_only = bool(resp.get("auth")) and "battery" not in resp
        with self._lock:
            refused_downgrade = False
            if not resp.get("auth"):
                if self._key_unlocked_absent():
                    self._auth_required = False  # firmware without companion auth (or rolled back)
                else:
                    # We hold a pairing key for this device: an unsigned reply without
                    # "auth" must not downgrade us to plaintext or replace our status.
                    refused_downgrade = True
            peer = ("paired", self._did or src_ip) if self._auth_required else ("legacy", src_ip)
            if peer != self._view_peer:
                # Revisions and item IDs belong to a device. Two units can both report revision 1.
                self._view_peer = peer
                self._status = {}
                self._reminders = {"items": [], "rev": -1}
                self._lists = {"lists": [], "active_list": None, "rev": -1}
                self._profile = {}
                self._muse = {}
                self._last_rem_rev = self._last_list_rev = self._last_prof_ver = self._last_muse_rev = -1
                self._last_screen_png = self._last_avatar_png = None
                self._last_screen_meta = {}
                self._pending = None
            self._device_ip = src_ip
            self._last_seen_ts = time.monotonic()
            if refused_downgrade:
                pass
            elif not public_only:
                self._status = resp
            elif self._key_unlocked_absent():
                self._status = {k: resp[k] for k in ("fw", "fw_locale", "ip") if k in resp}

    def _key_unlocked_absent(self) -> bool:
        # Called with self._lock held: inline the lookup without re-locking.
        if not self._pairing or not self._did:
            return True
        return self._pairing.key_for(self._did) is None

    def _reset_voice_locked(self) -> None:
        self._voice_session = None
        self._voice_identity = None
        self._voice_challenge = os.urandom(16)
        self._voice_until = 0.0

    def set_voice_enabled(self, enabled: bool) -> None:
        with self._lock:
            if self._voice_enabled != enabled:
                self._voice_enabled = enabled
                self._reset_voice_locked()

    def set_voice_realtime(self, enabled: bool) -> None:
        with self._lock:
            self._voice_realtime = enabled
        self._poll_wake.set()

    def _voice_identity_locked(self):
        return (self._device_ip, self._did, self._nonce) if self._auth_required and self._voice_enabled else None

    def voice_session(self) -> VoiceSession | None:
        with self._lock:
            if self._voice_session and (self._voice_identity != self._voice_identity_locked()
                                        or time.monotonic() >= self._voice_until):
                self._reset_voice_locked()
            return self._voice_session

    def select_list(self, list_id: int) -> dict[str, Any]:
        """切换 Studio 正在查看和写入的清单(list_id=0 让固件回落到第一个清单)。"""
        lid = max(0, int(list_id or 0))
        res = self.rpc("lists_get", {"list_id": lid} if lid else {}, timeout=1.0, retries=1)
        if res.get("ok"):
            with self._lock:
                self._active_list_id = lid
                self._lists = res
                self._last_list_rev = _as_int(res.get("rev", -1), -1)
        return res

    def refresh_all(self) -> None:
        if not self.device_ip:
            return
        if not self.paired():
            # Keep the link alive and learn whether the device still knows us.
            pub = self.rpc("discover", {"cid": self._pairing.client_id.hex()} if self._pairing else None,
                           timeout=0.9, retries=1)
            if pub.get("ok"):
                self._apply_status(self.device_ip, pub)
            return
        self.voice_session()  # expire before generating the next request
        with self._lock:
            identity = self._voice_identity_locked()
            challenge = self._voice_challenge
            realtime = self._voice_realtime
        params = {"epoch": int(time.time())}
        key = self._pairing.key_for(identity[1]) if self._pairing and identity and identity[1] else None
        if key and len(identity[2]) == NONCE_BYTES:
            params["voice_challenge"] = challenge.hex()
            params["voice_realtime"] = realtime
        st = self.rpc("status", params, timeout=0.9, retries=1)
        if not st.get("ok"):
            return
        self._apply_status(self.device_ip, st)
        with self._lock:
            peer = self._view_peer
        try:
            salt = bytes.fromhex(str(st.get("voice_salt", "")))
        except ValueError:
            salt = b""
        with self._lock:
            if challenge == self._voice_challenge and identity == self._voice_identity_locked():
                if key and "voice_challenge" in params and len(salt) == 16:
                    if self._voice_session and self._voice_session.salt != salt:
                        self._reset_voice_locked()  # re-negotiate with a fresh PC challenge
                    else:
                        if not self._voice_session:
                            self._voice_session = VoiceSession(identity[0], key, identity[2], challenge, salt)
                            self._voice_identity = identity
                        self._voice_until = time.monotonic() + 10.0
                elif self._voice_session:
                    self._reset_voice_locked()
        listener = self.status_listener
        if listener:
            try:
                listener(st)
            except Exception:
                pass

        rem_rev = _as_int(st.get("reminders_rev", -1), -1)
        list_rev = _as_int(st.get("lists_rev", -1), -1)
        prof_ver = _as_int(st.get("profile_ver", -1), -1)
        muse_rev = _as_int(_as_dict(st.get("muse")).get("reply_rev", -1), -1)

        if rem_rev != self._last_rem_rev or self._last_rem_rev < 0:
            r = self.rpc("reminders_list", {"epoch": int(time.time())}, timeout=0.9, retries=1)
            if r.get("ok"):
                with self._lock:
                    if self._view_peer != peer:
                        return
                    self._reminders = r
                    self._last_rem_rev = _as_int(r.get("rev", rem_rev), rem_rev)

        if list_rev != self._last_list_rev or _as_int(self._lists.get("rev", -1), -1) < 0:
            params = {"list_id": self._active_list_id} if self._active_list_id else {}
            l = self.rpc("lists_get", params, timeout=0.9, retries=1)
            if l.get("ok"):
                with self._lock:
                    if self._view_peer != peer:
                        return
                    self._lists = l
                    self._last_list_rev = _as_int(l.get("rev", list_rev), list_rev)

        if prof_ver != self._last_prof_ver or not self._profile:
            p = self.rpc("profile_get", timeout=0.9, retries=1)
            if p.get("ok"):
                with self._lock:
                    if self._view_peer != peer:
                        return
                    self._profile = p
                    self._last_prof_ver = _as_int(p.get("version", prof_ver), prof_ver)

        # Always refresh Muse stage lightly or on reply revision change
        m_stage = _as_dict(st.get("muse")).get("stage")
        if muse_rev != self._last_muse_rev or not self._muse or m_stage != self._muse.get("stage"):
            m = self.rpc("muse_get", timeout=0.9, retries=1)
            if m.get("ok"):
                with self._lock:
                    if self._view_peer != peer:
                        return
                    self._muse = m
                    self._last_muse_rev = _as_int(m.get("reply_rev", muse_rev), muse_rev)

    # ---- pairing ----

    def pair_begin(self) -> dict[str, Any]:
        if not self._pairing:
            return {"ok": False, "error": "pairing_unavailable"}
        if not self.device_ip:
            return {"ok": False, "error": "device_offline"}
        with self._lock:
            did = self._did
        priv = os.urandom(32)
        pub = x25519_public(priv)
        res = self.rpc("pair_begin", {
            "cid": self._pairing.client_id.hex(),
            "pub": pub.hex(),
            "name": _pc_name(),
        }, timeout=2.5, retries=2)
        if not res.get("ok"):
            return {k: res[k] for k in ("ok", "error", "retry_after") if k in res}
        try:
            dev_pub = bytes.fromhex(str(res.get("pub") or ""))
        except ValueError:
            dev_pub = b""
        if len(dev_pub) != 32:
            return {"ok": False, "error": "bad_reply"}
        ttl = _as_int(res.get("ttl") or 60, 60)
        with self._lock:
            self._pending = {
                "priv": priv, "pub": pub, "dev_pub": dev_pub, "did": did,
                "expires": time.monotonic() + ttl,
            }
            self._auth_error = ""
        return {"ok": True, "ttl": ttl}

    def pair_finish(self, code: str) -> dict[str, Any]:
        code = normalize_code(code)
        if len(code) != 6:
            return {"ok": False, "error": "bad_format"}
        with self._lock:
            pending = dict(self._pending) if self._pending else None
        if not pending or not self._pairing:
            return {"ok": False, "error": "no_pairing"}
        if time.monotonic() > pending["expires"]:
            with self._lock:
                self._pending = None
            return {"ok": False, "error": "expired"}
        shared = x25519(pending["priv"], pending["dev_pub"])
        try:
            proof, key, confirm = derive_pairing(shared, code, self._pairing.client_id, pending["pub"], pending["dev_pub"])
        except ValueError:
            with self._lock:
                self._pending = None
            return {"ok": False, "error": "bad_reply"}
        res = self.rpc("pair_finish", {"cid": self._pairing.client_id.hex(), "proof": proof.hex()},
                       timeout=2.0, retries=2)
        did = pending["did"]
        if res.get("ok"):
            try:
                got = bytes.fromhex(str(res.get("confirm") or ""))
            except ValueError:
                got = b""
            if not hmac.compare_digest(got, confirm):
                return {"ok": False, "error": "confirm_mismatch"}
            return self._adopt_key(did, key)
        if res.get("error") in ("no_pairing", "timeout"):
            # The first try may have succeeded with its reply lost: test the key.
            self._pairing.remember(did, key)
            probe = self.rpc("status", {"epoch": int(time.time())}, timeout=1.0, retries=1)
            if probe.get("ok"):
                return self._adopt_key(did, key)
            self._pairing.forget(did)
        if res.get("error") == "bad_code" and int(res.get("left") or 0) <= 0:
            with self._lock:
                self._pending = None
        return {k: res[k] for k in ("ok", "error", "left") if k in res}

    def _adopt_key(self, did: str, key: bytes) -> dict[str, Any]:
        assert self._pairing is not None
        self._pairing.remember(did, key)
        with self._lock:
            self._reset_voice_locked()
            self._pending = None
            self._known = True
            self._auth_error = ""
            self._last_rem_rev = self._last_list_rev = self._last_prof_ver = self._last_muse_rev = -1
        self.refresh_all()
        return {"ok": True}

    def unpair(self) -> dict[str, Any]:
        res = self.rpc("unpair", timeout=1.2, retries=2) if self._key() else {"ok": True}
        with self._lock:
            self._reset_voice_locked()
            did = self._did
            self._known = False
        if self._pairing and did:
            self._pairing.forget(did)
        # The local key is dropped either way; the device slot is also freed by
        # "restore defaults" or when three newer PCs pair.
        return {"ok": True} if res.get("ok") else {"ok": False, "error": res.get("error") or "unpair_failed"}

    def auth_snapshot(self) -> dict[str, Any]:
        has_key = self._key() is not None
        with self._lock:
            pending = self._pending
            left = max(0, int(pending["expires"] - time.monotonic())) if pending else 0
            return {
                "required": self._auth_required,
                "paired": (not self._auth_required) or has_key,
                "known": self._known,
                "did": self._did if self._auth_required else "",
                "pairing_left": left,
                "device_pairing_open": self._device_pairing_open,
                "last_error": self._auth_error,
            }

    # ---- bulk transfers ----

    def upload_avatar(self, blob: bytes, chunk_size: int = 1024) -> dict[str, Any]:
        ip = self.device_ip
        if not ip:
            return {"ok": False, "error": "device_offline"}
        if not self.paired():
            return {"ok": False, "error": "not_paired"}
        total = len(blob)
        seq = 0
        offset = 0
        with self._rpc_lock:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.settimeout(1.2)
            try:
                while offset < total:
                    chunk = blob[offset : offset + chunk_size]
                    first = offset == 0
                    last = (offset + len(chunk)) >= total
                    flags = (_FLAG_FIRST if first else 0) | (_FLAG_LAST if last else 0)
                    pkt = struct.pack("<BBHIH", _AVATAR_MAGIC, flags, seq, total, len(chunk)) + chunk
                    acked = False
                    last_err = "timeout"
                    for _ in range(4):
                        try:
                            sock.sendto(self._wrap(pkt), (ip, self._port))
                            data, _ = sock.recvfrom(1024)
                            ack = _parse_reply(data)
                            if ack is None:
                                last_err = "bad_reply"
                                continue
                            if ack.get("ok") and ack.get("avatar_seq") == seq:
                                self._note_auth_success()
                                acked = True
                                break
                            if ack.get("auth") and not ack.get("ok"):
                                if self._absorb_auth_error(ack):
                                    continue
                                return self._auth_failure(ack)
                            last_err = str(ack.get("error") or "chunk_rejected")
                        except (OSError, ValueError) as exc:
                            last_err = str(exc)
                    if not acked:
                        return {"ok": False, "error": last_err}
                    offset += len(chunk)
                    seq += 1
            finally:
                sock.close()
        self.refresh_all()
        self._last_avatar_png = None
        return {"ok": True, "bytes": total, "chunks": seq}

    def capture_wifi_screen(
        self, timeout: float = 5.0, target_ip: str | None = None, *, automatic: bool = False
    ) -> tuple[bytes | None, dict[str, Any]]:
        """Capture real 240x320 LVGL screen frame over Wi-Fi UDP 33334."""
        ip = target_ip or self.device_ip
        if not ip:
            return None, {"ok": False, "error": "device_offline"}
        if not self.paired():
            return None, {"ok": False, "error": "not_paired"}

        if automatic and self._capture_should_yield():
            return None, {"ok": False, "error": "capture_yielded"}
        t0 = time.perf_counter()
        for _attempt in range(3):
            req_id = self._alloc_id()
            with self._lock:
                self._frame_seq = (self._frame_seq % 250) + 1
                fid = self._frame_seq
            raw_req = json.dumps({"id": req_id, "op": "screen_capture", "frame_id": fid,
                                  "automatic": automatic}).encode("utf-8")
            rx_packets, ack, frame_buf = self._capture_frame(ip, raw_req, req_id, fid, timeout, automatic)
            if rx_packets == 0 and ack and ack.get("auth") and not ack.get("ok"):
                if self._absorb_auth_error(ack):
                    continue
                return None, self._auth_failure(ack)
            break

        expected = int((ack or {}).get("packets") or 160)
        # 只收到零星几个包时必须判定失败:frame_buf 是用上一帧初始化的,
        # 缺的部分会保留旧画面,合成出来的 PNG 看着"正常"其实是上一屏。
        if rx_packets == 0 or rx_packets < expected * 0.6:
            return None, {
                "ok": False,
                "error": (ack or {}).get("error") or "capture_incomplete",
                "packets": rx_packets,
                "expected": expected,
            }
        if (ack or {}).get("error") == "capture_yielded":
            return None, {"ok": False, "error": "capture_yielded"}

        img = Image.frombytes("RGB", (SCREEN_W, SCREEN_H), bytes(frame_buf))
        out = io.BytesIO()
        img.save(out, format="PNG")
        png = out.getvalue()
        meta = {
            "ok": bool(ack and ack.get("ok", True)) or rx_packets >= 120,
            "packets": rx_packets,
            "expected": int((ack or {}).get("packets") or 160),
            "elapsed_ms": round((time.perf_counter() - t0) * 1000.0, 1),
            "screen_on": bool((ack or {}).get("screen_on", True)),
        }
        with self._lock:
            self._screen_rgb = frame_buf
            self._last_screen_png = png
            self._last_screen_meta = meta
        return png, meta

    def _capture_frame(
        self, ip: str, raw_req: bytes, req_id: int, fid: int, timeout: float, automatic: bool = False
    ) -> tuple[int, dict[str, Any] | None, bytearray]:
        rx_packets = 0
        ack: dict[str, Any] | None = None
        frame_buf = bytearray(self._screen_rgb)
        with self._capture_turn(automatic) as acquired:
            if not acquired or (automatic and self._capture_should_yield()):
                return 0, {"error": "capture_yielded"}, frame_buf
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            try:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 262144)
            except OSError:
                pass
            sock.settimeout(0.05 if automatic else 0.35)
            try:
                sock.sendto(self._wrap(raw_req), (ip, self._port))
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    if automatic and self._capture_should_yield():
                        return 0, {"error": "capture_yielded"}, frame_buf
                    try:
                        data, src = sock.recvfrom(4096)
                    except socket.timeout:
                        if ack is not None:
                            break
                        continue
                    except OSError:
                        break
                    if not data:
                        continue
                    if data[0] == _SCREEN_MAGIC and len(data) >= 5:
                        _, pkt_fid, y0, rows = struct.unpack("<BBHB", data[:5])
                        need = rows * SCREEN_W * 2
                        if pkt_fid == fid and y0 + rows <= SCREEN_H and len(data) >= 5 + need:
                            px_data = data[5 : 5 + need]
                            dst_off = y0 * SCREEN_W * 3
                            for j in range(0, need, 2):
                                val = px_data[j] | (px_data[j + 1] << 8)
                                frame_buf[dst_off] = ((val >> 11) & 0x1F) * 255 // 31
                                frame_buf[dst_off + 1] = ((val >> 5) & 0x3F) * 255 // 63
                                frame_buf[dst_off + 2] = (val & 0x1F) * 255 // 31
                                dst_off += 3
                            rx_packets += 1
                    elif data[0] == ord("{"):
                        resp = _parse_reply(data)
                        if resp is None:
                            continue
                        if resp.get("id") == req_id:
                            ack = resp
                            with self._lock:
                                self._device_ip = src[0]
                                self._last_seen_ts = time.monotonic()
                            if not resp.get("ok"):
                                break
                            # Drain any remaining trailing strips briefly before converting
                            sock.settimeout(0.04)
            finally:
                sock.close()
        return rx_packets, ack, frame_buf

    def cached_screen(self) -> tuple[bytes | None, dict[str, Any]]:
        with self._lock:
            return self._last_screen_png, dict(self._last_screen_meta)

    def pull_avatar(self, timeout: float = 2.5, target_ip: str | None = None) -> bytes | None:
        """Pull saved portrait blob from Passport SPIFFS over UDP 33334 and decode to PNG."""
        ip = target_ip or self.device_ip
        if not ip or not self.paired():
            return None
        for _attempt in range(3):
            req_id = self._alloc_id()
            raw_req = json.dumps({"id": req_id, "op": "avatar_pull"}).encode("utf-8")
            chunks, expected_total, ack = self._pull_avatar_chunks(ip, raw_req, req_id, timeout)
            if not chunks and ack and ack.get("auth") and not ack.get("ok") and self._absorb_auth_error(ack):
                continue
            break
        if ack is not None and ack.get("ok") and not ack.get("has_avatar", True):
            return None
        if not chunks:
            return None
        blob = b"".join(chunks[k] for k in sorted(chunks))
        if expected_total and len(blob) != expected_total:
            return None
        png = decode_portrait_to_png(blob)
        with self._lock:
            self._last_avatar_png = png
        return png

    def _pull_avatar_chunks(
        self, ip: str, raw_req: bytes, req_id: int, timeout: float
    ) -> tuple[dict[int, bytes], int, dict[str, Any] | None]:
        chunks: dict[int, bytes] = {}
        expected_total = 0
        ack: dict[str, Any] | None = None
        with self._rpc_lock:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            try:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 131072)
            except OSError:
                pass
            sock.settimeout(0.35)
            try:
                sock.sendto(self._wrap(raw_req), (ip, self._port))
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    try:
                        data, _ = sock.recvfrom(4096)
                    except socket.timeout:
                        if ack is not None:
                            break
                        continue
                    except OSError:
                        break
                    if not data:
                        continue
                    if data[0] == _AVATAR_PULL_MAGIC and len(data) >= 9:
                        _, seq, total, pay_len = struct.unpack("<BHIH", data[:9])
                        if len(data) >= 9 + pay_len:
                            expected_total = total
                            chunks[seq] = data[9 : 9 + pay_len]
                    elif data[0] == ord("{"):
                        resp = _parse_reply(data)
                        if resp is None:
                            continue
                        if resp.get("id") == req_id:
                            ack = resp
                            if not resp.get("ok") or not resp.get("has_avatar", True):
                                break
                            sock.settimeout(0.05)
            finally:
                sock.close()
        return chunks, expected_total, ack

    def cached_avatar(self) -> bytes | None:
        with self._lock:
            return self._last_avatar_png

    def snapshot(self) -> dict[str, Any]:
        auth = self.auth_snapshot()
        with self._lock:
            return {
                "online": bool(self._device_ip) and (time.monotonic() - self._last_seen_ts) < 6.0,
                "ip": self._device_ip,
                "status": dict(self._status),
                "muse": dict(self._muse),
                "reminders": dict(self._reminders),
                "lists": dict(self._lists),
                "profile": dict(self._profile),
                "auth": auth,
            }

    def _poll_loop(self) -> None:
        while self._running:
            try:
                self._poll_once()
            except Exception:
                # One malformed LAN packet must not kill the sync thread.
                print("passport-udp-sync: poll error\n" + traceback.format_exc(), file=sys.stderr)
                time.sleep(1.0)

    def _poll_once(self) -> None:
        if not self.online():
            self.discover_once(timeout=0.7)
            time.sleep(1.5)
        else:
            self._poll_wake.clear()
            self.refresh_all()
            with self._lock:
                xiaozhi_active = self._status.get("app") == 3 or self._status.get("xiaozhi_can_end")
                sleeping = self._status.get("screen_on") is False and not self._status.get("bg_mic")
            self._poll_wake.wait(0.45 if xiaozhi_active else 2.4 if sleeping else 1.2)


def capture_serial_screenshot() -> tuple[bytes | None, str]:
    """Optional USB-Serial screenshot capture (`'p'` command -> 240x320 PNG)."""
    try:
        import serial
        import serial.tools.list_ports
    except Exception as exc:
        return None, f"pyserial 不可用: {exc}"

    ports = sorted(serial.tools.list_ports.comports(), key=lambda p: p.device)
    if not ports:
        return None, "未检测到串口设备，请在手机端直接看设备或接入 USB 线后重试"

    last_err = "未收到截图数据"
    for p in ports:
        try:
            ser = serial.Serial(p.device, 115200, timeout=0.5)
        except OSError as exc:
            last_err = f"{p.device}: {exc}"
            continue
        try:
            ser.reset_input_buffer()
            ser.write(b"p\n")
            lines_hex: dict[int, bytes] = {}
            deadline = time.time() + 5.0
            while time.time() < deadline:
                raw = ser.readline().decode("utf-8", errors="ignore").strip()
                if not raw:
                    continue
                if raw.startswith("--SHOT-BEGIN"):
                    lines_hex.clear()
                elif raw.startswith("--SHOT-END"):
                    break
                elif raw.startswith("H:"):
                    parts = raw.split(":", 2)
                    if len(parts) == 3 and parts[1].isdigit():
                        try:
                            lines_hex[int(parts[1])] = bytes.fromhex(parts[2])
                        except ValueError:
                            pass
            if len(lines_hex) >= 1200:
                blob = b"".join(lines_hex[i] for i in sorted(lines_hex))
                if len(blob) >= SCREEN_W * SCREEN_H * 2:
                    rgb = bytearray(SCREEN_W * SCREEN_H * 3)
                    off = 0
                    for j in range(0, SCREEN_W * SCREEN_H * 2, 2):
                        val = blob[j] | (blob[j + 1] << 8)
                        rgb[off] = ((val >> 11) & 0x1F) * 255 // 31
                        rgb[off + 1] = ((val >> 5) & 0x3F) * 255 // 63
                        rgb[off + 2] = (val & 0x1F) * 255 // 31
                        off += 3
                    img = Image.frombytes("RGB", (SCREEN_W, SCREEN_H), bytes(rgb))
                    buf = io.BytesIO()
                    img.save(buf, format="PNG")
                    return buf.getvalue(), f"已从 {p.device} 截取 240×320 实机画面"
        except Exception as exc:
            last_err = f"{p.device}: {exc}"
        finally:
            ser.close()
    return None, last_err
