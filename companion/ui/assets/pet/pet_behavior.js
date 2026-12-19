import { approach, clamp, smoothstep } from './pet_props.js';

const traits = {
  rongrong: { flinch: 0.8, delay: 0.1, interval: 0.145, lean: 0.85 },
  shiba:    { flinch: 0.4, delay: 0, interval: 0.105, lean: 1.1 },
  rabbit:   { flinch: 1.2, delay: 0.16, interval: 0.165, lean: 0.66 },
  penguin:  { flinch: 0.8, delay: 0.48, interval: 0.23, lean: 0.9 },
  xiaozhi:  { flinch: 0.65, delay: 0.22, interval: 0.12, lean: 0.74 },
  redpanda: { flinch: 0.9, delay: 0.12, interval: 0.14, lean: 0.92 },
  duck:     { flinch: 0.65, delay: 0.14, interval: 0.15, lean: 0.96 },
  ghost:    { flinch: 0.55, delay: 0.08, interval: 0.13, lean: 0.82 },
};

// All times are seconds on the animation clock. No input or mood is saved to disk.
export class PetBehavior {
  constructor(id) {
    this.id = id;
    this.trait = traits[id];
    this.taps = [];
    this.nextBreak = -Infinity;
    this.cautiousUntil = this.contentUntil = this.fullUntil = -Infinity;
    this.reset();
  }

  reset() {
    this.near = this.loafing = false;
    this.approachAt = this.caughtAt = this.rubStart = -Infinity;
    this.startleAt = this.lastMove = this.requestAt = this.ruffledAt = -Infinity;
    this.rubUntil = -Infinity;
    this.taps.length = 0;
    this.tap = 0;
    this.side = 1;
    this.loaf = this.flinch = this.seek = this.relax = this.request = 0;
    this.surprise = this.busy = this.pleased = this.ruckus = this.peek = 0;
    this.drop = this.turn = this.tilt = this.pounce = this.gaze = this.doze = 0;
  }

  remember(event, now) {
    if (event === 'tease') {
      this.cautiousUntil = now + 16;
      this.contentUntil = -Infinity;
      this.requestAt = -Infinity;
    } else if (event === 'treat' || event === 'soothe') {
      this.cautiousUntil = -Infinity;
      this.contentUntil = now + 22;
      if (event === 'treat') this.fullUntil = now + 8;
    }
  }

  pointer(now, x, y) {
    // Local coordinates in viewport heights, relative to the face.
    const radius = Math.hypot(x, y);
    const elapsed = now - this.lastMove;
    if (this.near && radius > 0.39) this.near = false;
    if (radius < 0.28 && !this.near) {
      this.near = true;
      this.side = x < 0 ? -1 : 1;
      const speed = (this.radius - radius) / Math.max(0.016, elapsed);
      const wary = now < this.cautiousUntil;
      if (now - this.startleAt > 2.8 && (wary ||
          (elapsed < 0.20 && speed > (now < this.contentUntil ? 3.6 : 1.9)))) {
        this.startleAt = now + this.trait.delay;
      }
      this.approachAt = now + this.trait.delay;
    }
    this.radius = radius;
    this.lastMove = now;
  }

  stroke(now, direction, speed) {
    this.loafing = false;
    this.caughtAt = -Infinity;
    if (now > this.rubUntil) this.rubStart = now;
    this.rubUntil = now + 0.46;
    this.side = direction < 0 ? -1 : 1;
    this.requestAt = this.startleAt = -Infinity;
    const duration = now - this.rubStart;
    if (duration > 0.4 && speed > 2.7 && now - this.ruffledAt > 3.5) {
      this.ruffledAt = now;
    }
    if (duration >= 0.75) this.remember('soothe', now);
    if (duration >= 1.6) this.requestAt = this.rubUntil + 0.34 + this.trait.delay;
  }

  update(now, dt, idle, allowIdle, occupied, typingEnabled) {
    const { delay, interval, flinch, lean } = this.trait;
    if (occupied) {
      this.reset();
      return;
    }
    // A single break per idle period. Waking from actual sleep is handled by the rig.
    if (!allowIdle || idle > 43) {
      this.loafing = false;
      this.caughtAt = -Infinity;
    } else if (this.loafing && idle < 0.5) {
      this.loafing = false;
      this.caughtAt = now + delay;
      this.nextBreak = now + 48;
      this.tap = 0;
    } else if (idle >= 14 && now > this.nextBreak && !this.loafing) {
      this.loafing = true;
    }
    const rubbing = now < this.rubUntil;
    const approachAge = now - this.approachAt;
    const startleAge = now - this.startleAt;
    const caughtAge = now - this.caughtAt;
    const wantMore = now - this.requestAt;
    const window = (age, duration) => age >= 0 && age < duration;
    const startled = window(startleAge, 0.65);
    const approaching = this.near && window(approachAge, 2.4) && !rubbing && !this.loafing;
    this.surprise = window(caughtAge, 0.26) ? 1 : 0;
    this.busy = typingEnabled && window(caughtAge - 0.26, 6 * interval) ? 1 : 0;
    this.peek = window(caughtAge - 0.26 - 6 * interval, 0.85) ? 1 : 0;
    this.loaf = approach(this.loaf, this.loafing ? 1 : 0, this.loafing ? 2.7 : 15, dt);
    this.flinch = approach(this.flinch, startled ? flinch : 0, startled ? 17 : 5, dt);
    this.seek = approach(this.seek, approaching && !startled && !this.busy
      ? lean * (now < this.contentUntil ? 1.24 : 0.84) : 0, 6, dt);
    this.request = approach(this.request, window(wantMore, 1.45) && !rubbing ? 1 : 0, 6, dt);
    this.relax = approach(this.relax, rubbing ? smoothstep(1.4, 4.6, now - this.rubStart) : 0, 5, dt);
    this.ruckus = window(now - this.ruffledAt, 0.65) ? Math.sin((now - this.ruffledAt) * 25) : 0;
    this.pleased = now < this.fullUntil ? 1 : 0;
    const cat = this.id === 'rongrong';
    const dog = this.id === 'shiba';
    const penguin = this.id === 'penguin';
    const wave = Math.sin(now * (penguin ? 2.5 : 4.5));
    const closer = this.side * Math.max(this.seek, this.request);
    this.drop = (dog ? 0.14 : 0.34) * this.loaf + this.relax * 0.29 + this.flinch * 0.14;
    this.turn = 0.17 * closer - this.side * this.flinch * 0.18;
    this.tilt = -0.17 * closer + this.side * this.flinch * 0.22 + this.ruckus * 0.19
      + this.loaf * (penguin || dog ? 0.23 * wave : 0.17) + this.peek * 0.14;
    this.pounce = dog ? Math.abs(Math.sin(now * 8)) * 0.09 * (this.seek + this.request) : 0;
    this.gaze = this.peek * -0.95 + (cat ? -0.68 : 0.6) * this.side * this.request;
    this.doze = dog ? 0 : this.loaf * (penguin ? 0.45 + wave * 0.4 : 0.85);
  }

  poseHead(head) {
    head.position.y -= this.drop;
    head.position.x += this.turn * 0.48;
    head.position.z += 0.09 * Math.max(this.seek, this.request, this.loaf);
    head.rotation.x += 0.21 * this.loaf - 0.13 * this.request - 0.12 * this.flinch;
    head.rotation.y += this.turn;
    head.rotation.z = clamp(head.rotation.z + this.tilt, -0.32, 0.32);
  }

  poseCollar(collar) {
    collar.position.y -= this.drop;
    collar.position.z += 0.044 * Math.max(this.seek, this.request, this.loaf);
    collar.rotation.z += 0.22 * this.tilt;
  }

  restPaw(target, side, now) {
    if (this.id === 'shiba') {
      target.y += this.loaf * (0.23 + 0.19 * side * Math.sin(now * 6));
      target.x -= this.loaf * side * 0.12;
    } else if (this.id === 'penguin') {
      target.y += this.loaf * (0.22 + 0.18 * side * Math.sin(now * 2.5));
      target.x += side * this.loaf * 0.19;
    } else {
      target.y -= 0.09 * this.loaf;
      target.z += 0.16 * this.loaf;
    }
    target.y += 0.24 * this.flinch + 0.15 * this.pleased;
    target.x -= side * (0.10 * this.flinch + 0.12 * this.pleased);
    if (side > 0 && this.id === 'rongrong') target.y += 0.33 * this.request;
  }

  nextTap(now) {
    if (!this.busy || this.tap >= 6 || now < this.caughtAt + 0.26 + this.tap * this.trait.interval) return -1;
    return this.tap++ % 2;
  }
}
