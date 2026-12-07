/**
 * Desk3D, StudioMic3D, Accessories3D & ParticlePool3D — Shared 3D stage props:
 * - Always-present tilted 65% mechanical keyboard with crisp printed legends & real VK -> keycap press
 * - Real sliding 3D pebble wireless mouse on the left with independent L/R button highlight & paw target
 * - Right-side studio condenser mic with mesh grille & pulsing voice rings
 * - Hardware-sync accessories & sprite particle pool
 */

import * as THREE from '../vendor/three.module.min.js';

export function clamp(v, lo, hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

export function mix(a, b, t) {
  return a + (b - a) * t;
}

export function smoothstep(edge0, edge1, x) {
  const t = clamp((x - edge0) / (edge1 - edge0), 0, 1);
  return t * t * (3 - 2 * t);
}

export function approach(cur, target, rate, dt) {
  return target + (cur - target) * Math.exp(-rate * dt);
}

export class Spring1D {
  constructor(val = 0, freqHz = 3.2, zeta = 0.65) {
    this.x = val;
    this.v = 0;
    this.freqHz = freqHz;
    this.zeta = zeta;
  }
  step(target, dt) {
    const sub = Math.max(1, Math.ceil(dt / 0.016));
    const h = dt / sub;
    const w = 2 * Math.PI * this.freqHz;
    const w2 = w * w;
    const c = 2 * this.zeta * w;
    for (let i = 0; i < sub; i++) {
      const a = w2 * (target - this.x) - c * this.v;
      this.v += a * h;
      this.x += this.v * h;
    }
    this.x = clamp(this.x, -8, 8);
    this.v = clamp(this.v, -40, 40);
    return this.x;
  }
}

export class Spring3D {
  constructor(x = 0, y = 0, z = 0, freqHz = 5.5, zeta = 0.62) {
    this.pos = new THREE.Vector3(x, y, z);
    this.vel = new THREE.Vector3();
    this.target = new THREE.Vector3(x, y, z);
    this.freqHz = freqHz;
    this.zeta = zeta;
  }
  step(dt) {
    const sub = Math.max(1, Math.ceil(dt / 0.016));
    const h = dt / sub;
    const w = 2 * Math.PI * this.freqHz;
    const k = w * w;
    const c = 2 * this.zeta * w;
    for (let i = 0; i < sub; i++) {
      const ax = k * (this.target.x - this.pos.x) - c * this.vel.x;
      const ay = k * (this.target.y - this.pos.y) - c * this.vel.y;
      const az = k * (this.target.z - this.pos.z) - c * this.vel.z;
      this.vel.x += ax * h;
      this.vel.y += ay * h;
      this.vel.z += az * h;
      this.pos.x += this.vel.x * h;
      this.pos.y += this.vel.y * h;
      this.pos.z += this.vel.z * h;
    }
    return this.pos;
  }
}

/** Smooth tapered 3D tube along a sampled curve (arms, tails, collar bands). */
export class TaperTube3D {
  constructor(segments, radialSegs, material, renderOrder = 0) {
    this.segments = segments;
    this.radialSegs = radialSegs;
    const cols = radialSegs + 1;
    const rows = segments + 1;
    const vCount = rows * cols;
    const pos = new Float32Array(vCount * 3);
    const norm = new Float32Array(vCount * 3);
    const along = new Float32Array(vCount);
    const indices = [];

    for (let i = 0; i <= segments; i++) {
      const t = i / segments;
      for (let j = 0; j <= radialSegs; j++) {
        along[i * cols + j] = t;
      }
    }
    for (let i = 0; i < segments; i++) {
      for (let j = 0; j < radialSegs; j++) {
        const a = i * cols + j;
        const b = a + 1;
        const c = (i + 1) * cols + j;
        const d = c + 1;
        indices.push(a, c, b, b, c, d);
      }
    }
    this.geo = new THREE.BufferGeometry();
    this.geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    this.geo.setAttribute('normal', new THREE.BufferAttribute(norm, 3));
    this.geo.setAttribute('along', new THREE.BufferAttribute(along, 1));
    this.geo.setIndex(indices);

    this.mesh = new THREE.Mesh(this.geo, material);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = renderOrder;

    this._pts = Array.from({ length: rows }, () => new THREE.Vector3());
    this._t = new THREE.Vector3();
    this._n = new THREE.Vector3();
    this._b = new THREE.Vector3();
    this._up = new THREE.Vector3(0, 0, 1);
  }

  update(pointFn, radiusFn) {
    const seg = this.segments;
    const rad = this.radialSegs;
    const cols = rad + 1;
    const pos = this.geo.attributes.position.array;
    const norm = this.geo.attributes.normal.array;

    for (let i = 0; i <= seg; i++) {
      pointFn(i / seg, this._pts[i]);
    }

    for (let i = 0; i <= seg; i++) {
      const p = this._pts[i];
      const pPrev = this._pts[Math.max(0, i - 1)];
      const pNext = this._pts[Math.min(seg, i + 1)];
      this._t.subVectors(pNext, pPrev);
      if (this._t.lengthSq() < 1e-8) this._t.set(0, -1, 0);
      this._t.normalize();

      this._up.set(0, 0, 1);
      if (Math.abs(this._t.dot(this._up)) > 0.94) this._up.set(1, 0, 0);
      this._n.crossVectors(this._up, this._t).normalize();
      this._b.crossVectors(this._t, this._n).normalize();

      const r = Math.max(0.002, radiusFn(i / seg));
      for (let j = 0; j <= rad; j++) {
        const ang = (j / rad) * Math.PI * 2;
        const ca = Math.cos(ang);
        const sa = Math.sin(ang);
        const nx = this._n.x * ca + this._b.x * sa;
        const ny = this._n.y * ca + this._b.y * sa;
        const nz = this._n.z * ca + this._b.z * sa;
        const idx = (i * cols + j) * 3;
        pos[idx] = p.x + nx * r;
        pos[idx + 1] = p.y + ny * r;
        pos[idx + 2] = p.z + nz * r;
        norm[idx] = nx;
        norm[idx + 1] = ny;
        norm[idx + 2] = nz;
      }
    }
    this.geo.attributes.position.needsUpdate = true;
    this.geo.attributes.normal.needsUpdate = true;
  }
}

export function makeSoftShadowTexture() {
  const c = document.createElement('canvas');
  c.width = 128;
  c.height = 128;
  const ctx = c.getContext('2d');
  const g = ctx.createRadialGradient(64, 64, 6, 64, 64, 62);
  g.addColorStop(0.0, 'rgba(18, 22, 30, 0.36)');
  g.addColorStop(0.52, 'rgba(18, 22, 30, 0.14)');
  g.addColorStop(1.0, 'rgba(18, 22, 30, 0.0)');
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 128, 128);
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

function makeRoundedBoxGeometry(w, h, d, r = 0.04, smoothness = 4) {
  const shape = new THREE.Shape();
  const hw = w * 0.5 - r;
  const hh = h * 0.5 - r;
  shape.moveTo(-hw, -h * 0.5);
  shape.lineTo(hw, -h * 0.5);
  shape.quadraticCurveTo(w * 0.5, -h * 0.5, w * 0.5, -hh);
  shape.lineTo(w * 0.5, hh);
  shape.quadraticCurveTo(w * 0.5, h * 0.5, hw, h * 0.5);
  shape.lineTo(-hw, h * 0.5);
  shape.quadraticCurveTo(-w * 0.5, h * 0.5, -w * 0.5, hh);
  shape.lineTo(-w * 0.5, -hh);
  shape.quadraticCurveTo(-w * 0.5, -h * 0.5, -hw, -h * 0.5);
  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: d,
    bevelEnabled: true,
    bevelSegments: smoothness,
    steps: 1,
    bevelSize: r * 0.45,
    bevelThickness: r * 0.45,
  });
  geo.center();
  return geo;
}

function makeKeycapTexture(label, bgHex, fgHex) {
  const c = document.createElement('canvas');
  c.width = 96;
  c.height = 96;
  const ctx = c.getContext('2d');
  ctx.fillStyle = bgHex;
  ctx.fillRect(0, 0, 96, 96);
  const g = ctx.createLinearGradient(0, 0, 0, 96);
  g.addColorStop(0, 'rgba(255,255,255,0.22)');
  g.addColorStop(0.55, 'rgba(255,255,255,0.0)');
  g.addColorStop(1, 'rgba(0,0,0,0.08)');
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 96, 96);

  if (label) {
    ctx.fillStyle = fgHex;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    const fontSize = label.length > 2 ? 22 : label.length === 2 ? 26 : 36;
    ctx.font = `700 ${fontSize}px "Segoe UI", system-ui, sans-serif`;
    ctx.fillText(label, 48, 49);
  }
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}

const KEY_ROWS = [
  [
    { id: 'esc', lbl: 'ESC', u: 1.0 }, { id: '1', lbl: '1', u: 1.0 }, { id: '2', lbl: '2', u: 1.0 },
    { id: '3', lbl: '3', u: 1.0 }, { id: '4', lbl: '4', u: 1.0 }, { id: '5', lbl: '5', u: 1.0 },
    { id: '6', lbl: '6', u: 1.0 }, { id: '7', lbl: '7', u: 1.0 }, { id: '8', lbl: '8', u: 1.0 },
    { id: '9', lbl: '9', u: 1.0 }, { id: '0', lbl: '0', u: 1.0 }, { id: 'bs', lbl: 'BS', u: 1.4 },
  ],
  [
    { id: 'tab', lbl: 'TAB', u: 1.3 }, { id: 'q', lbl: 'Q', u: 1.0 }, { id: 'w', lbl: 'W', u: 1.0 },
    { id: 'e', lbl: 'E', u: 1.0 }, { id: 'r', lbl: 'R', u: 1.0 }, { id: 't', lbl: 'T', u: 1.0 },
    { id: 'y', lbl: 'Y', u: 1.0 }, { id: 'u', lbl: 'U', u: 1.0 }, { id: 'i', lbl: 'I', u: 1.0 },
    { id: 'o', lbl: 'O', u: 1.0 }, { id: 'p', lbl: 'P', u: 1.0 }, { id: 'bsl', lbl: '\\', u: 1.1 },
  ],
  [
    { id: 'cap', lbl: 'CAP', u: 1.5 }, { id: 'a', lbl: 'A', u: 1.0 }, { id: 's', lbl: 'S', u: 1.0 },
    { id: 'd', lbl: 'D', u: 1.0 }, { id: 'f', lbl: 'F', u: 1.0 }, { id: 'g', lbl: 'G', u: 1.0 },
    { id: 'h', lbl: 'H', u: 1.0 }, { id: 'j', lbl: 'J', u: 1.0 }, { id: 'k', lbl: 'K', u: 1.0 },
    { id: 'l', lbl: 'L', u: 1.0 }, { id: 'ent', lbl: 'ENT', u: 1.9 },
  ],
  [
    { id: 'lsh', lbl: 'SHF', u: 1.8 }, { id: 'z', lbl: 'Z', u: 1.0 }, { id: 'x', lbl: 'X', u: 1.0 },
    { id: 'c', lbl: 'C', u: 1.0 }, { id: 'v', lbl: 'V', u: 1.0 }, { id: 'b', lbl: 'B', u: 1.0 },
    { id: 'n', lbl: 'N', u: 1.0 }, { id: 'm', lbl: 'M', u: 1.0 }, { id: 'com', lbl: ',', u: 1.0 },
    { id: 'dot', lbl: '.', u: 1.0 }, { id: 'sl', lbl: '/', u: 1.6 },
  ],
  [
    { id: 'lct', lbl: 'CTL', u: 1.2 }, { id: 'fn', lbl: 'FN', u: 1.0 }, { id: 'lalt', lbl: 'ALT', u: 1.1 },
    { id: 'spc', lbl: '', u: 4.9 }, { id: 'ralt', lbl: 'ALT', u: 1.1 },
    { id: 'left', lbl: '◀', u: 1.0 }, { id: 'down', lbl: '▼', u: 1.0 }, { id: 'right', lbl: '▶', u: 1.1 },
  ],
];

const VK_TO_KEY_ID = {
  0x1B: 'esc', 0x08: 'bs', 0x09: 'tab', 0x14: 'cap', 0x0D: 'ent', 0x20: 'spc',
  0x10: 'lsh', 0xA0: 'lsh', 0xA1: 'lsh', 0x11: 'lct', 0xA2: 'lct', 0xA3: 'lct',
  0x12: 'lalt', 0xA4: 'lalt', 0xA5: 'ralt',
  0x25: 'left', 0x26: 'up', 0x27: 'right', 0x28: 'down',
  0xBC: 'com', 0xBE: 'dot', 0xBF: 'sl', 0xDC: 'bsl',
  0xBA: 'l', 0xDE: 'ent', 0xDB: 'p', 0xDD: 'bsl', 0xBD: '0', 0xBB: 'bs',
};
for (let c = 0x30; c <= 0x39; c++) VK_TO_KEY_ID[c] = String.fromCharCode(c);
for (let c = 0x41; c <= 0x5A; c++) VK_TO_KEY_ID[c] = String.fromCharCode(c).toLowerCase();

export class Desk3D {
  constructor() {
    this.group = new THREE.Group();
    this.keys = [];
    this.keyById = new Map();
    this.downSet = new Set();
    this.keyEnergy = new Map();

    // ---- 1) 65% Mechanical Keyboard (always seated in front of pet, shifted right so wireless mouse sits snugly left!) ----
    this.deck = new THREE.Group();
    this.deck.position.set(0.24, 0.08, 0.90);
    this.deck.rotation.set(0.20, -0.02, 0.0);
    this.group.add(this.deck);

    const kbShadow = new THREE.Mesh(
      new THREE.PlaneGeometry(2.14, 1.02),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.65 }),
    );
    kbShadow.rotation.x = -Math.PI / 2;
    kbShadow.position.set(0, -0.056, 0.04);
    this.deck.add(kbShadow);

    const caseGeo = makeRoundedBoxGeometry(1.76, 0.72, 0.088, 0.055, 3);
    caseGeo.rotateX(Math.PI / 2);
    const caseMat = new THREE.MeshStandardMaterial({ color: '#212631', roughness: 0.52, metalness: 0.25 });
    const caseMesh = new THREE.Mesh(caseGeo, caseMat);
    caseMesh.position.y = -0.022;
    this.deck.add(caseMesh);

    const plate = new THREE.Mesh(
      new THREE.PlaneGeometry(1.66, 0.62),
      new THREE.MeshBasicMaterial({ color: '#14171F' }),
    );
    plate.rotation.x = -Math.PI / 2;
    plate.position.y = 0.032;
    this.deck.add(plate);

    const totalW = 1.60;
    const totalD = 0.56;
    const rowH = totalD / 5;
    const capH = 0.054;
    const sideLightMat = new THREE.MeshStandardMaterial({ color: '#D7DCE4', roughness: 0.45, metalness: 0.04 });
    const sideMintMat = new THREE.MeshStandardMaterial({ color: '#1A9E6D', roughness: 0.42, metalness: 0.05 });
    const sideAmberMat = new THREE.MeshStandardMaterial({ color: '#CC5828', roughness: 0.42, metalness: 0.05 });

    for (let r = 0; r < KEY_ROWS.length; r++) {
      const row = KEY_ROWS[r];
      const sumUnits = row.reduce((a, b) => a + b.u, 0);
      let cursor = -totalW * 0.5;
      const z = -totalD * 0.5 + (r + 0.5) * rowH;

      for (const spec of row) {
        const w = (spec.u / sumUnits) * totalW - 0.014;
        const d = rowH - 0.015;
        const x = cursor + ((spec.u / sumUnits) * totalW) * 0.5;
        cursor += (spec.u / sumUnits) * totalW;

        const isMint = spec.id === 'ent' || spec.id === 'spc';
        const isAmber = spec.id === 'esc';
        const bg = isAmber ? '#FF7B3B' : isMint ? '#34D399' : '#F6F5F0';
        const fg = (isAmber || isMint) ? '#FFFFFF' : '#2E3442';
        const sideMat = isAmber ? sideAmberMat : isMint ? sideMintMat : sideLightMat;

        const topTex = makeKeycapTexture(spec.lbl, bg, fg);
        const topMat = new THREE.MeshStandardMaterial({
          map: topTex,
          roughness: 0.40,
          metalness: 0.04,
          emissive: new THREE.Color('#34D399'),
          emissiveIntensity: 0,
        });

        const geo = new THREE.BoxGeometry(w, capH, d);
        const mesh = new THREE.Mesh(geo, [sideMat, sideMat, topMat, sideMat, sideMat, sideMat]);
        const baseY = 0.056;
        mesh.position.set(x, baseY, z);
        this.deck.add(mesh);

        const idx = this.keys.length;
        const info = {
          idx,
          id: spec.id,
          mesh,
          topMat,
          baseY,
          x,
          z,
          side: x < 0 ? 0 : 1,
          isSpace: spec.id === 'spc',
        };
        this.keys.push(info);
        this.keyById.set(spec.id, info);
      }
    }

    // ---- 2) Sliding Wireless 3D Mouse on Left (x ~ -0.84, z ~ 0.88) ----
    this.mouseHome = new THREE.Vector3(-0.84, 0.055, 0.88);
    this.mousePos = this.mouseHome.clone();
    this.mouseTarget = this.mouseHome.clone();
    this.mouseGroup = new THREE.Group();
    this.mouseGroup.position.copy(this.mouseHome);
    this.mouseGroup.rotation.set(0.12, 0.14, 0);
    this.group.add(this.mouseGroup);

    const mShadow = new THREE.Mesh(
      new THREE.PlaneGeometry(0.56, 0.68),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.62 }),
    );
    mShadow.rotation.x = -Math.PI / 2;
    mShadow.position.set(0, -0.045, 0);
    this.mouseGroup.add(mShadow);

    const shellMat = new THREE.MeshStandardMaterial({ color: '#F6F5F0', roughness: 0.35, metalness: 0.05 });
    const trimMat = new THREE.MeshStandardMaterial({ color: '#272D38', roughness: 0.45, metalness: 0.2 });

    // Lower mouse body
    const mBase = new THREE.Mesh(new THREE.SphereGeometry(0.18, 22, 16), shellMat);
    mBase.scale.set(0.95, 0.42, 1.32);
    this.mouseGroup.add(mBase);

    // Independent L & R click caps
    this.mouseLMat = new THREE.MeshStandardMaterial({
      color: '#FFFFFF',
      roughness: 0.32,
      emissive: new THREE.Color('#34D399'),
      emissiveIntensity: 0,
    });
    this.mouseRMat = new THREE.MeshStandardMaterial({
      color: '#FFFFFF',
      roughness: 0.32,
      emissive: new THREE.Color('#FF7B3B'),
      emissiveIntensity: 0,
    });

    const btnGeo = new THREE.BoxGeometry(0.125, 0.032, 0.17);
    this.mouseLBtn = new THREE.Mesh(btnGeo, this.mouseLMat);
    this.mouseLBtn.position.set(-0.072, 0.062, -0.085);
    this.mouseLBtn.rotation.x = 0.16;

    this.mouseRBtn = new THREE.Mesh(btnGeo, this.mouseRMat);
    this.mouseRBtn.position.set(0.072, 0.062, -0.085);
    this.mouseRBtn.rotation.x = 0.16;

    const wheel = new THREE.Mesh(new THREE.CylinderGeometry(0.026, 0.026, 0.055, 14), trimMat);
    wheel.rotation.z = Math.PI / 2;
    wheel.rotation.y = Math.PI / 2;
    wheel.position.set(0, 0.078, -0.095);

    this.mouseGroup.add(this.mouseLBtn, this.mouseRBtn, wheel);
    this._lbtn = false;
    this._rbtn = false;
  }

  resolveKeyByVk(vk) {
    if (vk && VK_TO_KEY_ID[vk]) {
      const hit = this.keyById.get(VK_TO_KEY_ID[vk]);
      if (hit) return hit;
    }
    // Fallback to random typing key
    const pool = this.keys.filter((k) => !k.isSpace);
    return pool[Math.floor(Math.random() * pool.length)];
  }

  setKeyDown(vk, down) {
    const info = this.resolveKeyByVk(vk);
    if (!info) return null;
    if (down) {
      this.downSet.add(info.idx);
      this.keyEnergy.set(info.idx, 1.0);
    } else {
      this.downSet.delete(info.idx);
    }
    return info;
  }

  pressRandomForPaw(pawSide, preferSpace = false) {
    const pool = preferSpace
      ? this.keys.filter((k) => k.isSpace)
      : this.keys.filter((k) => !k.isSpace && k.side === pawSide);
    const info = pool[Math.floor(Math.random() * pool.length)] || this.keys[0];
    this.keyEnergy.set(info.idx, 1.0);
    return info;
  }

  getKeyWorldPos(idxOrInfo, out = new THREE.Vector3()) {
    const info = typeof idxOrInfo === 'number'
      ? this.keys[clamp(idxOrInfo, 0, this.keys.length - 1)]
      : idxOrInfo;
    out.set(info.x, info.baseY + 0.030, info.z);
    this.deck.localToWorld(out);
    return out;
  }

  setMouseState(gx, gy, lbtn, rbtn) {
    const nx = clamp(gx, 0, 1) - 0.5;
    const ny = clamp(gy, 0, 1) - 0.5;
    this.mouseTarget.set(
      this.mouseHome.x + nx * 0.16,
      this.mouseHome.y,
      this.mouseHome.z + ny * 0.12,
    );
    this._lbtn = Boolean(lbtn);
    this._rbtn = Boolean(rbtn);
  }

  getMouseTopWorld(out = new THREE.Vector3()) {
    out.set(0.0, 0.088, -0.02);
    this.mouseGroup.localToWorld(out);
    return out;
  }

  update(dt) {
    // Update mouse slide & click illumination
    this.mousePos.lerp(this.mouseTarget, 1 - Math.exp(-18 * dt));
    this.mouseGroup.position.copy(this.mousePos);
    const dx = this.mouseTarget.x - this.mousePos.x;
    this.mouseGroup.rotation.z = approach(this.mouseGroup.rotation.z, clamp(-dx * 0.65, -0.14, 0.14), 14, dt);

    this.mouseLBtn.position.y = approach(this.mouseLBtn.position.y, this._lbtn ? 0.048 : 0.062, 26, dt);
    this.mouseRBtn.position.y = approach(this.mouseRBtn.position.y, this._rbtn ? 0.048 : 0.062, 26, dt);
    this.mouseLMat.emissiveIntensity = approach(this.mouseLMat.emissiveIntensity, this._lbtn ? 0.85 : 0.0, 22, dt);
    this.mouseRMat.emissiveIntensity = approach(this.mouseRMat.emissiveIntensity, this._rbtn ? 0.85 : 0.0, 22, dt);

    // Update keycap travel & glow
    for (const [idx, e] of this.keyEnergy.entries()) {
      const k = this.keys[idx];
      const held = this.downSet.has(idx);
      const next = held ? 1.0 : e - dt * 5.8;
      if (next <= 0) {
        this.keyEnergy.delete(idx);
        k.mesh.position.y = k.baseY;
        k.topMat.emissiveIntensity = 0;
      } else {
        this.keyEnergy.set(idx, next);
        const travel = held ? 1.0 : Math.sin(next * Math.PI);
        k.mesh.position.y = k.baseY - 0.022 * travel;
        k.topMat.emissiveIntensity = 0.72 * travel;
      }
    }
  }
}

export class StudioMic3D {
  constructor() {
    this.group = new THREE.Group();
    this.group.position.set(0.98, 0.0, 0.60);
    this._blend = 0;

    const slate = new THREE.MeshStandardMaterial({ color: '#262B36', roughness: 0.45, metalness: 0.45 });
    const chrome = new THREE.MeshStandardMaterial({ color: '#CBD4E1', roughness: 0.25, metalness: 0.72 });

    const base = new THREE.Mesh(new THREE.CylinderGeometry(0.13, 0.15, 0.03, 24), slate);
    base.position.y = 0.015;
    const stem = new THREE.Mesh(new THREE.CylinderGeometry(0.020, 0.024, 0.54, 16), slate);
    stem.position.y = 0.285;
    const yoke = new THREE.Mesh(new THREE.TorusGeometry(0.12, 0.015, 10, 24, Math.PI), chrome);
    yoke.position.set(0, 0.63, 0);
    yoke.rotation.z = Math.PI;

    const bodyMat = new THREE.MeshStandardMaterial({ color: '#303644', roughness: 0.4, metalness: 0.4 });
    const body = new THREE.Mesh(new THREE.CylinderGeometry(0.082, 0.080, 0.13, 24), bodyMat);
    body.position.set(0, 0.60, 0);

    const grilleCanvas = document.createElement('canvas');
    grilleCanvas.width = 64;
    grilleCanvas.height = 64;
    const gx = grilleCanvas.getContext('2d');
    gx.fillStyle = '#3FE0A2';
    gx.fillRect(0, 0, 64, 64);
    gx.fillStyle = 'rgba(18, 65, 48, 0.45)';
    for (let y = 2; y < 64; y += 6) {
      for (let x = (y % 12 === 2 ? 2 : 5); x < 64; x += 6) {
        gx.beginPath();
        gx.arc(x, y, 1.5, 0, Math.PI * 2);
        gx.fill();
      }
    }
    const grilleTex = new THREE.CanvasTexture(grilleCanvas);
    grilleTex.colorSpace = THREE.SRGBColorSpace;
    this.capsuleMat = new THREE.MeshStandardMaterial({
      map: grilleTex,
      roughness: 0.35,
      metalness: 0.25,
      emissive: new THREE.Color('#34D399'),
      emissiveIntensity: 0.18,
    });
    const capsule = new THREE.Mesh(new THREE.CapsuleGeometry(0.080, 0.095, 12, 24), this.capsuleMat);
    capsule.position.set(0, 0.74, 0);

    this.rings = [];
    for (let i = 0; i < 3; i++) {
      const rMat = new THREE.MeshBasicMaterial({ color: '#4EDCA0', transparent: true, opacity: 0, side: THREE.DoubleSide, depthWrite: false });
      const ring = new THREE.Mesh(new THREE.RingGeometry(0.10, 0.122, 32), rMat);
      ring.position.set(0, 0.75, 0.02);
      ring.userData.phase = i / 3;
      this.group.add(ring);
      this.rings.push(ring);
    }

    this.group.add(base, stem, yoke, body, capsule);
  }

  getHoldPoint(out = new THREE.Vector3()) {
    out.set(-0.09, 0.50, 0.05);
    this.group.localToWorld(out);
    return out;
  }

  update(blend, level, dt) {
    this._blend = approach(this._blend, blend, 12, dt);
    this.group.visible = this._blend > 0.02;
    if (!this.group.visible) return;
    const s = 0.75 + 0.25 * this._blend;
    this.group.scale.setScalar(s);
    this.group.position.y = -0.18 * (1 - this._blend);
    this.capsuleMat.emissiveIntensity = 0.15 + level * 0.85;

    for (const r of this.rings) {
      if (level > 0.12) {
        r.userData.phase = (r.userData.phase + dt * (0.85 + level * 0.8)) % 1.0;
        const u = r.userData.phase;
        const sc = 1 + u * (1.2 + level * 0.8);
        r.scale.setScalar(sc);
        r.material.opacity = (1 - u) * Math.min(0.52, level * 0.75) * this._blend;
      } else {
        r.material.opacity = approach(r.material.opacity, 0, 10, dt);
      }
    }
  }
}

export class Accessories3D {
  constructor() {
    this.headphones = new THREE.Group();
    const bandMat = new THREE.MeshStandardMaterial({ color: '#242934', roughness: 0.42, metalness: 0.25 });
    const padMat = new THREE.MeshStandardMaterial({ color: '#394152', roughness: 0.75 });
    this.hpGlowMat = new THREE.MeshBasicMaterial({ color: '#38BDF8' });

    const band = new THREE.Mesh(new THREE.TorusGeometry(0.64, 0.044, 12, 32, Math.PI * 1.06), bandMat);
    band.rotation.z = -Math.PI * 0.03;
    band.position.set(0, 0.11, -0.05);
    this.headphones.add(band);

    for (const s of [-1, 1]) {
      const cup = new THREE.Group();
      cup.position.set(s * 0.65, 0.06, 0.0);
      cup.rotation.y = s * Math.PI * 0.5;
      const cushion = new THREE.Mesh(new THREE.TorusGeometry(0.14, 0.044, 10, 22), padMat);
      const shell = new THREE.Mesh(new THREE.CylinderGeometry(0.145, 0.13, 0.075, 22), bandMat);
      shell.rotation.x = Math.PI / 2;
      shell.position.z = 0.032;
      const led = new THREE.Mesh(new THREE.TorusGeometry(0.095, 0.014, 8, 24), this.hpGlowMat);
      led.position.z = 0.072;
      cup.add(cushion, shell, led);
      this.headphones.add(cup);
    }
    this.headphones.visible = false;

    this.glasses = new THREE.Group();
    const rimMat = new THREE.MeshStandardMaterial({ color: '#222630', roughness: 0.35, metalness: 0.5 });
    for (const s of [-1, 1]) {
      const lensRim = new THREE.Mesh(new THREE.TorusGeometry(0.155, 0.013, 10, 28), rimMat);
      lensRim.position.set(s * 0.232, 0.105, 0.54);
      lensRim.rotation.y = s * 0.14;
      this.glasses.add(lensRim);
    }
    const bridge = new THREE.Mesh(new THREE.CylinderGeometry(0.01, 0.01, 0.16, 8), rimMat);
    bridge.rotation.z = Math.PI / 2;
    bridge.position.set(0, 0.115, 0.56);
    this.glasses.add(bridge);
    this.glasses.visible = false;

    this.tomato = new THREE.Group();
    this.tomato.position.set(1.24, 0.13, 0.72);
    const tBody = new THREE.Mesh(
      new THREE.SphereGeometry(0.125, 20, 16),
      new THREE.MeshStandardMaterial({ color: '#F0533C', roughness: 0.38 }),
    );
    tBody.scale.set(1.12, 0.88, 1.0);
    const stemMat = new THREE.MeshStandardMaterial({ color: '#2E9F57', roughness: 0.5 });
    for (let i = 0; i < 4; i++) {
      const leaf = new THREE.Mesh(new THREE.ConeGeometry(0.032, 0.085, 6), stemMat);
      leaf.position.y = 0.105;
      leaf.rotation.z = 0.9;
      leaf.rotation.y = (i * Math.PI) / 2;
      this.tomato.add(leaf);
    }
    this.tomato.add(tBody);
    this.tomato.visible = false;

    this.lowBat = new THREE.Group();
    this.lowBat.position.set(1.16, 0.34, 0.55);
    const batCanvas = document.createElement('canvas');
    batCanvas.width = 128;
    batCanvas.height = 72;
    const bx = batCanvas.getContext('2d');
    bx.fillStyle = 'rgba(24, 28, 36, 0.90)';
    bx.beginPath();
    bx.roundRect(4, 8, 112, 56, 14);
    bx.fill();
    bx.strokeStyle = '#FF5C5C';
    bx.lineWidth = 4;
    bx.stroke();
    bx.fillStyle = '#FF5C5C';
    bx.beginPath();
    bx.roundRect(116, 24, 8, 24, 4);
    bx.fill();
    bx.beginPath();
    bx.roundRect(14, 18, 22, 36, 6);
    bx.fill();
    const batTex = new THREE.CanvasTexture(batCanvas);
    batTex.colorSpace = THREE.SRGBColorSpace;
    const batSprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: batTex, transparent: true }));
    batSprite.scale.set(0.42, 0.24, 1);
    this.lowBat.add(batSprite);
    this.lowBat.visible = false;
  }

  update(hwMode, now, isBot) {
    const music = hwMode === 'media';
    const pomo = hwMode === 'pomodoro';
    const lowBat = hwMode === 'low_battery';

    this.headphones.visible = music && !isBot;
    if (music && !isBot) {
      const pulse = 0.5 + 0.5 * Math.sin(now * 5.2);
      this.hpGlowMat.color.setHSL(0.55 + pulse * 0.14, 0.9, 0.62);
    }

    this.glasses.visible = pomo && !isBot;
    this.tomato.visible = pomo;
    if (pomo) {
      this.tomato.rotation.y = Math.sin(now * 1.4) * 0.22;
      this.tomato.position.y = 0.12 + Math.abs(Math.sin(now * 2.2)) * 0.025;
    }

    this.lowBat.visible = lowBat;
    if (lowBat) {
      this.lowBat.position.y = 0.34 + Math.sin(now * 3.0) * 0.04;
      this.lowBat.children[0].material.opacity = 0.65 + 0.35 * Math.sin(now * 5.5);
    }
  }
}

function createParticleTexture(kind) {
  const c = document.createElement('canvas');
  c.width = 64;
  c.height = 64;
  const ctx = c.getContext('2d');
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';

  if (kind === 'heart') {
    ctx.fillStyle = '#FF6B93';
    ctx.beginPath();
    ctx.moveTo(32, 52);
    ctx.bezierCurveTo(10, 38, 6, 18, 19, 13);
    ctx.bezierCurveTo(27, 10, 32, 18, 32, 22);
    ctx.bezierCurveTo(32, 18, 37, 10, 45, 13);
    ctx.bezierCurveTo(58, 18, 54, 38, 32, 52);
    ctx.fill();
  } else if (kind === 'star' || kind === 'dizzyStar') {
    ctx.fillStyle = kind === 'dizzyStar' ? '#FFD65C' : '#FFE066';
    ctx.beginPath();
    for (let i = 0; i < 10; i++) {
      const a = (i * Math.PI) / 5 - Math.PI / 2;
      const r = i % 2 === 0 ? 24 : 10;
      const x = 32 + Math.cos(a) * r;
      const y = 32 + Math.sin(a) * r;
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.closePath();
    ctx.fill();
  } else if (kind === 'note') {
    ctx.fillStyle = '#38BDF8';
    ctx.font = 'bold 44px "Segoe UI Symbol", sans-serif';
    ctx.fillText('♪', 32, 34);
  } else if (kind === 'ha') {
    ctx.save();
    ctx.translate(32, 33);
    ctx.rotate((Math.random() - 0.5) * 0.28);
    ctx.font = '900 38px "Microsoft YaHei", "PingFang SC", sans-serif';
    ctx.strokeStyle = '#3B2619';
    ctx.lineWidth = 7;
    ctx.lineJoin = 'round';
    ctx.strokeText('哈', 0, 0);
    ctx.fillStyle = '#FFE047';
    ctx.fillText('哈', 0, 0);
    ctx.restore();
  } else if (kind === 'zzz') {
    ctx.fillStyle = '#A7B8FF';
    ctx.font = '900 38px "Segoe UI", sans-serif';
    ctx.fillText('Z', 32, 34);
  } else if (kind === 'anger') {
    ctx.strokeStyle = '#FF5547';
    ctx.lineWidth = 6;
    ctx.lineCap = 'round';
    for (const [sx, sy] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
      ctx.beginPath();
      ctx.moveTo(32 + sx * 8, 32 + sy * 18);
      ctx.quadraticCurveTo(32 + sx * 6, 32 + sy * 6, 32 + sx * 18, 32 + sy * 8);
      ctx.stroke();
    }
  } else if (kind === 'bolt') {
    ctx.fillStyle = '#34D399';
    ctx.beginPath();
    ctx.moveTo(36, 8);
    ctx.lineTo(18, 34);
    ctx.lineTo(31, 34);
    ctx.lineTo(26, 56);
    ctx.lineTo(46, 28);
    ctx.lineTo(33, 28);
    ctx.closePath();
    ctx.fill();
  } else if (kind === 'crumb') {
    // Tiny toasted crumb with a light top facet
    ctx.fillStyle = '#C98A4B';
    ctx.beginPath();
    ctx.moveTo(22, 20);
    ctx.lineTo(44, 18);
    ctx.lineTo(48, 40);
    ctx.lineTo(30, 47);
    ctx.lineTo(17, 36);
    ctx.closePath();
    ctx.fill();
    ctx.fillStyle = '#F2C48D';
    ctx.beginPath();
    ctx.ellipse(31, 27, 9, 5, -0.2, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === 'glint') {
    // Soft four-point twinkle for "treat earned"
    const g = ctx.createRadialGradient(32, 32, 1, 32, 32, 22);
    g.addColorStop(0, 'rgba(255,255,255,1)');
    g.addColorStop(0.35, 'rgba(255,236,170,0.85)');
    g.addColorStop(1, 'rgba(255,214,102,0)');
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.moveTo(32, 4);
    ctx.quadraticCurveTo(35, 29, 60, 32);
    ctx.quadraticCurveTo(35, 35, 32, 60);
    ctx.quadraticCurveTo(29, 35, 4, 32);
    ctx.quadraticCurveTo(29, 29, 32, 4);
    ctx.fill();
  } else if (kind === 'spark') {
    const g = ctx.createRadialGradient(32, 32, 2, 32, 32, 26);
    g.addColorStop(0, '#A7F3D0');
    g.addColorStop(0.45, '#34D399');
    g.addColorStop(1, 'rgba(52,211,153,0)');
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 64, 64);
  } else {
    ctx.fillStyle = '#FFFFFF';
    ctx.beginPath();
    ctx.arc(32, 32, 16, 0, Math.PI * 2);
    ctx.fill();
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

export class ParticlePool3D {
  constructor(parent) {
    this.parent = parent;
    this.textures = {};
    this.items = [];
  }

  _tex(kind) {
    if (!this.textures[kind]) {
      this.textures[kind] = createParticleTexture(kind);
    }
    return this.textures[kind];
  }

  spawn(kind, x, y, z, vx = 0, vy = 0.55, vz = 0, life = 1.0, size = 0.22, initialAge = 0.0) {
    if (this.items.length >= 42) {
      const old = this.items.shift();
      this.parent.remove(old.sprite);
      old.sprite.material.dispose();
    }
    const mat = new THREE.SpriteMaterial({
      map: this._tex(kind),
      transparent: true,
      depthWrite: false,
      opacity: initialAge > 0 ? 1.0 : 0.0,
    });
    const sprite = new THREE.Sprite(mat);
    sprite.position.set(x, y, z);
    sprite.scale.setScalar(size);
    sprite.renderOrder = 30;
    this.parent.add(sprite);
    this.items.push({ kind, sprite, vx, vy, vz, age: initialAge, life, size });
  }

  update(dt) {
    for (let i = this.items.length - 1; i >= 0; i--) {
      const p = this.items[i];
      p.age += dt;
      if (p.age >= p.life) {
        this.parent.remove(p.sprite);
        p.sprite.material.dispose();
        this.items.splice(i, 1);
        continue;
      }
      if (p.kind === 'spark') p.vy -= 1.6 * dt;
      if (p.kind === 'crumb') p.vy -= 3.2 * dt;
      if (p.kind === 'glint') p.sprite.material.rotation += dt * 2.4;
      p.sprite.position.x += p.vx * dt;
      p.sprite.position.y += p.vy * dt;
      p.sprite.position.z += p.vz * dt;
      const fadeIn = clamp(p.age / 0.16, 0, 1);
      const fadeOut = clamp((p.life - p.age) / 0.25, 0, 1);
      const pop = fadeIn * (1.0 + (p.kind === 'zzz' ? Math.min(0.45, p.age * 0.25) : 0));
      p.sprite.scale.setScalar(p.size * Math.max(0.05, pop));
      p.sprite.material.opacity = fadeIn * fadeOut;
    }
  }
}

export function buildMochiBodyLathe(profilePts, zScale, steps = 48, radialSegs = 56) {
  const curve = new THREE.CatmullRomCurve3(
    profilePts.map(([r, y]) => new THREE.Vector3(r, y, 0)),
    false,
    'centripetal',
  );
  const outlinePts = curve.getSpacedPoints(180);
  const profile = curve.getSpacedPoints(steps).map((q) => new THREE.Vector2(Math.max(0, q.x), q.y));
  profile[0].x = 0;
  profile[profile.length - 1].x = 0;

  const bodyGeo = new THREE.LatheGeometry(profile, radialSegs);
  const bPos = bodyGeo.attributes.position;
  for (let i = 0; i < bPos.count; i++) {
    bPos.setZ(i, bPos.getZ(i) * zScale);
  }
  bodyGeo.computeVertexNormals();
  const bodyRest = new Float32Array(bPos.array);
  bodyGeo.setAttribute('rest', new THREE.BufferAttribute(bodyRest, 3));
  return { bodyGeo, bodyRest, outlinePts };
}

export function radiusAtY(outlinePts, y) {
  for (let i = 1; i < outlinePts.length; i++) {
    if (outlinePts[i].y >= y) {
      const a = outlinePts[i - 1];
      const b = outlinePts[i];
      const t = (y - a.y) / Math.max(1e-5, b.y - a.y);
      return mix(a.x, b.x, t);
    }
  }
  return 0;
}

export function mochiSurfaceZ(outlinePts, headCy, bodyH, zScale, x, headLocalY) {
  const r = radiusAtY(outlinePts, clamp(headCy + headLocalY, 0.05, bodyH - 0.02));
  const inside = Math.max(0.01, r * r - x * x);
  return Math.sqrt(inside) * zScale;
}

export function makeCurvedPatchGeo(outlinePts, headCy, bodyH, zScale, cx, cy, rx, ry, lift, segs = 18) {
  const geo = new THREE.PlaneGeometry(rx * 2, ry * 2, segs, segs);
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const lx = pos.getX(i);
    const ly = pos.getY(i);
    const x = cx + lx;
    const y = cy + ly;
    pos.setXYZ(i, x, y, mochiSurfaceZ(outlinePts, headCy, bodyH, zScale, x, y) + lift);
  }
  geo.computeVertexNormals();
  return geo;
}

export function deformMochiBody(bodyGeo, bodyRest, bodyH, lean, squash, puff, breath, typingBlend, nod) {
  const pos = bodyGeo.attributes.position;
  const xWiden = 1 + squash * 0.40 + puff * 0.08 + breath * 0.012;
  const zWiden = 1 + squash * 0.28 + breath * 0.012;
  for (let i = 0; i < pos.count; i++) {
    const rx = bodyRest[i * 3];
    const ry = bodyRest[i * 3 + 1];
    const rz = bodyRest[i * 3 + 2];
    const u = clamp(ry / bodyH, 0, 1);
    const sw = u * u * (3 - 2 * u);
    const band = smoothstep(0.05, 0.55, u) * (1 - 0.35 * smoothstep(0.7, 1.0, u));
    const xScale = mix(1.0, xWiden, band);
    const faceFrontMask = (ry > 1.15 && rz > 0) ? 0.0 : 1.0;
    const zScale = mix(1.0, zWiden, band * faceFrontMask);
    const x = rx * xScale + lean * sw * 0.44;
    const y = ry * (1 - squash * 0.24 * smoothstep(0.15, 0.95, u)) - Math.abs(nod) * 0.07 * smoothstep(0.5, 1.0, u);
    const z = rz * zScale + typingBlend * 0.07 * sw;
    pos.setXYZ(i, x, y, z);
  }
  pos.needsUpdate = true;
}

export function makeBlushTexture() {
  const c = document.createElement('canvas');
  c.width = 64;
  c.height = 64;
  const ctx = c.getContext('2d');
  const g = ctx.createRadialGradient(32, 32, 2, 32, 32, 30);
  g.addColorStop(0, 'rgba(244, 146, 166, 0.78)');
  g.addColorStop(0.55, 'rgba(244, 146, 166, 0.28)');
  g.addColorStop(1, 'rgba(244, 146, 166, 0)');
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 64, 64);
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

export function createCabochonEyeMaterial(side, u, scaleVec = [0.89, 0.85], tilt = -0.09) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uSide: { value: side },
      uScale: { value: new THREE.Vector2(scaleVec[0], scaleVec[1]) },
      uTilt: { value: side * tilt },
      uEyeTop: u.uEyeTop,
      uEyeBottom: u.uEyeBottom,
      uPupilCol: u.uPupilCol,
      uLashCol: u.uLashCol,
      uLook: u.uLook,
      uPupilRad: u.uPupilRad,
      uCross: u.uAngry,
      uSleepy: u.uSleepy,
      uCurious: u.uCurious,
      uDizzy: u.uDizzy,
      uDizzyPhase: u.uDizzyPhase,
      uCrossEye: u.uCrossEye,
      uShineAmt: u.uCatchlight,
      uLimbalAmt: u.uLimbalAmt,
    },
    transparent: true,
    depthTest: true,
    depthWrite: false,
    polygonOffset: true,
    polygonOffsetFactor: -2,
    polygonOffsetUnits: -2,
    vertexShader: `
      varying vec2 vEye;
      void main() {
        vEye = uv * 2.0 - 1.0;
        gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
      }
    `,
    fragmentShader: `
      uniform float uSide;
      uniform vec2 uScale;
      uniform float uTilt;
      uniform vec3 uEyeTop, uEyeBottom, uPupilCol, uLashCol;
      uniform vec2 uLook, uPupilRad;
      uniform float uCross, uSleepy, uCurious, uDizzy, uDizzyPhase, uCrossEye, uShineAmt, uLimbalAmt;
      varying vec2 vEye;

      void main() {
        float ct = cos(uTilt), st = sin(uTilt);
        vec2 rotEye = vec2(vEye.x * ct - vEye.y * st, vEye.x * st + vEye.y * ct);
        vec2 p = rotEye / max(uScale, vec2(0.05));

        float r = length(p);
        float aa = max(fwidth(r), 0.018);
        float outerMask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, r);
        if (outerMask < 0.004) discard;

        float lidAlpha = 1.0;
        float lashMask = 0.0;
        float lidShadow = 0.0;
        if (uCross > 0.01 || uSleepy > 0.01) {
          float crossY = uCross > 0.01 ? (mix(1.18, 0.20, uCross) + uSide * p.x * 0.36 * uCross) : 2.0;
          float restY = uSleepy > 0.01 ? mix(1.06, -0.05, uSleepy) : 2.0;
          float lidY = min(crossY, restY);
          float lidAmt = max(uCross, uSleepy);
          float lashH = 0.105 * smoothstep(0.05, 0.32, lidAmt);
          float lidDist = p.y - lidY;
          if (lidDist > lashH + aa) discard;
          lidAlpha = 1.0 - smoothstep(lashH - aa, lashH + aa, lidDist);
          lashMask = smoothstep(-aa, aa, lidDist);
          lidShadow = smoothstep(-0.24, 0.0, lidDist) * 0.22 * lidAmt;
        }

        float ty = clamp(0.5 - p.y * 0.5, 0.0, 1.0);
        vec3 col = mix(uEyeTop, uEyeBottom, ty);
        col *= mix(1.0, 0.88, smoothstep(0.26, 0.94, p.y));
        float crescent = smoothstep(0.08, 0.85, -p.y) * (1.0 - smoothstep(0.68, 0.94, r));
        col = mix(col, min(col * 1.18 + vec3(0.04), vec3(1.0)), crescent * 0.36);

        float limbal = smoothstep(0.84, 0.98, r);
        col = mix(col, col * 0.50 + vec3(0.01), limbal * uLimbalAmt);

        vec2 gaze = uLook * vec2(0.22, 0.18);
        gaze.x -= uSide * uCrossEye * 0.34;
        vec2 rad = mix(uPupilRad, vec2(0.54, 0.72), uCurious * 0.7);
        vec2 pd = (p - gaze) / max(rad, vec2(0.05));
        float pr = length(pd);
        float paa = max(fwidth(pr), 0.032);
        float pupilMask = (1.0 - smoothstep(1.0 - paa, 1.0 + paa, pr)) * (1.0 - smoothstep(0.90, 0.96, r));
        col = mix(col, uPupilCol, pupilMask);
        col *= (1.0 - lidShadow);

        float sAmt = clamp(uShineAmt + uCurious * 0.75, 0.0, 1.35);
        if (sAmt > 0.02) {
          vec2 d1 = p - (gaze * 0.42 + vec2(-0.28, 0.32));
          float r1 = 0.205 * sAmt;
          float h1 = 1.0 - smoothstep(r1 - 0.026, r1 + 0.020, length(d1));

          vec2 d2 = p - (gaze * 0.34 + vec2(0.29, -0.30));
          float r2 = 0.10 * sAmt;
          float h2 = 1.0 - smoothstep(r2 - 0.022, r2 + 0.018, length(d2));

          float h3 = 0.0;
          if (uCurious > 0.15) {
            vec2 d3 = p - (gaze * 0.30 + vec2(-0.36, -0.17));
            float r3 = 0.085 * uCurious;
            h3 = 1.0 - smoothstep(r3 - 0.020, r3 + 0.016, length(d3));
          }
          float hi = clamp(max(h1, max(h2, h3)), 0.0, 1.0) * (1.0 - smoothstep(0.90, 0.97, r));
          col = mix(col, vec3(1.0), hi * min(1.0, sAmt * 1.15));
        }

        if (uDizzy > 0.02) {
          float turns = 2.25;
          float ang = atan(p.y, p.x);
          float sc = r * turns + (uSide * ang - uDizzyPhase) / 6.2831853;
          float dArm = abs(fract(sc + 0.5) - 0.5);
          float fw = max(fwidth(r) * turns, 0.045);
          float armW = mix(0.24, 0.19, r);
          float armMask = 1.0 - smoothstep(armW - fw, armW + fw, dArm);
          float centerDot = 1.0 - smoothstep(0.06, 0.12, r);
          float spiralMask = max(armMask, centerDot) * (1.0 - smoothstep(0.84, 0.94, r));
          vec3 dizzyBg = min(mix(uEyeTop, uEyeBottom, ty) * 1.08 + vec3(0.03), vec3(1.0));
          vec3 dizzyCol = mix(dizzyBg, uPupilCol, spiralMask);
          col = mix(col, dizzyCol, uDizzy);
        }

        col = mix(col, uLashCol, lashMask);
        float alpha = outerMask * lidAlpha;
        if (alpha < 0.008) discard;
        gl_FragColor = vec4(col, alpha);
        #include <colorspace_fragment>
      }
    `,
  });
}

export function createSoftPlushMaterial(colorHex, options = {}) {
  const isDark = options.isDark ? 1.0 : 0.0;
  const rimBoost = options.rimBoost ?? 1.0;
  return new THREE.ShaderMaterial({
    uniforms: {
      uColor: { value: new THREE.Color(colorHex) },
      uIsDark: { value: isDark },
      uRimBoost: { value: rimBoost },
    },
    vertexShader: `
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uColor;
      uniform float uIsDark, uRimBoost;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vec3 col = uColor;
        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float fillLit = dot(n, vec3(0.7510, 0.3108, 0.5827));

        if (uIsDark > 0.5) {
          float velvetKey = pow(max(0.0, keyLit), 1.55);
          float velvetFill = max(0.0, fillLit) * 0.18;
          vec3 sheen = vec3(0.018, 0.020, 0.026) * (velvetKey + velvetFill) * uRimBoost;
          vec3 rimGlow = vec3(0.032, 0.035, 0.044) * pow(1.0 - ndv, 2.4) * uRimBoost;
          col += sheen + rimGlow;
        } else {
          // Bright zero-muddy wrapped studio lighting (keeps cream/pastels clean & glowing)
          float wrap = keyLit * 0.5 + 0.5;
          float shadeMul = mix(0.89, 1.06, smoothstep(0.08, 0.92, wrap));
          col *= shadeMul;
          col += vec3(0.030, 0.026, 0.022) * max(0.0, keyLit) * 0.42;
          col += vec3(0.018, 0.018, 0.022) * pow(1.0 - ndv, 2.6) * 0.45 * uRimBoost;
        }
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

export function makeBandanaTexture(bgHex, patternHex = '#FFFFFF', style = 'karakusa') {
  const c = document.createElement('canvas');
  c.width = 128;
  c.height = 128;
  const ctx = c.getContext('2d');
  ctx.fillStyle = bgHex;
  ctx.fillRect(0, 0, 128, 128);
  ctx.strokeStyle = patternHex;
  ctx.fillStyle = patternHex;
  ctx.lineWidth = 3.2;
  ctx.lineCap = 'round';
  ctx.globalAlpha = 0.88;

  if (style === 'dots') {
    for (let y = 16; y < 128; y += 32) {
      const off = ((y / 32) % 2) * 16;
      for (let x = 16 + off; x < 128; x += 32) {
        ctx.beginPath();
        ctx.arc(x % 128, y, 5.2, 0, Math.PI * 2);
        ctx.fill();
      }
    }
  } else {
    // Classic Japanese Karakusa swirl pattern
    for (let y = 20; y < 128; y += 44) {
      const off = ((y / 44) % 2) * 22;
      for (let x = 20 + off; x < 128; x += 44) {
        ctx.beginPath();
        for (let a = 0; a < Math.PI * 3.1; a += 0.25) {
          const r = 1.8 + a * 1.45;
          const px = x + Math.cos(a) * r;
          const py = y + Math.sin(a) * r;
          if (a === 0) ctx.moveTo(px, py);
          else ctx.lineTo(px, py);
        }
        ctx.stroke();
      }
    }
  }
  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = THREE.RepeatWrapping;
  tex.wrapT = THREE.RepeatWrapping;
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

export function ellipsoidSurfaceZ(rx, ry, rz, x, y) {
  const nx = x / Math.max(0.01, rx);
  const ny = y / Math.max(0.01, ry);
  return rz * Math.sqrt(Math.max(0.01, 1.0 - nx * nx - ny * ny));
}

export function makeEllipsoidPatchGeo(rx, ry, rz, cx, cy, halfW, halfH, lift, segs = 16) {
  const geo = new THREE.PlaneGeometry(halfW * 2, halfH * 2, segs, segs);
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = cx + pos.getX(i);
    const y = cy + pos.getY(i);
    pos.setXYZ(i, x, y, ellipsoidSurfaceZ(rx, ry, rz, x, y) + lift);
  }
  geo.computeVertexNormals();
  return geo;
}

// ------------------------------------------------------------------ Treats (零食罐)
// Small vinyl-toy snacks the pet nibbles in three bites. Built from primitives only, so every
// character gets a matching treat without any image assets.
function treatMat(color, opts = {}) {
  return new THREE.MeshPhysicalMaterial({
    color,
    roughness: opts.roughness ?? 0.48,
    metalness: 0,
    clearcoat: opts.clearcoat ?? 0.55,
    clearcoatRoughness: 0.32,
    sheen: opts.sheen ?? 0.25,
    sheenColor: new THREE.Color('#FFF6E8'),
    transparent: Boolean(opts.opacity && opts.opacity < 1),
    opacity: opts.opacity ?? 1,
    transmission: opts.transmission ?? 0,
  });
}

function buildFishTreat() {
  const g = new THREE.Group();
  const gold = treatMat('#E9A855');
  const body = new THREE.Mesh(new THREE.SphereGeometry(1, 28, 18), gold);
  body.scale.set(0.15, 0.072, 0.042);
  const tail = new THREE.Mesh(new THREE.ConeGeometry(0.07, 0.09, 3, 1), gold);
  tail.rotation.z = Math.PI / 2;
  tail.scale.set(1, 1, 0.45);
  tail.position.set(0.18, 0, 0);
  const belly = new THREE.Mesh(new THREE.SphereGeometry(1, 20, 12), treatMat('#F8D9A0'));
  belly.scale.set(0.1, 0.035, 0.03);
  belly.position.set(-0.01, -0.03, 0.016);
  const eye = new THREE.Mesh(new THREE.SphereGeometry(0.014, 12, 8), treatMat('#3A2418', { clearcoat: 1 }));
  eye.position.set(-0.095, 0.016, 0.034);
  const gill = new THREE.Mesh(new THREE.TorusGeometry(0.032, 0.006, 6, 16, Math.PI * 0.8), treatMat('#C47F36'));
  gill.position.set(-0.055, 0, 0.036);
  gill.rotation.z = -Math.PI * 0.4;
  g.add(body, tail, belly, eye, gill);
  return g;
}

function buildBoneTreat() {
  const g = new THREE.Group();
  const cookie = treatMat('#F1CB92', { clearcoat: 0.25, roughness: 0.62 });
  const shaft = new THREE.Mesh(new THREE.CapsuleGeometry(0.036, 0.17, 6, 14), cookie);
  shaft.rotation.z = Math.PI / 2;
  g.add(shaft);
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const knob = new THREE.Mesh(new THREE.SphereGeometry(0.048, 18, 12), cookie);
      knob.position.set(sx * 0.12, sy * 0.034, 0);
      g.add(knob);
    }
  }
  // two little icing dots
  const icing = treatMat('#FF9EB5', { clearcoat: 0.9 });
  for (const x of [-0.035, 0.035]) {
    const dot = new THREE.Mesh(new THREE.SphereGeometry(0.012, 10, 8), icing);
    dot.position.set(x, 0.006, 0.034);
    g.add(dot);
  }
  return g;
}

function buildGummyTreat() {
  const g = new THREE.Group();
  const jelly = treatMat('#FF6F9C', { opacity: 0.88, clearcoat: 1, roughness: 0.22, sheen: 0 });
  const berry = new THREE.Mesh(new THREE.SphereGeometry(0.08, 28, 18), jelly);
  berry.scale.set(0.95, 1.08, 0.82);
  berry.position.y = -0.01;
  const tip = new THREE.Mesh(new THREE.ConeGeometry(0.07, 0.07, 20), jelly);
  tip.rotation.x = Math.PI;
  tip.position.y = -0.075;
  tip.scale.set(0.95, 1, 0.82);
  const cap = new THREE.Mesh(new THREE.ConeGeometry(0.05, 0.03, 5), treatMat('#5CC46B', { clearcoat: 0.8 }));
  cap.position.y = 0.075;
  g.add(berry, tip, cap);
  const seedMat = treatMat('#FFF3C4', { clearcoat: 1 });
  for (const [x, y] of [[-0.03, 0.02], [0.03, 0.02], [0, -0.025], [-0.025, -0.05], [0.025, -0.05]]) {
    const s = new THREE.Mesh(new THREE.SphereGeometry(0.007, 8, 6), seedMat);
    s.position.set(x, y, 0.064);
    g.add(s);
  }
  return g;
}

function buildBatteryTreat() {
  const g = new THREE.Group();
  const shell = new THREE.Mesh(new THREE.CapsuleGeometry(0.046, 0.12, 6, 18), treatMat('#34D399', { clearcoat: 0.9 }));
  shell.rotation.z = Math.PI / 2;
  const band = new THREE.Mesh(new THREE.CylinderGeometry(0.048, 0.048, 0.05, 20), treatMat('#F8FAFC'));
  band.rotation.z = Math.PI / 2;
  band.position.x = -0.04;
  const nub = new THREE.Mesh(new THREE.CylinderGeometry(0.018, 0.018, 0.03, 14), treatMat('#CBD5E1', { clearcoat: 1 }));
  nub.rotation.z = Math.PI / 2;
  nub.position.x = 0.115;
  const boltMat = new THREE.MeshBasicMaterial({ color: '#FFF59E' });
  const bolt = new THREE.Mesh(new THREE.ConeGeometry(0.018, 0.05, 3), boltMat);
  bolt.position.set(0.03, 0.006, 0.046);
  bolt.rotation.z = -0.5;
  g.add(shell, band, nub, bolt);
  return g;
}

const TREAT_BUILDERS = {
  fish: buildFishTreat,
  bone: buildBoneTreat,
  gummy: buildGummyTreat,
  battery: buildBatteryTreat,
};

export class Treat3D {
  constructor() {
    this.group = new THREE.Group();
    this.group.visible = false;
    this.group.renderOrder = 25;
    this.variants = {};
    for (const [kind, build] of Object.entries(TREAT_BUILDERS)) {
      const v = build();
      v.visible = false;
      this.variants[kind] = v;
      this.group.add(v);
    }
    this.kind = 'fish';
    this.variants.fish.visible = true;
  }

  setKind(kind) {
    const k = TREAT_BUILDERS[kind] ? kind : 'fish';
    if (k === this.kind) return;
    this.variants[this.kind].visible = false;
    this.variants[k].visible = true;
    this.kind = k;
  }
}
