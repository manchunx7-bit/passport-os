"""Desktop pet: state machine, renderer and voice level hook-up (no OS window needed)."""

from __future__ import annotations

from pathlib import Path
import math
import sys
import time
import unittest
from unittest import mock

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))

from desktop_pet import (  # noqa: E402
    TREAT_EVERY_KEYS, TREAT_MAX, DesktopPet, PetBrain, _overlay_command, extract_hardware_mood, is_fullscreen_app, level_from_dbfs,
)
import pet_sim  # noqa: E402
from pet_sim import CatSim  # noqa: E402
from voice_engine import VoiceEngine  # noqa: E402


def run(brain: PetBrain, t0: float, t1: float, voice=False, level=0.0, dt=1 / 30):
    out = []
    t = t0
    while t < t1:
        out.append(brain.tick(t, voice, level))
        t += dt
    return out


class BrainTests(unittest.TestCase):
    def test_voice_pops_up_listens_then_waves_bye(self) -> None:
        b = PetBrain(seed=1)
        self.assertIsNone(b.tick(0.0, False, 0.0))
        first = b.tick(1.0, True, 0.8)
        self.assertEqual(first["mode"], "listen")
        self.assertLess(first["pop"], 10)  # popping in
        frames = run(b, 1.0, 2.0, voice=True, level=0.9)
        self.assertEqual(set(frames[0]) , {"mode", "pop", "bob", "blink", "mouth", "paws", "tail", "waves", "key",
                                           "wave_hand", "twitch", "keyboard"})
        self.assertTrue(len({f["tail"] for f in frames}) > 1)  # tail sways
        self.assertEqual(b.phase, "active")
        self.assertTrue(any(f["mouth"] >= 3 for f in frames))
        self.assertTrue(any(f["waves"] >= 2 for f in frames))
        quiet = run(b, 2.0, 2.5, voice=True, level=0.0)
        self.assertEqual(quiet[-1]["mouth"], 0)  # closes when you pause
        after = run(b, 2.5, 2.5 + PetBrain.VOICE_LINGER_S + 0.2)
        self.assertEqual(b.phase, "bye")
        self.assertEqual(after[-1]["mode"], "bye")
        run(b, 4.0, 4.0 + PetBrain.BYE_S + 0.2)
        self.assertEqual(b.phase, "hidden")
        self.assertIsNone(b.tick(10.0, False, 0.0))

    def test_typing_needs_a_burst_and_paws_alternate(self) -> None:
        b = PetBrain(seed=2)
        b.key_pressed(0.0)
        b.key_pressed(0.5)
        self.assertIsNone(b.tick(0.6, False, 0.0))  # two keys: maybe a shortcut, stay hidden
        b.key_pressed(0.9)
        f = b.tick(0.95, False, 0.0)
        self.assertEqual(f["mode"], "type")
        paws = set()
        t = 1.0
        for _ in range(6):
            b.key_pressed(t)
            paws.add(b.tick(t + 0.03, False, 0.0)["paws"])
            t += 0.25
        self.assertEqual(paws, {1, 2})
        last = run(b, t, t + PetBrain.TYPE_LINGER_S + 0.2)
        self.assertEqual(b.phase, "bye")
        self.assertEqual(last[-1]["keyboard"], 1)  # says bye from behind the keyboard

    def test_voice_wins_over_typing_and_switches_are_respected(self) -> None:
        b = PetBrain(seed=3)
        for t in (0.0, 0.2, 0.4):
            b.key_pressed(t)
        self.assertEqual(b.tick(0.5, True, 0.5)["mode"], "listen")
        off = PetBrain(on_voice=False, on_typing=False, seed=4)
        for t in (0.0, 0.1, 0.2, 0.3):
            off.key_pressed(t)
        self.assertIsNone(off.tick(0.4, True, 1.0))

    def test_coming_back_during_goodbye(self) -> None:
        b = PetBrain(seed=5)
        run(b, 0.0, 0.5, voice=True, level=0.5)
        run(b, 0.5, 0.5 + PetBrain.VOICE_LINGER_S + 0.1)
        self.assertEqual(b.phase, "bye")
        f = b.tick(2.0, True, 0.5)
        self.assertEqual(f["mode"], "listen")
        self.assertIn(b.phase, ("enter", "active"))


def _speak(sim: CatSim, t0: float, t1: float, phase: str = "active", talking=True, dt=1 / 60):
    t = t0
    while t < t1:
        lvl = (0.25 + 0.65 * max(0.0, math.sin(t * 2 * math.pi * 4.5))) if talking else 0.0
        sim.update(t, dt, phase, "listen", 0.0, lvl)
        t += dt
    return t


class CatSimTests(unittest.TestCase):
    def test_voice_fills_bubble_then_pauses_then_sends(self) -> None:
        sim = CatSim(seed=1)
        sim.update(0.0, 1 / 60, "enter", "listen", 0.0, 0.0)
        t = _speak(sim, 0.0, 2.5)
        self.assertGreater(sim.bubble, 0.9)
        self.assertGreaterEqual(len(sim.words), 6)  # ~a word per syllable
        self.assertGreater(sim.mic_glow, 0)
        landed = [w for w in sim.words if t - w.born > 0.6]
        for w in landed:
            x, y, sc = sim.word_pos(w, t)
            self.assertEqual(sc, 1.0)
            self.assertGreaterEqual(x - w.w / 2, pet_sim.BUBBLE_X)
            self.assertLessEqual(x + w.w / 2, pet_sim.BUBBLE_X + pet_sim.BUBBLE_W)
        t = _speak(sim, t, t + 1.2, talking=False)
        self.assertGreater(sim.thinking, 0.5)  # "..." while you pause
        n_words = len(sim.words)
        sim.update(t, 1 / 60, "active", "type", 0.0, 0.0)  # voice ended
        self.assertGreaterEqual(sim.send_progress(t), 0.0)
        self.assertEqual(len(sim.words), n_words)
        tt = t
        while tt < t + CatSim.SEND_S + 0.1:
            tt += 1 / 60
            sim.update(tt, 1 / 60, "active", "type", 0.0, 0.0)
        self.assertEqual(sim.words, [])
        self.assertLess(sim.send_progress(tt), 0)
        self.assertTrue(any(p["kind"] == "star" for p in sim.particles))

    def test_long_talk_scrolls_instead_of_growing_forever(self) -> None:
        sim = CatSim(seed=2)
        _speak(sim, 0.0, 12.0)
        self.assertLessEqual(sim.bubble_height(), pet_sim.BUBBLE_PAD * 2 + pet_sim.MAX_LINES * pet_sim.LINE_H)
        self.assertGreater(sim.scroll_target, 0)

    def test_lip_sync_and_reactions_follow_level(self) -> None:
        sim = CatSim(seed=3)
        t = 0.0
        for _ in range(40):
            sim.update(t, 1 / 60, "active", "listen", 0.0, 0.95)
            t += 1 / 60
        self.assertGreater(sim.mouth, 0.7)
        self.assertGreater(sim.ear_perk, 0.6)
        self.assertGreater(sim.surprise, 0.3)  # loud -> wide eyes, puffed fur
        for _ in range(60):
            sim.update(t, 1 / 60, "active", "listen", 0.0, 0.0)
            t += 1 / 60
        self.assertLess(sim.mouth, 0.05)

    def test_key_strikes_hit_keys_on_the_paws_side(self) -> None:
        sim = CatSim(seed=4)
        t = 0.0
        for _ in range(30):
            sim.update(t, 1 / 60, "active", "type", 0.0, 0.0)
            t += 1 / 60
        sides = set()
        for _ in range(8):
            sim.key(t)
            paw = sim.last_key_paw
            idx = max(sim.pressed, key=sim.pressed.get)
            kx, ky = pet_sim.key_center(idx)
            if idx != len(pet_sim.KEYS) - 1:
                self.assertEqual(kx < pet_sim.KB_CX, paw == 0)
            sides.add(paw)
            for _ in range(5):
                t += 1 / 60
                sim.update(t, 1 / 60, "active", "type", 0.0, 0.0)
            p = sim.paws[paw]
            self.assertLess(math.hypot(p.x - kx, p.y - (ky - 3)), 14)  # paw reached the key
        self.assertEqual(sides, {0, 1})
        self.assertTrue(any(p["kind"] == "spark" for p in sim.particles) or sim.pressed)
        self.assertGreater(sim.hunch, 0)

    def test_hidden_resets(self) -> None:
        sim = CatSim(seed=5)
        _speak(sim, 0.0, 1.0)
        sim.update(1.1, 1 / 60, "hidden", "idle", 1.1, 0.0)
        self.assertEqual(sim.words, [])
        self.assertEqual(sim.rise, 1.0)


@unittest.skipUnless(sys.platform == "win32", "GDI+ painter is Windows only")
class PainterTests(unittest.TestCase):
    def test_paints_transparent_background_and_mirrors(self) -> None:
        from pet_gdip import Canvas
        from pet_paint import CatPainter

        sim = CatSim(seed=6)
        _speak(sim, 0.0, 1.5)
        cv = Canvas(340, 300)
        painter = CatPainter(cv)
        painter.paint(sim, 1.5)
        img = cv.to_pil()
        self.assertEqual(img.getpixel((2, 298))[3], 0)  # bottom-left corner stays clear
        self.assertEqual(img.getpixel((int(pet_sim.CX), int(pet_sim.HEAD_Y)))[3], 255)  # head is solid
        self.assertGreater(img.getpixel((int(pet_sim.BUBBLE_X + 20), int(pet_sim.BUBBLE_Y + 3)))[3], 200)  # bubble
        painter.mirror = True
        painter.paint(sim, 1.5)
        flipped = cv.to_pil()
        self.assertEqual(flipped.getpixel((int(340 - pet_sim.CX), int(pet_sim.HEAD_Y)))[3], 255)
        self.assertEqual(img.getpixel((int(340 - pet_sim.CX), int(pet_sim.HEAD_Y)))[3], 0)
        self.assertEqual(flipped.getpixel((int(pet_sim.CX), int(pet_sim.HEAD_Y)))[3], 0)  # cat moved to the left


class IntegrationTests(unittest.TestCase):
    def test_config_and_preview_script(self) -> None:
        pet = DesktopPet(lambda: (False, 0.0), {"corner": "left", "bogus": 1})
        self.assertEqual(pet.config["corner"], "left")
        self.assertNotIn("bogus", pet.config)
        cfg = pet.update_config({"on_typing": False, "corner": "middle"})
        self.assertFalse(cfg["on_typing"])
        self.assertEqual(cfg["corner"], "left")
        self.assertFalse(pet.brain.on_typing)
        pet.update_config({"on_typing": True})
        now = time.monotonic()
        self.assertIsNone(pet._preview_input(now))
        pet.preview()
        active, level = pet._preview_input(now + 0.5)
        self.assertTrue(active)
        self.assertGreater(level, 0)
        self.assertEqual(pet._preview_input(now + 2.0), (True, 0.0))  # the pause: bubble shows "..."
        self.assertEqual(pet._preview_input(now + 6.0)[0], False)  # then the typing demo

    def test_voice_engine_envelope_drives_lip_sync(self) -> None:
        from unittest.mock import patch
        eng = VoiceEngine()
        self.assertEqual(eng.live_level(), (False, 0.0))
        eng._recording = True
        speech = [int(5000 * math.sin(2 * math.pi * 300 * i / 16000)) for i in range(1600)]  # ~-19 dBFS RMS
        with patch("voice_engine.decode_adpcm_block", return_value=speech):
            eng._handle_audio(bytes([1, 0x80]) + bytes(804))
        self.assertEqual(len(eng._env), 5)  # five 20 ms points per 100 ms block
        time.sleep(0.12)
        speaking, level = eng.live_level()
        self.assertTrue(speaking)
        self.assertGreater(level, 0.3)
        eng._env.clear()
        self.assertEqual(eng.live_level(), (True, 0.0))

    def test_extended_3d_config_and_hardware_mood(self) -> None:
        saved: list[dict] = []
        pet = DesktopPet(
            lambda: (False, 0.0),
            {"character": "xiaozhi", "display_mode": "peek", "scale": 9.9, "custom_pos": [120, 240], "idle_fidgets": False},
            on_config_change=lambda c: saved.append(c),
        )
        self.assertEqual(pet.config["character"], "xiaozhi")
        self.assertEqual(pet.config["cat_skin"], "calico")
        self.assertEqual(pet.config["display_mode"], "peek")
        self.assertEqual(pet.config["scale"], 1.4)
        self.assertEqual(pet.config["custom_pos"], [120, 240])

        cfg = pet.update_config({"character": "bogus", "cat_skin": "ginger", "scale": 0.2, "corner": "left", "click_through": True, "idle_fidgets": True}, notify=True)
        self.assertEqual(cfg["character"], "xiaozhi")
        self.assertEqual(cfg["cat_skin"], "ginger")
        cfg_bad_skin = pet.update_config({"cat_skin": "neon_purple"}, notify=False)
        self.assertEqual(cfg_bad_skin["cat_skin"], "ginger")
        self.assertEqual(cfg_bad_skin["skins"]["rongrong"], "ginger")
        self.assertEqual(cfg["scale"], 0.7)
        self.assertEqual(cfg["corner"], "left")
        self.assertTrue(cfg["idle_fidgets"])
        self.assertIsNone(cfg["custom_pos"])
        self.assertTrue(cfg["click_through"])
        self.assertEqual(len(saved), 1)

        # Multi-IP roster, per-character skin & custom pet name sanitization
        for cid, sk in (
            ("shiba", "black"), ("rabbit", "cocoa"), ("penguin", "plum"), ("xiaozhi", "snow"),
            ("redpanda", "matcha"), ("duck", "butter"), ("ghost", "taro"),
        ):
            c_upd = pet.update_config({"character": cid, "skin": sk, "pet_name": f"  \x07测试_{cid}_超长名字超过十六字符  "}, notify=False)
            self.assertEqual(c_upd["character"], cid)
            self.assertEqual(c_upd["skins"][cid], sk)
            self.assertLessEqual(len(c_upd["pet_names"][cid]), 16)
            self.assertNotIn("\x07", c_upd["pet_names"][cid])
        c_clr = pet.update_config({"character": "shiba", "pet_name": "   "}, notify=False)
        self.assertNotIn("shiba", c_clr["pet_names"])

        # Legacy removed characters fall back gracefully to rongrong
        for legacy in ("frog", "otter"):
            legacy_pet = DesktopPet(lambda: (False, 0.0), {"character": legacy})
            self.assertEqual(legacy_pet.config["character"], "rongrong")

        pet.on_key(100.0, vk=0x46, down=True)
        pet.on_key(100.05, vk=0x46, down=False)
        keys, acts = pet._pop_inputs()
        vk_events = pet._pop_vk_events()
        self.assertEqual(keys, 1)
        self.assertEqual(vk_events, [{"vk": 0x46, "down": True}, {"vk": 0x46, "down": False}])
        self.assertEqual(acts, [])

        self.assertTrue(pet.trigger_action("pet"))
        self.assertTrue(pet.trigger_action("laugh"))
        self.assertFalse(pet.trigger_action("signature"))  # 2D fallback
        pet.renderer_mode = "3d"
        self.assertTrue(pet.trigger_action("signature"))
        self.assertTrue(pet.trigger_action("trick"))
        self.assertTrue(pet.trigger_action("firefly"))
        pet.set_privacy(True)
        self.assertFalse(pet.trigger_action("signature"))
        self.assertFalse(pet.trigger_action("trick"))
        self.assertFalse(pet.trigger_action("firefly"))
        pet.set_privacy(False)
        self.assertFalse(pet.trigger_action("unknown_action"))
        keys, acts = pet._pop_inputs()
        self.assertEqual(keys, 0)
        self.assertEqual(acts, ["pet", "laugh", "signature", "trick", "firefly"])

        # Double-click action config validation & open_settings callback
        self.assertEqual(pet.config["double_click_action"], "trick")
        pet.update_config({"double_click_action": "feed"})
        self.assertEqual(pet.config["double_click_action"], "feed")
        pet.update_config({"double_click_action": "invalid_opt"})
        self.assertEqual(pet.config["double_click_action"], "feed")
        opened = []
        pet.set_open_settings_cb(lambda: opened.append(True))
        self.assertIsNotNone(pet._on_open_settings)
        pet._on_open_settings()
        self.assertEqual(opened, [True])

        # Overlay magnetic edge snapping & flick-to-peek logic
        from pet_overlay import compute_menu_window_rect, snap_overlay_pos
        wa = (0, 0, 1920, 1040)
        self.assertEqual(snap_overlay_pos(24, 710, 420, 320, wa, vx=0.0), (8, 720, "left", False, True))
        self.assertEqual(snap_overlay_pos(1476, 710, 420, 320, wa, vx=0.0), (1492, 720, "right", False, True))
        self.assertEqual(snap_overlay_pos(55, 500, 420, 320, wa, vx=-3.2), (8, 500, "left", True, False))
        self.assertEqual(snap_overlay_pos(1440, 500, 420, 320, wa, vx=3.2), (1492, 500, "right", True, False))
        self.assertEqual(snap_overlay_pos(700, 400, 420, 320, wa, vx=0.0), (700, 400, None, False, False))

        # Expanded menu overlay window preserves exact pet offset and clamps to work area
        self.assertEqual(
            compute_menu_window_rect(700, 500, 294, 224, 448, 456, wa),
            (623, 268, 448, 456, 77, 232),
        )
        # Near right/bottom edge
        wx, wy, ww, wh, ox, oy = compute_menu_window_rect(1492, 720, 420, 320, 448, 456, wa)
        self.assertEqual((wx, wy, ww, wh, ox, oy), (1472, 584, 448, 456, 20, 136))
        self.assertEqual((wx + ox, wy + oy), (1492, 720))
        # Near left/top edge
        wx, wy, ww, wh, ox, oy = compute_menu_window_rect(4, 10, 315, 240, 448, 456, wa)
        self.assertEqual((wx, wy, ww, wh, ox, oy), (0, 0, 448, 456, 4, 10))
        self.assertEqual((wx + ox, wy + oy), (4, 10))
        # Large pet scale (> min menu size) keeps pet dimensions
        self.assertEqual(
            compute_menu_window_rect(100, 100, 588, 464, 448, 456, wa),
            (100, 100, 588, 464, 0, 0),
        )

        self.assertEqual(extract_hardware_mood(None)["hw_mode"], "offline")
        self.assertEqual(extract_hardware_mood({"online": True, "status": {"app": 13, "battery": 80}})["hw_mode"], "media")
        self.assertEqual(extract_hardware_mood({"online": True, "status": {"app": 12, "battery": 80}})["hw_mode"], "pomodoro")
        self.assertEqual(extract_hardware_mood({"online": True, "status": {"app": 6, "battery": 15, "charging": False}})["hw_mode"], "low_battery")
        self.assertEqual(extract_hardware_mood({"online": True, "status": {"app": 6, "battery": 15, "charging": True}})["hw_mode"], "charging")
        self.assertEqual(extract_hardware_mood({"online": True, "status": {"app": 6, "battery": 90}})["hw_mode"], "normal")

    def test_overlay_ipc_is_pure_ascii_json(self) -> None:
        import io
        import json
        from desktop_pet import _Win3DOverlayBridge
        import pet_overlay

        pet = DesktopPet(lambda: (False, 0.0))
        bridge = _Win3DOverlayBridge(pet)
        bridge.proc = mock.Mock(stdin=io.StringIO(), poll=lambda: None)
        bridge._send({"type": "state", "config": {"character": "shiba", "pet_names": {"shiba": "小柴犬"}}})
        line = bridge._out_q.get_nowait()
        self.assertTrue(line.isascii(), f"Expected pure ASCII JSON, got: {line!r}")
        self.assertEqual(json.loads(line)["config"]["pet_names"]["shiba"], "小柴犬")

        buf = io.StringIO()
        with mock.patch.object(sys, "stdout", buf):
            pet_overlay._emit({"type": "config_patch", "patch": {"pet_name": "啵啵鸭"}})
        out = buf.getvalue()
        self.assertTrue(out.isascii(), f"Expected pure ASCII stdout JSON, got: {out!r}")
        self.assertEqual(json.loads(out)["patch"]["pet_name"], "啵啵鸭")

    @unittest.skipUnless(sys.platform == "win32", "Windows-only 3D overlay bridge")
    def test_win3d_overlay_bridge_run_switches_character_without_nameerror(self) -> None:
        import io
        import json
        from desktop_pet import _Win3DOverlayBridge

        pet = DesktopPet(lambda: (False, 0.0), {"hotkey": False, "on_typing": False})
        sent_lines: list[str] = []

        class _FakeStdin:
            def write(self, data: str) -> int:
                sent_lines.append(data)
                if '"duck"' in data:
                    pet._stop.set()
                return len(data)

            def flush(self) -> None:
                pass

        class _FakeProc:
            def __init__(self, *args, **kwargs) -> None:
                self.stdin = _FakeStdin()
                self.stdout = io.StringIO('{"type": "ready"}\n')
                self._rc: int | None = None

            def poll(self) -> int | None:
                return self._rc

            def wait(self, timeout: float | None = None) -> int:
                self._rc = 0
                return 0

            def kill(self) -> None:
                self._rc = -9

        pet.update_config({"character": "duck", "pet_names": {"duck": "啵啵鸭"}})
        bridge = _Win3DOverlayBridge(pet)
        with (
            mock.patch("desktop_pet._overlay_command", return_value=["fake-overlay"]),
            mock.patch("desktop_pet.subprocess.Popen", side_effect=_FakeProc),
        ):
            ok = bridge.run()
        self.assertTrue(ok)
        self.assertEqual(pet.renderer_mode, "3d")
        self.assertEqual(pet.error, "")
        duck_lines = [ln for ln in sent_lines if '"duck"' in ln]
        self.assertTrue(duck_lines, f"Expected duck config line in stdin: {sent_lines!r}")
        for ln in duck_lines:
            self.assertTrue(ln.isascii(), f"Expected pure ASCII JSON, got: {ln!r}")
            self.assertEqual(json.loads(ln)["config"]["pet_names"]["duck"], "啵啵鸭")

    def test_keycap_modifiers_apply_only_to_current_key_down(self) -> None:
        pet = DesktopPet(lambda: (False, 0.0))
        pet.on_key(1.0, 0x41, shift=True, caps=True)
        pet.on_key(1.1, 0x41, False, shift=True, caps=True)
        pet.on_key(1.2, 0x31, shift=True)
        pet.on_key(1.3, 0x42, caps=True)
        pet.on_key(1.4, 0x43, shift=True, shortcut=True)
        pet.on_key(1.5, 0x44)
        self.assertEqual(pet._pop_vk_events(), [
            {"vk": 0x41, "down": True, "shift": True, "caps": True},
            {"vk": 0x41, "down": False}, {"vk": 0x31, "down": True, "shift": True},
            {"vk": 0x42, "down": True, "caps": True}, {"vk": 0x43, "down": True, "shortcut": True},
            {"vk": 0x44, "down": True},
        ])

    def test_disabling_typing_or_entering_privacy_discards_pending_keycaps(self) -> None:
        pet = DesktopPet(lambda: (False, 0.0))
        for setting in ("enabled", "on_typing"):
            pet.on_key(1.0, 0x41, shift=True)
            pet.update_config({setting: False})
            pet.on_key(1.1, 0x42)
            pet.on_key(1.2, 0x42, False)
            pet.update_config({setting: True})
            self.assertEqual(pet._pop_inputs(), (0, []))
            self.assertEqual(pet._pop_vk_events(), [])
        pet.on_key(2.0, 0x43, caps=True)
        pet.set_privacy(True)
        pet.on_key(2.1, 0x44)
        pet.set_privacy(False)
        self.assertEqual(pet._pop_inputs(), (0, []))
        self.assertEqual(pet._pop_vk_events(), [])

    def test_toggle_hotkey_privacy_and_fullscreen_switches(self) -> None:
        saved: list[dict] = []
        pet = DesktopPet(lambda: (False, 0.0), {"hotkey": False, "privacy_guard": 1}, on_config_change=saved.append)
        self.assertFalse(pet.config["hotkey"])
        self.assertTrue(pet.config["privacy_guard"])
        self.assertTrue(pet.config["fullscreen_hide"])
        self.assertFalse(pet.toggle_enabled())
        self.assertFalse(pet.config["enabled"])
        self.assertTrue(pet.toggle_enabled())
        self.assertEqual([c["enabled"] for c in saved], [False, True])

        # Password field: no key codes, no pulses, nothing queued
        pet.set_privacy(True)
        pet.on_key(10.0, vk=0x41, down=True)
        pet.on_key(10.05, vk=0x41, down=False)
        self.assertEqual(pet._pop_inputs(), (0, []))
        self.assertEqual(pet._pop_vk_events(), [])
        pet.set_privacy(False)
        pet.on_key(11.0, vk=0x41, down=True)
        self.assertEqual(pet._pop_vk_events(), [{"vk": 0x41, "down": True}])
        # Guard switched off -> privacy can never latch on
        pet.update_config({"privacy_guard": False})
        pet.set_privacy(True)
        self.assertFalse(pet.privacy)

        mon = (0, 0, 1920, 1080)
        self.assertTrue(is_fullscreen_app((0, 0, 1920, 1080), mon, "UnityWndClass", False))
        self.assertTrue(is_fullscreen_app((-8, -8, 1928, 1088), mon, "Chrome_WidgetWin_1", False))
        self.assertFalse(is_fullscreen_app((0, 0, 1920, 1040), mon, "Chrome_WidgetWin_1", False))   # taskbar visible
        self.assertFalse(is_fullscreen_app((-8, -8, 1928, 1088), mon, "Notepad", True))             # maximized window
        self.assertFalse(is_fullscreen_app((0, 0, 1920, 1080), mon, "WorkerW", False))              # desktop itself
        self.assertFalse(is_fullscreen_app((1920, 0, 3840, 1080), mon, "UnityWndClass", False))     # other monitor

    def test_treat_jar_fills_from_real_keys_and_feeding_empties_it(self) -> None:
        saved: list[dict] = []
        pet = DesktopPet(lambda: (False, 0.0), {"treats": 99}, on_config_change=saved.append)
        self.assertEqual(pet.config["treats"], TREAT_MAX)
        pet.update_config({"treats": "bad"})
        self.assertEqual(pet.config["treats"], TREAT_MAX)
        pet.update_config({"treats": 0})
        self.assertFalse(pet.feed())
        self.assertFalse(pet.trigger_action("feed"))

        t = 0.0
        for _ in range(TREAT_EVERY_KEYS - 1):
            t += 0.01
            pet.on_key(t, vk=0x41, down=True)
        self.assertEqual(pet.config["treats"], 0)
        self.assertEqual(pet.treat_keys_left(), 1)
        pet.on_key(t + 0.01, vk=0x41, down=True)
        self.assertEqual(pet.config["treats"], 1)
        self.assertEqual(pet.treat_keys_left(), TREAT_EVERY_KEYS)
        _, acts = pet._pop_inputs()
        self.assertEqual(acts, ["treat_earned"])
        self.assertEqual(saved, [])          # never persisted from inside the keyboard hook ...
        pet._flush_notify()
        self.assertEqual(saved[-1]["treats"], 1)   # ... but by the pet loop

        # Preview's fake typing does not earn treats
        pet.preview()
        for i in range(TREAT_EVERY_KEYS):
            pet.on_key(time.monotonic(), vk=0x41, down=True)
        self.assertEqual(pet.config["treats"], 1)
        pet._preview_until = 0.0

        self.assertTrue(pet.trigger_action("feed"))
        self.assertEqual(pet.config["treats"], 0)
        _, acts = pet._pop_inputs()
        self.assertEqual(acts, ["eat"])
        self.assertEqual(saved[-1]["treats"], 0)
        snap = pet.snapshot()
        self.assertEqual(snap["treats"], 0)
        self.assertEqual(snap["hotkey"], "Ctrl+Alt+P")

    def test_overlay_command_switches_between_script_and_frozen_flag(self) -> None:
        unfrozen = _overlay_command("http://127.0.0.1:9000/pet")
        self.assertIsNotNone(unfrozen)
        self.assertTrue(unfrozen[1].endswith("pet_overlay.py"))
        with mock.patch.object(sys, "frozen", True, create=True):
            frozen = _overlay_command("http://127.0.0.1:9000/pet")
        self.assertEqual(frozen, [sys.executable, "--pet-overlay", "--url", "http://127.0.0.1:9000/pet"])


if __name__ == "__main__":
    unittest.main()
