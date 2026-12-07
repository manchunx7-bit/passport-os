"""Host checks for Passport OS Companion UDP 33334 firmware module and desktop tests."""

from __future__ import annotations

from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent
COMPANION_CC = (ROOT / "main" / "companion_api.cc").read_text(encoding="utf-8")
COMPANION_H = (ROOT / "main" / "companion_api.h").read_text(encoding="utf-8")
BG_MIC_CC = (ROOT / "main" / "companion_bg_mic.cc").read_text(encoding="utf-8")
OVERLAY_H = (ROOT / "main" / "launcher" / "system_overlay.h").read_text(encoding="utf-8")
MAIN_CC = (ROOT / "main" / "main.cc").read_text(encoding="utf-8")
CMAKE = (ROOT / "main" / "CMakeLists.txt").read_text(encoding="utf-8")
AUTH_CC = (ROOT / "main" / "companion_auth.cc").read_text(encoding="utf-8")
SETTINGS_CC = (ROOT / "main" / "launcher" / "settings.cc").read_text(encoding="utf-8")


def main() -> None:
    assert "COMPANION_UDP_PORT 33334" in COMPANION_H
    assert '"companion_api.cc"' in CMAKE
    assert '"companion_bg_mic.cc"' in CMAKE
    assert "system_overlay_mic_badge" in OVERLAY_H
    assert '#include "companion_api.h"' in MAIN_CC
    assert "companion_api_poll();" in MAIN_CC

    # Verify zero large static buffers and MSG_PEEK zero-idle-malloc guard
    assert "MSG_PEEK | MSG_DONTWAIT" in COMPANION_CC
    assert "kAvatarMagic = 0xA1" in COMPANION_CC
    for op in (
        '"discover"',
        '"settings_set"',
        '"app_open"',
        '"app_set_enabled"',
        '"xiaozhi_converse"',
        '"xiaozhi_end"',
        '"muse_get"',
        '"muse_proxy_set"',
        '"reminders_list"',
        '"reminder_create"',
        '"reminder_change"',
        '"lists_get"',
        '"list_item_add"',
        '"list_item_set"',
        '"list_item_remove"',
        '"pomodoro"',
        '"profile_get"',
        '"profile_set"',
        '"screen_capture"',
        '"avatar_pull"',
        '"bg_mic"',
    ):
        assert op in COMPANION_CC, f"missing companion RPC op {op}"

    # Pairing gate: unsigned packets may only discover and pair; signed
    # envelopes are verified before any handler or PC-peer bookkeeping runs.
    assert '"companion_auth.cc"' in CMAKE and '"companion_auth_port.cc"' in CMAKE
    for op in ('"pair_begin"', '"pair_finish"', '"unpair"', '"auth_required"'):
        assert op in COMPANION_CC, f"missing auth op {op}"
    unsigned_branch = COMPANION_CC.split("if (slot < 0) {", 1)[1].split("bg_mic_note_pc_peer", 1)[0]
    assert "handle_public_discover" in unsigned_branch
    assert "handle_bg_mic" not in unsigned_branch and "handle_screen_capture" not in unsigned_branch
    poll = COMPANION_CC.split("void companion_api_poll(void)", 1)[1]
    assert "companion_auth::kEnvelopeMagic" in poll
    assert "handle_avatar_chunk" not in poll, "raw avatar chunks must not bypass the envelope"
    envelope = COMPANION_CC.split("void handle_envelope(", 1)[1].split("\n}\n", 1)[0]
    assert envelope.index("companion_auth::verify") < envelope.index("handle_avatar_chunk")
    public_discover = COMPANION_CC.split("void handle_public_discover(", 1)[1].split("\n}\n", 1)[0]
    for leaked in ("ssid", "battery", "maybe_sync_epoch", "muse"):
        assert leaked not in public_discover, f"unsigned discover leaks {leaked}"
    assert "companion_auth::clear_all()" in SETTINGS_CC

    # Verify no static multi-kilobyte arrays in companion_api.cc or companion_bg_mic.cc
    for src in (COMPANION_CC, BG_MIC_CC, AUTH_CC):
        large_static = re.findall(r"static\s+\w+\s+\w+\[(\d+)\]", src)
        for size in large_static:
            assert int(size) <= 64, f"unexpected static array of {size} elements"

    print("test_companion_api: PASS")


if __name__ == "__main__":
    main()
