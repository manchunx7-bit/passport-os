/**
 * PetAudio — Synthesized gentle Web Audio feedback for Rongrong 3D & Xiaozhi 3D.
 * Zero external audio assets required; all sounds are soft, rate-limited, and toggleable.
 */

import { CHARACTER_ORDER } from './pet_characters.js';

export class PetAudio {
  constructor() {
    this.enabled = true;
    this.character = 'rongrong';
    this._ctx = null;
    this._last = new Map();
  }

  setEnabled(on) {
    this.enabled = Boolean(on);
  }

  setCharacter(id) {
    this.character = CHARACTER_ORDER.includes(id) ? id : 'rongrong';
  }

  _ensureCtx() {
    if (!this.enabled) return null;
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return null;
    if (!this._ctx) {
      try {
        this._ctx = new AC();
      } catch (_) {
        return null;
      }
    }
    if (this._ctx.state === 'suspended') {
      this._ctx.resume().catch(() => {});
    }
    return this._ctx.state === 'running' ? this._ctx : null;
  }

  unlock() {
    this._ensureCtx();
  }

  _cool(tag, minGapMs) {
    const now = performance.now();
    const prev = this._last.get(tag) || 0;
    if (now - prev < minGapMs) return false;
    this._last.set(tag, now);
    return true;
  }

  _tone(freq0, freq1, dur, gainPeak, type = 'sine', delay = 0) {
    const ctx = this._ensureCtx();
    if (!ctx) return;
    const t0 = ctx.currentTime + delay;
    const osc = ctx.createOscillator();
    const gain = ctx.createGain();
    osc.type = type;
    osc.frequency.setValueAtTime(freq0, t0);
    if (freq1 !== freq0) {
      osc.frequency.exponentialRampToValueAtTime(Math.max(20, freq1), t0 + dur);
    }
    gain.gain.setValueAtTime(0.0001, t0);
    gain.gain.exponentialRampToValueAtTime(Math.max(0.0002, gainPeak), t0 + Math.min(0.015, dur * 0.25));
    gain.gain.exponentialRampToValueAtTime(0.0001, t0 + dur);
    osc.connect(gain);
    gain.connect(ctx.destination);
    osc.start(t0);
    osc.stop(t0 + dur + 0.02);
  }

  purr() {
    if (!this._cool('purr', 650)) return;
    const ctx = this._ensureCtx();
    if (!ctx) return;
    if (this.character === 'xiaozhi') {
      this._tone(520, 680, 0.09, 0.028, 'triangle', 0);
      this._tone(680, 860, 0.10, 0.024, 'triangle', 0.075);
      return;
    }
    if (this.character === 'shiba') {
      // Gentle cheerful puppy double-yip!
      this._tone(390, 620, 0.065, 0.026, 'triangle', 0);
      this._tone(430, 720, 0.075, 0.022, 'triangle', 0.09);
      return;
    }
    if (this.character === 'rabbit' || this.character === 'penguin') {
      const pitch = { rabbit: 640, penguin: 380 }[this.character];
      this._tone(pitch, pitch * 1.28, 0.08, 0.021);
      this._tone(pitch * 1.15, pitch, 0.095, 0.018, 'sine', 0.10);
      return;
    }
    // 25 Hz gentle modulated purr rumble
    const t0 = ctx.currentTime;
    const osc = ctx.createOscillator();
    const lfo = ctx.createOscillator();
    const lfoGain = ctx.createGain();
    const master = ctx.createGain();
    osc.type = 'triangle';
    osc.frequency.setValueAtTime(52, t0);
    lfo.frequency.setValueAtTime(24.5, t0);
    lfoGain.gain.setValueAtTime(0.014, t0);
    master.gain.setValueAtTime(0.0001, t0);
    master.gain.linearRampToValueAtTime(0.026, t0 + 0.08);
    master.gain.linearRampToValueAtTime(0.0001, t0 + 0.55);
    lfo.connect(lfoGain);
    lfoGain.connect(master.gain);
    osc.connect(master);
    master.connect(ctx.destination);
    osc.start(t0);
    lfo.start(t0);
    osc.stop(t0 + 0.58);
    lfo.stop(t0 + 0.58);
  }

  boop() {
    if (!this._cool('boop', 260)) return;
    if (this.character === 'xiaozhi') {
      this._tone(640, 460, 0.07, 0.032, 'sine', 0);
    } else if (this.character === 'shiba') {
      this._tone(460, 740, 0.06, 0.028, 'triangle', 0);
    } else if (this.character === 'penguin') {
      this._tone(400, 620, 0.065, 0.024, 'sine', 0);
    } else {
      this._tone(520, 740, 0.065, 0.028, 'sine', 0);
    }
  }

  sneeze() {
    if (!this._cool('sneeze', 900)) return;
    const ctx = this._ensureCtx();
    if (!ctx) return;
    if (this.character === 'xiaozhi') {
      this._tone(880, 320, 0.14, 0.035, 'square', 0.02);
      this._tone(420, 620, 0.08, 0.025, 'triangle', 0.16);
      return;
    }
    const len = Math.floor(ctx.sampleRate * 0.14);
    const buf = ctx.createBuffer(1, len, ctx.sampleRate);
    const ch = buf.getChannelData(0);
    for (let i = 0; i < len; i++) {
      ch[i] = (Math.random() * 2 - 1) * Math.exp(-i / (len * 0.35));
    }
    const src = ctx.createBufferSource();
    src.buffer = buf;
    const bp = ctx.createBiquadFilter();
    bp.type = 'bandpass';
    bp.frequency.value = 2100;
    bp.Q.value = 1.4;
    const gain = ctx.createGain();
    gain.gain.value = 0.045;
    src.connect(bp);
    bp.connect(gain);
    gain.connect(ctx.destination);
    src.start();
    this._tone(680, 420, 0.09, 0.025, 'sine', 0.02);
  }

  chirp() {
    if (!this._cool('chirp', 320)) return;
    if (this.character === 'xiaozhi') {
      this._tone(740, 1080, 0.075, 0.028, 'triangle', 0);
    } else if (this.character === 'penguin') {
      this._tone(540, 780, 0.075, 0.022, 'sine', 0);
    } else if (this.character === 'shiba') {
      this._tone(520, 820, 0.065, 0.024, 'triangle', 0);
    } else {
      this._tone(620, 880, 0.085, 0.024, 'sine', 0);
    }
  }

  keyClick() {
    if (!this._cool('key', 45)) return;
    const jit = 0.92 + Math.random() * 0.16;
    if (this.character === 'xiaozhi') {
      this._tone(1050 * jit, 720 * jit, 0.022, 0.012, 'triangle', 0);
    } else if (this.character === 'shiba') {
      this._tone(540 * jit, 270 * jit, 0.024, 0.014, 'triangle', 0);
    } else {
      this._tone(480 * jit, 240 * jit, 0.026, 0.014, 'sine', 0);
    }
  }

  sendChime() {
    if (!this._cool('send', 450)) return;
    this._tone(587.3, 587.3, 0.09, 0.024, 'sine', 0);
    this._tone(880, 880, 0.14, 0.024, 'sine', 0.065);
  }

  wakeGrumpy() {
    if (!this._cool('grumpy', 900)) return;
    if (this.character === 'xiaozhi') {
      this._tone(340, 210, 0.14, 0.032, 'sawtooth', 0);
    } else {
      this._tone(310, 215, 0.16, 0.028, 'triangle', 0);
    }
  }

  dizzy() {
    if (!this._cool('dizzy', 1200)) return;
    this._tone(660, 440, 0.12, 0.022, 'sine', 0);
    this._tone(440, 720, 0.12, 0.022, 'sine', 0.11);
    this._tone(720, 480, 0.13, 0.02, 'sine', 0.22);
  }

  munch() {
    if (!this._cool('munch', 120)) return;
    const j = 0.92 + Math.random() * 0.16;
    this._tone(420 * j, 260 * j, 0.05, 0.022, 'triangle', 0);
    this._tone(560 * j, 330 * j, 0.045, 0.016, 'triangle', 0.06);
  }

  yawn() {
    if (!this._cool('yawn', 4000)) return;
    const base = this.character === 'xiaozhi' ? 520 : 330;
    this._tone(base, base * 1.35, 0.32, 0.016, 'sine', 0);
    this._tone(base * 1.35, base * 0.8, 0.5, 0.014, 'sine', 0.3);
  }

  treatDing() {
    if (!this._cool('treat', 600)) return;
    this._tone(784, 784, 0.08, 0.02, 'sine', 0);
    this._tone(1046.5, 1046.5, 0.1, 0.02, 'sine', 0.07);
    this._tone(1318.5, 1318.5, 0.16, 0.018, 'sine', 0.14);
  }

  greet() {
    if (!this._cool('greet', 800)) return;
    this.chirp();
    this._tone(523.3, 659.3, 0.08, 0.018, 'sine', 0.12);
  }

  switchPop() {
    if (!this._cool('switch', 200)) return;
    this._tone(440, 660, 0.075, 0.026, 'sine', 0);
    this._tone(660, 990, 0.09, 0.022, 'triangle', 0.06);
  }

  bellDing() {
    if (!this._cool('bell', 280)) return;
    this._tone(1568, 1568, 0.14, 0.022, 'sine', 0);
    this._tone(2349, 2349, 0.16, 0.012, 'sine', 0.01);
  }

  boing() {
    if (!this._cool('boing', 300)) return;
    this._tone(290, 560, 0.08, 0.022, 'sine', 0);
    this._tone(560, 420, 0.09, 0.018, 'sine', 0.08);
  }

  whoosh() {
    if (!this._cool('whoosh', 300)) return;
    this._tone(420, 780, 0.10, 0.018, 'triangle', 0);
  }

  bubblePop() {
    if (!this._cool('bubble', 240)) return;
    this._tone(380, 720, 0.06, 0.022, 'sine', 0);
    this._tone(520, 940, 0.075, 0.02, 'sine', 0.07);
  }

  howl() {
    if (!this._cool('howl', 600)) return;
    this._tone(340, 580, 0.26, 0.022, 'sine', 0);
    this._tone(580, 460, 0.34, 0.018, 'triangle', 0.24);
  }

  slideWhoosh() {
    if (!this._cool('slide', 400)) return;
    this._tone(680, 340, 0.18, 0.02, 'triangle', 0);
    this._tone(360, 520, 0.12, 0.016, 'sine', 0.15);
  }

  fanfare() {
    if (!this._cool('fanfare', 450)) return;
    this._tone(523.3, 523.3, 0.075, 0.02, 'sine', 0);
    this._tone(659.3, 659.3, 0.075, 0.02, 'sine', 0.065);
    this._tone(784.0, 784.0, 0.085, 0.02, 'triangle', 0.13);
    this._tone(1046.5, 1046.5, 0.18, 0.022, 'sine', 0.20);
  }

  drumTap() {
    if (!this._cool('drum', 260)) return;
    this._tone(210, 120, 0.07, 0.026, 'triangle', 0);
    this._tone(240, 130, 0.075, 0.024, 'triangle', 0.11);
  }

  scanBeep() {
    if (!this._cool('scan', 350)) return;
    this._tone(880, 1180, 0.065, 0.018, 'sine', 0);
    this._tone(1180, 1480, 0.08, 0.018, 'sine', 0.09);
  }

  magicTwinkle() {
    if (!this._cool('twinkle', 400)) return;
    const notes = [987.8, 1318.5, 1568.0, 2093.0];
    notes.forEach((n, i) => {
      this._tone(n, n, 0.11, 0.016, 'sine', i * 0.055);
    });
  }
}
