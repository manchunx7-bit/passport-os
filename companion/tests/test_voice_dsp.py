"""Wireless-mic conditioning: start-pop gate, high-pass, loss concealment and jitter buffer."""

from __future__ import annotations

import hmac
import math
from pathlib import Path
import struct
import sys
import threading
import unittest
from unittest.mock import MagicMock, Mock, patch

COMPANION_DIR = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(COMPANION_DIR))

from voice_dsp import JitterBuffer, SpeechAgc, VoiceConditioner, conceal_blocks  # noqa: E402
from voice_auth import VoiceSession  # noqa: E402
from voice_engine import ADPCM_BLOCK_SAMPLES, TYPE_AUDIO, TYPE_EVENT, TYPE_PING, VOICE_UDP_PORT, VoiceEngine  # noqa: E402
from voice_engine import _VirtualCableSink

SR = 16000


def _blocks(sig: list[int], n: int = 1600):
    for i in range(0, len(sig), n):
        yield sig[i : i + n]


def _measured_pop(total_ms: int = 600, tone_from_ms: int = 200, tone_amp: int = 3000) -> list[int]:
    """Shape recorded on the device: idle, ~35 ms pinned low, swing high, slow DC decay."""
    out: list[int] = []
    for i in range(SR * total_ms // 1000):
        t = i / SR
        ms = t * 1000
        if ms < 10:
            v = -1.0
        elif ms < 45:
            v = -32768.0
        elif ms < 52:
            v = 32767.0
        else:
            v = 17000.0 * math.exp(-(t - 0.052) / 0.12)
        if ms >= tone_from_ms:
            v += tone_amp * math.sin(2 * math.pi * 300 * t)
        out.append(max(-32768, min(32767, int(v))))
    return out


def _peak(x: list[int]) -> int:
    return max(abs(v) for v in x) if x else 0


class ConditionerTests(unittest.TestCase):
    def test_start_pop_is_muted_and_dc_removed_but_speech_kept(self) -> None:
        sig = _measured_pop()
        c = VoiceConditioner()
        out: list[int] = []
        for b in _blocks(sig):
            out.extend(c.process(b))
        self.assertEqual(len(out), len(sig))
        self.assertLess(_peak(out[: SR * 150 // 1000]), 1100)  # was 0 dBFS, now < -30 dBFS
        self.assertLessEqual(c.pop_muted_ms, 90)
        # 300 Hz "speech" after 200 ms passes at (nearly) full level, DC gone.
        seg = out[SR * 300 // 1000 :]
        self.assertGreater(_peak(seg), 3000 * 0.85)
        self.assertLess(_peak(seg), 3000 * 1.1)
        self.assertLess(abs(sum(seg) / len(seg)), 50)

    def test_no_pop_means_no_muting(self) -> None:
        sig = [int(4000 * math.sin(2 * math.pi * 400 * i / SR)) for i in range(SR // 2)]
        c = VoiceConditioner()
        out: list[int] = []
        for b in _blocks(sig):
            out.extend(c.process(b))
        self.assertEqual(c.pop_muted_ms, 0)
        self.assertGreater(_peak(out[: SR * 5 // 1000]), 2000)  # speech from the first ms survives

    def test_reset_starts_a_new_session(self) -> None:
        c = VoiceConditioner()
        for b in _blocks(_measured_pop(300)):
            c.process(b)
        c.reset()
        self.assertEqual(c.pop_muted_ms, 0)
        out = c.process([5000] * 1600)
        self.assertLess(_peak(out), 5000)  # HPF restarts from the first sample: no step click
        self.assertEqual(out[0], 0)


def _talk(level: float, noise: float, seconds: float = 6.0) -> list[int]:
    """Syllable-like 200 ms tone bursts with 200 ms pauses over steady noise."""
    import random
    rnd = random.Random(3)
    out = []
    for i in range(int(SR * seconds)):
        t = i / SR
        on = int(t / 0.2) % 2 == 0
        v = (level * math.sin(2 * math.pi * 220 * t) if on else 0.0) + rnd.gauss(0, noise)
        out.append(max(-32768, min(32767, int(v))))
    return out


def _frames_db(x: list[int], on: bool) -> float:
    sel = []
    for i in range(0, len(x) - 160, 160):
        t = i / SR
        if (int(t / 0.2) % 2 == 0) == on and (t % 0.2) > 0.03 and (t % 0.2) < 0.17:
            sel.extend(x[i : i + 160])
    e = sum(v * v for v in sel) / len(sel)
    return 10 * math.log10(e / 32768 ** 2)


class AgcTests(unittest.TestCase):
    def test_quiet_talker_is_raised_and_pauses_follow_without_pumping(self) -> None:
        agc = SpeechAgc()
        x = _talk(level=400, noise=20)  # speech ~ -41 dBFS, noise ~ -64 dBFS
        out = []
        for b in _blocks(x):
            out.extend(agc.process(b))
        self.assertEqual(len(out), len(x))
        self.assertGreater(agc.gain_db, 12)
        gained = _frames_db(out[SR * 3:], True) - _frames_db(x[SR * 3:], True)
        noise_gain = _frames_db(out[SR * 3:], False) - _frames_db(x[SR * 3:], False)
        self.assertGreater(gained, 12)
        self.assertLess(abs(gained - noise_gain), 2.0)  # same gain in pauses: no pumping

    def test_loud_talker_is_lowered_and_never_clips(self) -> None:
        agc = SpeechAgc()
        x = _talk(level=30000, noise=50)
        out = []
        for b in _blocks(x):
            out.extend(agc.process(b))
        self.assertLess(agc.gain_db, -3)
        self.assertLess(max(abs(v) for v in out), 32767)

    def test_noise_only_is_not_boosted(self) -> None:
        agc = SpeechAgc()
        import random
        rnd = random.Random(5)
        x = [int(rnd.gauss(0, 150)) for _ in range(SR * 5)]
        for b in _blocks(x):
            agc.process(b)
        self.assertLess(abs(agc.gain_db), 1.0)

    def test_disabled_is_bit_exact(self) -> None:
        agc = SpeechAgc()
        agc.enabled = False
        x = _talk(level=400, noise=20, seconds=1)
        self.assertEqual(agc.process(x), x)


class ConcealTests(unittest.TestCase):
    def test_conceal_fades_last_block_then_silence(self) -> None:
        last = [1000] * 1600
        out = conceal_blocks(last, 2, 1600)
        self.assertEqual(len(out), 3200)
        self.assertEqual(out[0], 1000)
        self.assertLess(abs(out[1599]), 5)
        self.assertEqual(set(out[1600:]), {0})
        self.assertEqual(conceal_blocks(None, 1, 1600), [0] * 1600)
        self.assertEqual(conceal_blocks(last, 0, 1600), [])


def _simulate(minutes: float, drift: float, stall_every: int, stall_ms: int, use_jb: bool) -> dict:
    """Device sends a 100 ms block per (100 ms / drift); every Nth block stalls in Wi-Fi.

    The consumer pulls 10 ms per 10 ms of wall time. Returns latency figures in ms.
    """
    rate = SR
    jb = JitterBuffer(rate)
    naive: list[int] = []
    jb.begin_session()
    period = 0.1 / drift
    t_end = minutes * 60
    arrivals = []
    k = 0
    while k * period < t_end:
        t_send = k * period
        delay = stall_ms / 1000.0 if (stall_every and k % stall_every == 0 and k) else 0.0
        arrivals.append(t_send + 0.005 + delay)
        k += 1
    # Blocks held back by a stall are released together (FIFO on the link).
    for i in range(1, len(arrivals)):
        arrivals[i] = max(arrivals[i], arrivals[i - 1])
    block = [100] * 1600
    ai = 0
    t = 0.0
    max_lat = 0.0
    lat_at_end = 0.0
    silence_ms = 0.0
    played_any = False
    while t < t_end:
        while ai < len(arrivals) and arrivals[ai] <= t:
            if use_jb:
                jb.push(block)
            else:
                naive.extend(block)
            ai += 1
        if use_jb:
            chunk = jb.pull(160)
            depth = jb.stats()["depth_ms"]
        else:
            chunk = naive[:160]
            del naive[:160]
            depth = len(naive) / 16.0
        if any(chunk):
            played_any = True
        elif played_any:
            silence_ms += 10
        if t > 5:
            max_lat = max(max_lat, depth)
        lat_at_end = depth
        t += 0.01
    return {"max": max_lat, "end": lat_at_end, "silence_ms": silence_ms, "stats": jb.stats()}


class JitterBufferTests(unittest.TestCase):
    def test_latency_stays_bounded_under_drift_and_bursts(self) -> None:
        # 0.2% fast device clock (pessimistic; crystals are ~0.01-0.05%) plus a
        # 270 ms delivery gap every 3 s, as measured on the device, for 10 minutes.
        new = _simulate(10, drift=1.002, stall_every=30, stall_ms=170, use_jb=True)
        old = _simulate(10, drift=1.002, stall_every=30, stall_ms=170, use_jb=False)
        self.assertGreater(old["end"], 1000)          # old path: backlog keeps growing (>1 s)
        self.assertLess(new["max"], 400)               # new path: bounded
        self.assertLess(new["end"], 350)
        self.assertLessEqual(new["stats"]["underruns"], 4)  # only while learning the jitter
        self.assertEqual(new["stats"]["dropped_ms"], 0)
        self.assertLess(new["silence_ms"], 400)

    def test_slow_device_clock_is_stretched_not_dropped_into_gaps(self) -> None:
        res = _simulate(10, drift=0.998, stall_every=0, stall_ms=0, use_jb=True)
        self.assertLess(res["max"], 250)
        self.assertEqual(res["stats"]["underruns"], 0)
        self.assertEqual(res["silence_ms"], 0)

    def test_prebuffer_and_tail_play_out(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        jb.push([7] * 800)  # 50 ms < 120 ms target: still waiting
        self.assertEqual(set(jb.pull(160)), {0})
        jb.push([7] * 1600)
        first = jb.pull(160)
        self.assertEqual(first[0], 0)      # 10 ms fade-in, no click
        self.assertEqual(first[-1], 6)
        jb.end_session()
        total = 0
        for _ in range(40):
            total += sum(1 for v in jb.pull(160) if v == 7)
        self.assertEqual(total, 2400 - 160)  # whole tail played, nothing lost at the end
        self.assertEqual(jb.stats()["underruns"], 0)

    def test_long_stall_burst_is_played_not_dropped(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        speech = [3000 if i % 2 else -3000 for i in range(1600)]
        for _ in range(3):
            jb.push(speech)
        for _ in range(30):
            jb.pull(160)
        for _ in range(9):  # 900 ms of speech arrives at once after a Wi-Fi stall
            jb.push(speech)
        self.assertEqual(jb.stats()["dropped_ms"], 0)
        pulls = 0
        while jb.stats()["depth_ms"] > 200 and pulls < 3000:
            jb.pull(160)
            pulls += 1
        self.assertLess(pulls * 10, 30000)  # backlog worked off within 30 s at 3% speed

    def test_running_dry_at_session_end_is_not_an_underrun(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        jb.push([5] * 3200)
        for _ in range(40):  # device stopped; voice.end not here yet
            jb.pull(160)
        jb.end_session()
        st = jb.stats()
        self.assertEqual(st["underruns"], 0)
        self.assertEqual(st["target_ms"], 120)
        # A real mid-session hole is still counted once audio resumes.
        jb.begin_session()
        jb.push([5] * 3200)
        for _ in range(30):
            jb.pull(160)
        jb.push([5] * 1600)
        self.assertEqual(jb.stats()["underruns"], 1)
        self.assertEqual(jb.stats()["target_ms"], 160)

    def test_underrun_fades_out_and_resume_fades_in(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        jb.push([8000] * 2400)
        played = []
        for _ in range(16):
            played.append(jb.pull(160))
        audio = [c for c in played if any(c)]
        self.assertTrue(audio)
        # First audible chunk ramps up from 0; no instant 8000 step.
        self.assertLess(abs(audio[0][0]), 100)
        # When the buffer runs dry the next chunk ramps down rather than cutting.
        after = jb.pull(160)
        self.assertLess(abs(after[-1]), 100)
        self.assertTrue(all(abs(after[i]) >= abs(after[i + 1]) for i in range(len(after) - 1)))
        self.assertEqual(set(jb.pull(160)), {0})

    def test_hard_limit_drops_old_backlog(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        jb.push([1] * SR)  # 1 s burst at once
        jb.push([1] * SR)
        jb.push([1] * SR)
        self.assertLessEqual(jb.stats()["depth_ms"], 120 + 2000)
        self.assertGreater(jb.stats()["dropped_ms"], 0)


class SilenceSkipTests(unittest.TestCase):
    def test_backlog_is_cut_in_pauses_not_in_speech(self) -> None:
        jb = JitterBuffer(SR)
        jb.begin_session()
        speech = [3000 if i % 2 else -3000 for i in range(1600)]
        quiet = [20 if i % 2 else -20 for i in range(1600)]
        for blk in (speech, quiet, quiet, quiet, speech, speech):  # 600 ms burst
            jb.push(blk)
        out = []
        for _ in range(60):
            out.extend(jb.pull(160))
        st = jb.stats()
        self.assertGreater(st["skipped_silence_ms"], 100)
        self.assertEqual(st["dropped_ms"], 0)
        loud = sum(1 for v in out if abs(v) == 3000)
        # All speech played (1% speed-up at most; first 10 ms is the fade-in).
        self.assertGreaterEqual(loud, 3 * 1600 * 0.98 - 160)


class _FakeSink:
    ready = True
    error = ""

    def __init__(self) -> None:
        self.writes: list[list[int]] = []
        self.sessions = 0
        self.ended = 0

    def write_samples(self, samples: list[int]) -> None:
        self.writes.append(list(samples))

    def begin_session(self) -> None:
        self.sessions += 1

    def end_session(self) -> None:
        self.ended += 1

    def stats(self) -> dict:
        return {}

    def close(self) -> None:
        pass


def _audio(seq: int, level: int = 1000) -> bytes:
    return bytes([seq, 0x80]) + struct.pack("<hBB", level, 10, 0) + b"\x00" * 800


class EngineIntegrationTests(unittest.TestCase):
    def _engine(self) -> tuple[VoiceEngine, _FakeSink]:
        eng = VoiceEngine()
        sink = _FakeSink()
        eng._sink = sink  # type: ignore[assignment]
        return eng, sink

    def test_configured_output_reconnects_when_driver_reports_it_again(self) -> None:
        devices = []
        output = Mock()
        output.query_devices.side_effect = lambda: list(devices)
        output.query_hostapis.return_value = [{"name": "MME"}]
        stream = MagicMock()
        output.RawOutputStream.return_value = stream
        writing = threading.Event()
        release = threading.Event()
        def write(_pcm):
            writing.set()
            release.wait(2)
        stream.__enter__.return_value.write.side_effect = write
        with patch.dict(sys.modules, sounddevice=output), patch("voice_engine.AUDIO_DEVICE_REFRESH_SEC", 0.01):
            sink = _VirtualCableSink("CABLE Input")
            try:
                self.assertFalse(sink.ready)
                devices.append({"name": "CABLE Input", "max_output_channels": 2, "hostapi": 0})
                self.assertTrue(writing.wait(2))
                self.assertTrue(sink.ready)
                self.assertEqual(sink.error, "")
            finally:
                sink.close()
                release.set()
                sink._thread.join(2)
                self.assertFalse(sink._thread.is_alive())

    def test_monitor_mode_releases_shortcut_and_never_types(self) -> None:
        engine, sink = self._engine()
        injector = engine._injector = Mock()
        start = json_line({"type": "voice.start", "source": "hw_ptt"})
        enter = json_line({"type": "key.action", "action": "enter"})
        stop = json_line({"type": "voice.end"})
        engine._handle_event(start)
        engine.update_config({"voice_mode": "monitor"})
        injector.start.assert_called_once()
        injector.stop.assert_called_once()
        for seq in (0, 1):
            engine._handle_event(start)
            engine._handle_event(enter)
            engine._handle_audio(_audio(seq))
            self.assertTrue(engine.snapshot()["recording"])
            engine._handle_event(stop)
        self.assertEqual(sink.writes, [])
        injector.click_enter.assert_not_called()
        injector.start.assert_called_once()
        injector.stop.assert_called_once()
        engine.update_config({"voice_mode": "cable"})
        engine._handle_event(start)
        engine._handle_audio(_audio(2))
        engine._handle_event(enter)
        engine._handle_event(stop)
        self.assertEqual(len(sink.writes), 1)
        self.assertEqual(injector.start.call_count, 2)
        self.assertEqual(injector.stop.call_count, 2)
        injector.click_enter.assert_called_once()

    def test_audio_recovers_after_timeout_only_for_the_outstanding_capture(self) -> None:
        for inject, event in ((True, "resume"), (False, "resume"), (True, "end"),
                              (True, "disconnect"), (True, "settings")):
            with self.subTest(inject=inject, event=event), patch("voice_engine.time.monotonic") as clock:
                session = VoiceSession("192.0.2.1", bytes(32), bytes(8), bytes(16), bytes(16))
                engine = VoiceEngine(voice_session=lambda: session)
                sink = engine._sink = _FakeSink()
                injector = engine._injector = Mock()
                clock.return_value = 100
                engine._sync_session(clock())
                peer = (session.ip, VOICE_UDP_PORT if inject else 49152)

                def send(kind, payload=b"", addr=peer):
                    body = bytes([kind]) + payload + (session.rx + 1).to_bytes(4, "little")
                    mac = hmac.digest(session.key, b"D" + body, "sha256")[:16]
                    engine._receive_voice(body + mac, addr)

                send(TYPE_EVENT, json_line({"type": "voice.start", "inject": inject,
                                            "source": "hw_ptt" if inject else "bg_mic"}))
                send(TYPE_AUDIO, _audio(0))
                for _ in range(7):
                    clock.return_value += 1
                    if inject and event != "disconnect":
                        send(TYPE_PING)
                    engine._sync_session(clock())
                self.assertFalse(engine.snapshot()["recording"])
                self.assertEqual(injector.stop.call_count, int(inject))
                if event == "end":
                    send(TYPE_EVENT, json_line({"type": "voice.end"}))
                if event == "settings":
                    engine.update_config({"inject_enabled": False})
                send(TYPE_AUDIO, _audio(1), (peer[0], peer[1] + 1))
                send(TYPE_AUDIO, b"")
                self.assertFalse(engine.snapshot()["recording"])
                send(TYPE_AUDIO, _audio(2))
                send(TYPE_AUDIO, _audio(3))
                self.assertEqual(engine.snapshot()["recording"], event == "resume")
                self.assertEqual(injector.start.call_count, int(inject) * (1 + (event == "resume")))
                if event == "resume":
                    self.assertEqual(engine.receiving_background_mic(session), not inject)
                    self.assertEqual(len(sink.writes[-1]), ADPCM_BLOCK_SAMPLES)
                send(TYPE_EVENT, json_line({"type": "voice.end"}))
                self.assertEqual(injector.start.call_count, injector.stop.call_count)

    def test_loss_is_concealed_and_late_packets_dropped(self) -> None:
        eng, sink = self._engine()
        eng._handle_event(json_line({"type": "voice.start", "audio": "ima_adpcm", "inject": False, "source": "bg_mic"}))
        self.assertEqual(sink.sessions, 1)
        for seq in (0, 1, 3):
            eng._handle_audio(_audio(seq))
        lens = [len(w) for w in sink.writes]
        self.assertEqual(lens, [1600, 1600, 1600, 1600])  # block 2 concealed before block 3
        eng._handle_audio(_audio(2))   # late
        eng._handle_audio(_audio(3))   # duplicate
        self.assertEqual(len(sink.writes), 4)
        snap = eng.snapshot()
        self.assertEqual(snap["concealed_blocks"], 1)
        self.assertEqual(snap["late_blocks"], 2)
        self.assertEqual(snap["packets_missed"], 1)
        eng._handle_audio(_audio(10))  # 6 lost: too long to fake, treated as a pause
        self.assertEqual([len(w) for w in sink.writes[4:]], [1600])
        eng._handle_event(json_line({"type": "voice.end"}))
        self.assertEqual(sink.ended, 1)

    def test_audio_after_long_pause_starts_new_session(self) -> None:
        eng, sink = self._engine()
        eng._handle_audio(_audio(0))
        eng._last_audio_ts -= 2.0
        eng._handle_audio(_audio(200))  # seq jump after a pause is not "loss"
        self.assertEqual(sink.sessions, 1)
        self.assertEqual(eng.snapshot()["concealed_blocks"], 0)
        self.assertEqual(ADPCM_BLOCK_SAMPLES, 1600)


def json_line(obj: dict) -> bytes:
    import json

    return (json.dumps(obj) + "\n").encode("utf-8")


if __name__ == "__main__":
    unittest.main()
