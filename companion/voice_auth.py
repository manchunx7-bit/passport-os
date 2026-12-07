"""Duplex voice packets bound to an authenticated control-channel lease."""
import hmac


class VoiceSession:
    def __init__(self, ip: str, pairing_key: bytes, nonce: bytes, challenge: bytes, salt: bytes):
        self.ip = ip
        self.salt = salt
        self.key = hmac.digest(pairing_key, b"PP-voice-v1" + nonce + challenge + salt, "sha256")
        self.tx = self.rx = 0

    # The engine serializes access to both counters.
    def seal(self, payload: bytes) -> bytes:
        self.tx += 1
        body = payload + self.tx.to_bytes(4, "little")
        return body + hmac.digest(self.key, b"P" + body, "sha256")[:16]

    def open(self, ip: str, packet: bytes) -> bytes:
        if ip != self.ip or len(packet) <= 20:
            return b""
        counter = int.from_bytes(packet[-20:-16], "little")
        if counter <= self.rx or not hmac.compare_digest(
                packet[-16:], hmac.digest(self.key, b"D" + packet[:-16], "sha256")[:16]):
            return b""
        self.rx = counter
        return packet[:-20]
