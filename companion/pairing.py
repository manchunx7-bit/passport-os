"""Companion UDP 33334 pairing and request signing (protocol v1, see main/companion_auth.h)."""

from __future__ import annotations

import base64
import hashlib
import hmac
import os
import struct
import sys
from typing import Any

ENVELOPE_MAGIC = 0xA5
CID_BYTES = 8
NONCE_BYTES = 8
MAC_BYTES = 16
HEADER_BYTES = 1 + CID_BYTES + NONCE_BYTES + 8 + MAC_BYTES  # 41

_P = 2**255 - 19
_A24 = 121665
_BASE = (9).to_bytes(32, "little")


def x25519(scalar: bytes, u_bytes: bytes) -> bytes:
    """RFC 7748 X25519 (Montgomery ladder). Not constant time; fine for a one-off pairing."""
    if len(scalar) != 32 or len(u_bytes) != 32:
        raise ValueError("x25519 expects 32-byte inputs")
    k = bytearray(scalar)
    k[0] &= 248
    k[31] &= 127
    k[31] |= 64
    k_int = int.from_bytes(k, "little")
    u = int.from_bytes(u_bytes, "little") & ((1 << 255) - 1)
    x1, x2, z2, x3, z3 = u, 1, 0, u, 1
    swap = 0
    for t in reversed(range(255)):
        bit = (k_int >> t) & 1
        swap ^= bit
        if swap:
            x2, x3, z2, z3 = x3, x2, z3, z2
        swap = bit
        a = (x2 + z2) % _P
        aa = a * a % _P
        b = (x2 - z2) % _P
        bb = b * b % _P
        e = (aa - bb) % _P
        c = (x3 + z3) % _P
        d = (x3 - z3) % _P
        da = d * a % _P
        cb = c * b % _P
        x3 = (da + cb) ** 2 % _P
        z3 = x1 * (da - cb) ** 2 % _P
        x2 = aa * bb % _P
        z2 = e * (aa + _A24 * e) % _P
    if swap:
        x2, x3, z2, z3 = x3, x2, z3, z2
    return (x2 * pow(z2, _P - 2, _P) % _P).to_bytes(32, "little")


def x25519_public(priv: bytes) -> bytes:
    return x25519(priv, _BASE)


def _hmac(key: bytes, *parts: bytes) -> bytes:
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


def derive_pairing(shared: bytes, code: str, cid: bytes, pc_pub: bytes, dev_pub: bytes) -> tuple[bytes, bytes, bytes]:
    """Returns (proof, key, confirm) exactly as companion_auth::derive_pairing."""
    code_b = code.encode("ascii")
    if len(code_b) != 6 or not code_b.isdigit():
        raise ValueError("pairing code must be 6 digits")
    if not any(shared):
        raise ValueError("all-zero X25519 shared secret (low-order peer key)")
    transcript = cid + pc_pub + dev_pub
    proof = _hmac(shared, b"PPv1-proof", code_b, transcript)
    key = _hmac(shared, b"PPv1-key", code_b, transcript)
    confirm = _hmac(key, b"PPv1-confirm", transcript)
    return proof, key, confirm


def build_envelope(key: bytes, cid: bytes, nonce: bytes, ctr: int, inner: bytes) -> bytes:
    header = struct.pack("<B8s8sQ", ENVELOPE_MAGIC, cid, nonce, ctr)
    mac = _hmac(key, b"PPv1-req", header, inner)[:MAC_BYTES]
    return header + mac + inner


def normalize_code(text: str) -> str:
    return "".join(ch for ch in str(text) if ch.isdigit())


# ---- key protection at rest ----

def _dpapi(data: bytes, protect: bool) -> bytes | None:
    if sys.platform != "win32":
        return None
    try:
        import ctypes
        from ctypes import wintypes

        class _Blob(ctypes.Structure):
            _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.POINTER(ctypes.c_char))]

        crypt32 = ctypes.windll.crypt32
        kernel32 = ctypes.windll.kernel32
        buf = ctypes.create_string_buffer(data, len(data))
        blob_in = _Blob(len(data), ctypes.cast(buf, ctypes.POINTER(ctypes.c_char)))
        blob_out = _Blob()
        fn = crypt32.CryptProtectData if protect else crypt32.CryptUnprotectData
        ok = fn(ctypes.byref(blob_in), None, None, None, None, 0x1, ctypes.byref(blob_out))  # UI_FORBIDDEN
        if not ok:
            return None
        try:
            return ctypes.string_at(blob_out.pbData, blob_out.cbData)
        finally:
            kernel32.LocalFree(blob_out.pbData)
    except Exception:
        return None


def seal_key(key: bytes) -> str:
    sealed = _dpapi(key, protect=True)
    if sealed is not None:
        return "dpapi:" + base64.b64encode(sealed).decode("ascii")
    return "raw:" + key.hex()


def unseal_key(text: str) -> bytes | None:
    try:
        if text.startswith("dpapi:"):
            out = _dpapi(base64.b64decode(text[6:]), protect=False)
        elif text.startswith("raw:"):
            out = bytes.fromhex(text[4:])
        else:
            return None
    except (ValueError, TypeError):
        return None
    return out if out and len(out) == 32 else None


class PairingStore:
    """Per-PC client id plus one key per device id, kept inside the studio config dict."""

    def __init__(self, cfg: dict[str, Any], save_cb=None) -> None:
        self._cfg = cfg
        self._save_cb = save_cb
        auth = cfg.setdefault("companion_auth", {})
        cid_hex = str(auth.get("client_id") or "")
        try:
            cid = bytes.fromhex(cid_hex)
        except ValueError:
            cid = b""
        if len(cid) != CID_BYTES:
            cid = os.urandom(CID_BYTES)
            auth["client_id"] = cid.hex()
            self._save()
        self.client_id = cid
        auth.setdefault("devices", {})
        self._cache: dict[str, bytes | None] = {}

    def _save(self) -> None:
        if self._save_cb:
            try:
                self._save_cb()
            except Exception:
                pass

    def _devices(self) -> dict[str, Any]:
        return self._cfg.setdefault("companion_auth", {}).setdefault("devices", {})

    def key_for(self, did: str) -> bytes | None:
        if not did:
            return None
        if did not in self._cache:
            entry = self._devices().get(did)
            self._cache[did] = unseal_key(str(entry.get("key") or "")) if isinstance(entry, dict) else None
        return self._cache[did]

    def remember(self, did: str, key: bytes) -> None:
        self._devices()[did] = {"key": seal_key(key)}
        self._cache[did] = bytes(key)
        self._save()

    def forget(self, did: str) -> None:
        self._cache[did] = None
        if self._devices().pop(did, None) is not None:
            self._save()
