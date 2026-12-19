/**
 * Desk3D, StudioMic3D, Accessories3D & ParticlePool3D — Shared 3D stage props:
 * - Always-present tilted 65% mechanical keyboard with crisp printed legends & real VK -> keycap press
 * - Real sliding 3D pebble wireless mouse on the right with independent L/R button highlight & paw target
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
        indices.push(a, b, c, b, d, c);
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
    this._firstNormal = new THREE.Vector3(1, 0, 0);
    this._cos = Array.from({ length: cols }, (_, j) => Math.cos(2 * Math.PI * j / radialSegs));
    this._sin = Array.from({ length: cols }, (_, j) => Math.sin(2 * Math.PI * j / radialSegs));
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

    this._n.copy(this._firstNormal);
    for (let i = 0; i <= seg; i++) {
      const p = this._pts[i];
      const pPrev = this._pts[Math.max(0, i - 1)];
      const pNext = this._pts[Math.min(seg, i + 1)];
      this._t.subVectors(pNext, pPrev);
      if (this._t.lengthSq() < 1e-8) this._t.set(0, -1, 0);
      this._t.normalize();

      // Transport the ring orientation around the bend so neighboring rings stay aligned.
      this._n.addScaledVector(this._t, -this._n.dot(this._t));
      if (this._n.lengthSq() < 1e-6) {
        this._n.set(0, 1, 0);
        if (Math.abs(this._t.y) > 0.8) this._n.set(0, 0, 1);
        this._n.addScaledVector(this._t, -this._n.dot(this._t));
      }
      this._n.normalize();
      if (i === 0) this._firstNormal.copy(this._n);
      this._b.crossVectors(this._t, this._n).normalize();

      const r = Math.max(0.002, radiusFn(i / seg));
      for (let j = 0; j <= rad; j++) {
        const ca = this._cos[j];
        const sa = this._sin[j];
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

function addRoundedRectPath(path, cx, cy, w, h, r, clockwise = false) {
  const rad = clamp(r, 0.001, Math.min(w, h) * 0.49);
  const hw = w * 0.5;
  const hh = h * 0.5;
  if (!clockwise) {
    path.moveTo(cx - hw + rad, cy - hh);
    path.lineTo(cx + hw - rad, cy - hh);
    path.quadraticCurveTo(cx + hw, cy - hh, cx + hw, cy - hh + rad);
    path.lineTo(cx + hw, cy + hh - rad);
    path.quadraticCurveTo(cx + hw, cy + hh, cx + hw - rad, cy + hh);
    path.lineTo(cx - hw + rad, cy + hh);
    path.quadraticCurveTo(cx - hw, cy + hh, cx - hw, cy + hh - rad);
    path.lineTo(cx - hw, cy - hh + rad);
    path.quadraticCurveTo(cx - hw, cy - hh, cx - hw + rad, cy - hh);
  } else {
    path.moveTo(cx - hw + rad, cy - hh);
    path.quadraticCurveTo(cx - hw, cy - hh, cx - hw, cy - hh + rad);
    path.lineTo(cx - hw, cy + hh - rad);
    path.quadraticCurveTo(cx - hw, cy + hh, cx - hw + rad, cy + hh);
    path.lineTo(cx + hw - rad, cy + hh);
    path.quadraticCurveTo(cx + hw, cy + hh, cx + hw, cy + hh - rad);
    path.lineTo(cx + hw, cy - hh + rad);
    path.quadraticCurveTo(cx + hw, cy - hh, cx + hw - rad, cy - hh);
    path.lineTo(cx - hw + rad, cy - hh);
  }
}

function makeRoundedBoxGeometry(
  w,
  h,
  d,
  r = 0.04,
  smoothness = 4,
  bevelSize = r * 0.45,
  bevelThickness = r * 0.45,
  hole = null,
) {
  const shape = new THREE.Shape();
  addRoundedRectPath(shape, 0, 0, w, h, r, false);
  if (hole) {
    const holePath = new THREE.Path();
    addRoundedRectPath(holePath, hole.cx || 0, hole.cy || 0, hole.w, hole.h, hole.r ?? r * 0.6, true);
    shape.holes.push(holePath);
  }
  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: d,
    bevelEnabled: true,
    bevelSegments: smoothness,
    steps: 1,
    bevelSize,
    bevelThickness,
  });
  geo.center();
  return geo;
}

/** Sample a CCW (viewed from +Y) rounded-rectangle perimeter in XZ. */
function sampleRoundedPerimeterXZ(rx, rz, cornerFrac, ptsPerCorner = 7) {
  const cr = clamp(Math.min(rx, rz) * cornerFrac, 0.002, Math.min(rx, rz) * 0.92);
  const ix = Math.max(0, rx - cr);
  const iz = Math.max(0, rz - cr);
  const pts = [];
  const pushCorner = (cx, cz, fn) => {
    for (let k = 0; k < ptsPerCorner; k++) {
      const t = (k / (ptsPerCorner - 1)) * (Math.PI * 0.5);
      const p = fn(t);
      pts.push([cx + p[0], cz + p[1]]);
    }
  };
  pushCorner(ix, iz, (t) => [cr * Math.sin(t), cr * Math.cos(t)]);
  pushCorner(ix, -iz, (t) => [cr * Math.cos(t), -cr * Math.sin(t)]);
  pushCorner(-ix, -iz, (t) => [-cr * Math.sin(t), -cr * Math.cos(t)]);
  pushCorner(-ix, iz, (t) => [-cr * Math.cos(t), cr * Math.sin(t)]);
  return pts;
}

const KEYCAP_GEO_CACHE = new Map();

/** Sculpted pillowy MOA-profile PBT keycap geometry with 2 material groups (0=skirt, 1=concave top dish). */
function makeSculptedKeycapGeometry(w, h, d) {
  const key = `${w.toFixed(4)}_${h.toFixed(4)}_${d.toFixed(4)}`;
  if (KEYCAP_GEO_CACHE.has(key)) return KEYCAP_GEO_CACHE.get(key);

  const ptsPerCorner = 7;
  const N = ptsPerCorner * 4;
  const rings = [
    { y: -h * 0.50, sx: 1.00, sz: 1.00, cf: 0.24 },
    { y: -h * 0.08, sx: 0.94, sz: 0.93, cf: 0.27 },
    { y: +h * 0.26, sx: 0.87, sz: 0.85, cf: 0.30 },
    { y: +h * 0.44, sx: 0.81, sz: 0.78, cf: 0.34 },
    { y: +h * 0.50, sx: 0.74, sz: 0.71, cf: 0.38 },
    { y: +h * 0.484, sx: 0.38, sz: 0.38, cf: 0.44 },
  ];

  const pos = [];
  const uv = [];
  const topW = Math.max(0.01, w * 0.74);
  const topD = Math.max(0.01, d * 0.71);

  for (const ring of rings) {
    const perim = sampleRoundedPerimeterXZ(w * 0.5 * ring.sx, d * 0.5 * ring.sz, ring.cf, ptsPerCorner);
    for (let j = 0; j < N; j++) {
      const x = perim[j][0];
      const z = perim[j][1];
      pos.push(x, ring.y, z);
      uv.push(clamp(x / topW + 0.5, 0, 1), clamp(0.5 - z / topD, 0, 1));
    }
  }
  const centerIdx = pos.length / 3;
  pos.push(0, h * 0.478, 0);
  uv.push(0.5, 0.5);

  const sideIndices = [];
  for (let r = 0; r < 4; r++) {
    const r0 = r * N;
    const r1 = (r + 1) * N;
    for (let j = 0; j < N; j++) {
      const jn = (j + 1) % N;
      sideIndices.push(r0 + j, r0 + jn, r1 + jn, r0 + j, r1 + jn, r1 + j);
    }
  }

  const topIndices = [];
  const rRim = 4 * N;
  const rIn = 5 * N;
  for (let j = 0; j < N; j++) {
    const jn = (j + 1) % N;
    topIndices.push(rRim + j, rRim + jn, rIn + jn, rRim + j, rIn + jn, rIn + j);
    topIndices.push(rIn + j, rIn + jn, centerIdx);
  }

  const allIndices = sideIndices.concat(topIndices);
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
  geo.setIndex(allIndices);
  geo.addGroup(0, sideIndices.length, 0);
  geo.addGroup(sideIndices.length, topIndices.length, 1);
  geo.computeVertexNormals();
  geo.parameters = { width: w, height: h, depth: d };
  KEYCAP_GEO_CACHE.set(key, geo);
  return geo;
}

/** Sculpted satin-metal fluted cylinder knob drum. */
function makeFlutedKnobGeometry(radius = 0.036, height = 0.044, segs = 72, flutes = 18) {
  const pos = [];
  const indices = [];
  const pushRing = (y, radMul, fluteAmt) => {
    const start = pos.length / 3;
    for (let i = 0; i < segs; i++) {
      const a = (i / segs) * Math.PI * 2;
      const r = radius * (radMul + fluteAmt * Math.cos(a * flutes));
      pos.push(Math.sin(a) * r, y, Math.cos(a) * r);
    }
    return start;
  };
  const rBot = pushRing(-height * 0.5, 1.0, 0.035);
  const rMid = pushRing(height * 0.34, 0.99, 0.035);
  const rCham = pushRing(height * 0.50, 0.87, 0.0);
  const topCenter = pos.length / 3;
  pos.push(0, height * 0.50, 0);

  for (let i = 0; i < segs; i++) {
    const inx = (i + 1) % segs;
    indices.push(rBot + i, rBot + inx, rMid + inx, rBot + i, rMid + inx, rMid + i);
    indices.push(rMid + i, rMid + inx, rCham + inx, rMid + i, rCham + inx, rCham + i);
    indices.push(rCham + i, rCham + inx, topCenter);
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

/** Smooth ergonomic wireless pebble mouse dome with front recessed click tray. */
function makeMouseShellGeometry() {
  const N = 40;
  const radialSteps = 10;
  const pos = [];
  const indices = [];

  const evalHeight = (px, pz, r) => {
    const tz = clamp((pz + 0.212) / 0.424, 0, 1);
    const arch = Math.pow(Math.sin(Math.PI * clamp(0.06 + 0.88 * tz, 0, 1)), 0.82);
    const spineH = 0.022 + 0.068 * arch * mix(0.72, 1.12, smoothstep(0.0, 0.64, tz));
    let y = mix(-0.008, spineH, Math.pow(Math.max(0, 1 - r * r), 0.54));
    // Subtle recessed tray under front L/R click paddles
    const trayZ = smoothstep(-0.004, -0.028, pz) * smoothstep(-0.205, -0.175, pz);
    const trayX = 1 - smoothstep(0.116, 0.142, Math.abs(px));
    y -= 0.015 * trayZ * trayX;
    return y;
  };

  const centerIdx = 0;
  pos.push(0, evalHeight(0, 0, 0), 0);

  const ringStarts = [];
  for (let ri = 1; ri <= radialSteps; ri++) {
    const r = ri / radialSteps;
    const start = pos.length / 3;
    ringStarts.push(start);
    for (let j = 0; j < N; j++) {
      const a = (j / N) * Math.PI * 2;
      const ux = Math.sin(a);
      const uz = Math.cos(a);
      const pz = r * 0.212 * uz;
      const halfW = 0.158 * mix(0.87, 1.03, smoothstep(-0.21, 0.12, pz));
      const px = r * halfW * ux;
      pos.push(px, evalHeight(px, pz, r), pz);
    }
  }

  // Side skirt tucking softly into lower metallic base
  const skirtVerts = (y, rScale) => {
    const start = pos.length / 3;
    for (let j = 0; j < N; j++) {
      const a = (j / N) * Math.PI * 2;
      const ux = Math.sin(a);
      const uz = Math.cos(a);
      const pz = rScale * 0.212 * uz;
      const halfW = 0.158 * mix(0.87, 1.03, smoothstep(-0.21, 0.12, pz));
      const px = rScale * halfW * ux;
      pos.push(px, y, pz);
    }
    return start;
  };
  const skirtMid = skirtVerts(-0.017, 0.996);
  const skirtBot = skirtVerts(-0.027, 0.955);

  const rFirst = ringStarts[0];
  for (let j = 0; j < N; j++) {
    const jn = (j + 1) % N;
    indices.push(centerIdx, rFirst + j, rFirst + jn);
  }
  for (let ri = 0; ri < ringStarts.length - 1; ri++) {
    const r0 = ringStarts[ri];
    const r1 = ringStarts[ri + 1];
    for (let j = 0; j < N; j++) {
      const jn = (j + 1) % N;
      indices.push(r0 + j, r1 + j, r1 + jn, r0 + j, r1 + jn, r0 + jn);
    }
  }
  const rRim = ringStarts[ringStarts.length - 1];
  for (let j = 0; j < N; j++) {
    const jn = (j + 1) % N;
    indices.push(rRim + j, skirtMid + j, skirtMid + jn, rRim + j, skirtMid + jn, rRim + jn);
    indices.push(skirtMid + j, skirtBot + j, skirtBot + jn, skirtMid + j, skirtBot + jn, skirtMid + jn);
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

/** Contoured ergonomic L/R mouse click paddle flush with front nose curvature. */
function makeMouseButtonGeometry(side, capH = 0.024) {
  const w = 0.106;
  const d = 0.162;
  const ptsPerCorner = 7;
  const N = ptsPerCorner * 4;
  const warpPaddle = (x, z, yBase) => {
    // Taper nose slightly inward on the outer front corner
    const frontU = smoothstep(0.0, -d * 0.48, z);
    const outerSide = side * x > 0 ? 1 : 0;
    const tx = x - side * 0.016 * frontU * outerSide;
    const crown = Math.max(0, 1 - (tx / (w * 0.62)) ** 2 * 0.45 - (z / (d * 0.64)) ** 2 * 0.35);
    const slope = -z * 0.10;
    return [tx, yBase + slope + (crown - 1) * 0.008, z];
  };

  const rings = [
    { y: -capH * 0.50, sx: 1.00, sz: 1.00, cf: 0.34 },
    { y: +capH * 0.12, sx: 0.97, sz: 0.98, cf: 0.36 },
    { y: +capH * 0.50, sx: 0.89, sz: 0.91, cf: 0.40 },
    { y: +capH * 0.50, sx: 0.48, sz: 0.52, cf: 0.44 },
  ];
  const pos = [];
  const indices = [];
  for (const ring of rings) {
    const perim = sampleRoundedPerimeterXZ(w * 0.5 * ring.sx, d * 0.5 * ring.sz, ring.cf, ptsPerCorner);
    for (let j = 0; j < N; j++) {
      const pt = warpPaddle(perim[j][0], perim[j][1], ring.y);
      pos.push(pt[0], pt[1], pt[2]);
    }
  }
  const centerIdx = pos.length / 3;
  pos.push(0, +capH * 0.50, 0);

  for (let r = 0; r < 3; r++) {
    const r0 = r * N;
    const r1 = (r + 1) * N;
    for (let j = 0; j < N; j++) {
      const jn = (j + 1) % N;
      indices.push(r0 + j, r0 + jn, r1 + jn, r0 + j, r1 + jn, r1 + j);
    }
  }
  const rIn = 3 * N;
  for (let j = 0; j < N; j++) {
    const jn = (j + 1) % N;
    indices.push(rIn + j, rIn + jn, centerIdx);
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  geo.parameters = { width: w, height: capH, depth: d };
  return geo;
}

const KEYCAP_TEX_CACHE = new Map();

function drawMicroIcon(ctx, iconKind, glyphHex, accentBarHex) {
  ctx.save();
  ctx.fillStyle = glyphHex;
  ctx.strokeStyle = glyphHex;
  ctx.lineCap = 'round';
  ctx.lineJoin = 'round';

  if (iconKind === 'paw') {
    ctx.beginPath();
    ctx.ellipse(64, 73, 17, 13, 0, 0, Math.PI * 2);
    ctx.fill();
    for (const [tx, ty, rx, ry, rot] of [
      [42, 53, 6.2, 8.2, -0.35],
      [64, 46, 6.5, 8.8, 0.0],
      [86, 53, 6.2, 8.2, 0.35],
    ]) {
      ctx.beginPath();
      ctx.ellipse(tx, ty, rx, ry, rot, 0, Math.PI * 2);
      ctx.fill();
    }
  } else if (iconKind === 'star') {
    ctx.beginPath();
    for (let i = 0; i < 8; i++) {
      const r = i % 2 === 0 ? 25 : 9;
      const a = (i * Math.PI) / 4 - Math.PI / 2;
      const x = 64 + Math.cos(a) * r;
      const y = 64 + Math.sin(a) * r;
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.closePath();
    ctx.fill();
  } else if (iconKind === 'spark') {
    ctx.beginPath();
    ctx.moveTo(64, 37);
    ctx.quadraticCurveTo(64, 64, 91, 64);
    ctx.quadraticCurveTo(64, 64, 64, 91);
    ctx.quadraticCurveTo(64, 64, 37, 64);
    ctx.quadraticCurveTo(64, 64, 64, 37);
    ctx.fill();
  } else if (iconKind === 'enter') {
    ctx.lineWidth = 7.5;
    ctx.beginPath();
    ctx.moveTo(84, 48);
    ctx.lineTo(84, 67);
    ctx.quadraticCurveTo(84, 73, 77, 73);
    ctx.lineTo(44, 73);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(54, 61);
    ctx.lineTo(41, 73);
    ctx.lineTo(54, 85);
    ctx.stroke();
  } else if (iconKind === 'space') {
    ctx.fillStyle = accentBarHex || glyphHex;
    ctx.beginPath();
    ctx.roundRect(41, 61, 46, 7, 3.5);
    ctx.fill();
  } else if (iconKind === 'homing') {
    ctx.fillStyle = accentBarHex || glyphHex;
    ctx.beginPath();
    ctx.roundRect(48, 86, 32, 6, 3);
    ctx.fill();
  } else if (iconKind === 'bs') {
    ctx.lineWidth = 6.5;
    ctx.beginPath();
    ctx.moveTo(77, 64);
    ctx.lineTo(49, 64);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(60, 52);
    ctx.lineTo(47, 64);
    ctx.lineTo(60, 76);
    ctx.stroke();
  } else if (iconKind === 'shift') {
    ctx.lineWidth = 6.5;
    ctx.beginPath();
    ctx.moveTo(50, 68);
    ctx.lineTo(64, 53);
    ctx.lineTo(78, 68);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(64, 55);
    ctx.lineTo(64, 78);
    ctx.stroke();
  } else if (iconKind === 'up' || iconKind === 'down' || iconKind === 'left' || iconKind === 'right') {
    const rot = iconKind === 'up' ? 0 : iconKind === 'right' ? Math.PI * 0.5 : iconKind === 'down' ? Math.PI : -Math.PI * 0.5;
    ctx.translate(64, 64);
    ctx.rotate(rot);
    ctx.beginPath();
    ctx.moveTo(0, -13);
    ctx.lineTo(13, 10);
    ctx.lineTo(-13, 10);
    ctx.closePath();
    ctx.fill();
  }
  ctx.restore();
}

function makeKeycapIconTexture(themeKey, iconKind, bgHex, glyphHex, accentBarHex) {
  const cacheKey = `${themeKey}:${iconKind}:${bgHex}:${glyphHex}:${accentBarHex || ''}`;
  if (KEYCAP_TEX_CACHE.has(cacheKey)) return KEYCAP_TEX_CACHE.get(cacheKey);

  const c = document.createElement('canvas');
  c.width = 128;
  c.height = 128;
  const ctx = c.getContext('2d');
  ctx.fillStyle = bgHex;
  ctx.fillRect(0, 0, 128, 128);

  // Subtle concave MOA dish shading: soft upper lip sheen & gentle center pocket
  const grad = ctx.createRadialGradient(64, 60, 8, 64, 64, 78);
  grad.addColorStop(0.0, 'rgba(0, 0, 0, 0.045)');
  grad.addColorStop(0.58, 'rgba(255, 255, 255, 0.01)');
  grad.addColorStop(1.0, 'rgba(255, 255, 255, 0.14)');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, 128, 128);

  if (iconKind && iconKind !== 'plain') {
    drawMicroIcon(ctx, iconKind, glyphHex, accentBarHex);
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  KEYCAP_TEX_CACHE.set(cacheKey, tex);
  return tex;
}

export const DESK_THEMES = {
  rongrong: {
    caseBody: '#FAF4EA', caseTrim: '#D6A87C', plate: '#E7DDD0', knobCap: '#E5BD96',
    alphaTop: '#FFFDF8', alphaSide: '#EFE5D5', modTop: '#EFE4D3', modSide: '#DDD0BC',
    accent1Top: '#EA7E5D', accent1Side: '#C85E3F', accent2Top: '#F3B27A', accent2Side: '#D58F56',
    spaceTop: '#FFF9EF', spaceSide: '#EADCC8', spaceBar: '#EA7E5D', glyph: '#7A6454', glow: '#FF9E7A',
    mouseShell: '#FBF7EF', mouseBtn: '#FFFFFF', mouseWheel: '#DFB68E', mouseWell: '#CBB9A6', escIcon: 'paw',
  },
  shiba: {
    caseBody: '#F4EDE0', caseTrim: '#B7A284', plate: '#DFD6C5', knobCap: '#C6AF8D',
    alphaTop: '#FFFDF7', alphaSide: '#EBE1CF', modTop: '#EAE0CE', modSide: '#D6C8B2',
    accent1Top: '#E59746', accent1Side: '#C2772D', accent2Top: '#71B491', accent2Side: '#539472',
    spaceTop: '#F9F3E6', spaceSide: '#E3D7C2', spaceBar: '#E59746', glyph: '#6B5C4B', glow: '#F2AE63',
    mouseShell: '#F7F2E8', mouseBtn: '#FFFDF9', mouseWheel: '#B89E7C', mouseWell: '#C8BAA4', escIcon: 'paw',
  },
  rabbit: {
    caseBody: '#FBF3F5', caseTrim: '#CFA3B0', plate: '#ECDDE2', knobCap: '#DDB4C0',
    alphaTop: '#FFFCFD', alphaSide: '#F2E5E9', modTop: '#F3E3E8', modSide: '#E0CBD2',
    accent1Top: '#DF7F98', accent1Side: '#BC5F78', accent2Top: '#ECABB9', accent2Side: '#CA8697',
    spaceTop: '#FFF8FA', spaceSide: '#EEDAE0', spaceBar: '#DF7F98', glyph: '#7D606A', glow: '#F094AD',
    mouseShell: '#FCF6F8', mouseBtn: '#FFFFFF', mouseWheel: '#D1A0AE', mouseWell: '#CFB6BF', escIcon: 'paw',
  },
  penguin: {
    caseBody: '#F3F7FC', caseTrim: '#9BB4CD', plate: '#DCE5F0', knobCap: '#AEC6DE',
    alphaTop: '#FCFDFE', alphaSide: '#E5ECF4', modTop: '#E2EBF4', modSide: '#CBD8E6',
    accent1Top: '#569CD6', accent1Side: '#3C7EB5', accent2Top: '#F2B864', accent2Side: '#CE9443',
    spaceTop: '#F6FAFE', spaceSide: '#DCE6F1', spaceBar: '#569CD6', glyph: '#52657A', glow: '#78BCEE',
    mouseShell: '#F6F9FD', mouseBtn: '#FFFFFF', mouseWheel: '#99B6D1', mouseWell: '#B9CADB', escIcon: 'star',
  },
  'xiaozhi:cyber': {
    caseBody: '#222A38', caseTrim: '#5B6D86', plate: '#171D28', knobCap: '#7A8CA5',
    alphaTop: '#2E394B', alphaSide: '#1F2735', modTop: '#263040', modSide: '#1B222E',
    accent1Top: '#2ED3A8', accent1Side: '#1BA883', accent2Top: '#38BDF8', accent2Side: '#1F95CB',
    spaceTop: '#333F52', spaceSide: '#232C3B', spaceBar: '#34E8B0', glyph: '#AEBFD4', glow: '#34E8B0',
    mouseShell: '#252E3D', mouseBtn: '#313C4E', mouseWheel: '#34E8B0', mouseWell: '#151B24', escIcon: 'spark',
  },
  'xiaozhi:snow': {
    caseBody: '#EFF4FB', caseTrim: '#A4B8D4', plate: '#D7E2F0', knobCap: '#B8CAE2',
    alphaTop: '#FFFFFF', alphaSide: '#E1E9F4', modTop: '#DFE8F5', modSide: '#C7D5E8',
    accent1Top: '#38BDF8', accent1Side: '#1E96CE', accent2Top: '#60A5FA', accent2Side: '#3E82D6',
    spaceTop: '#F7FAFF', spaceSide: '#DAE4F2', spaceBar: '#38BDF8', glyph: '#546880', glow: '#5AC8FA',
    mouseShell: '#F5F9FF', mouseBtn: '#FFFFFF', mouseWheel: '#60A5FA', mouseWell: '#BAC9DC', escIcon: 'spark',
  },
  'xiaozhi:amber': {
    caseBody: '#29221E', caseTrim: '#9F7A54', plate: '#1D1815', knobCap: '#BA9064',
    alphaTop: '#382E28', alphaSide: '#28211C', modTop: '#2F2722', modSide: '#221C18',
    accent1Top: '#FFB84D', accent1Side: '#D48F29', accent2Top: '#F08C4B', accent2Side: '#C4682E',
    spaceTop: '#3D322B', spaceSide: '#2B231E', spaceBar: '#FFB84D', glyph: '#CFBFA9', glow: '#FFB84D',
    mouseShell: '#2D2521', mouseBtn: '#3B302A', mouseWheel: '#FFB84D', mouseWell: '#181412', escIcon: 'spark',
  },
  'xiaozhi:sakura': {
    caseBody: '#F8DFE9', caseTrim: '#D79BB2', plate: '#E9C8D5', knobCap: '#E5B0C4',
    alphaTop: '#FFF9FB', alphaSide: '#F2DCE5', modTop: '#F3D6E2', modSide: '#E0BAC9',
    accent1Top: '#FF6B9D', accent1Side: '#D94B7C', accent2Top: '#F48FB1', accent2Side: '#D16C90',
    spaceTop: '#FFF5F8', spaceSide: '#EED2DD', spaceBar: '#FF6B9D', glyph: '#7F5969', glow: '#FF85B0',
    mouseShell: '#FAE6EE', mouseBtn: '#FFFBFD', mouseWheel: '#FF6B9D', mouseWell: '#CEABB9', escIcon: 'spark',
  },
};

// Authentic 65% + top-right rotary knob layout: each row sums to exact 13.4u
const ROW_TOTAL_UNITS = 13.4;
const KEY_ROWS = [
  [
    { id: 'esc', u: 1.0, role: 'accent1', icon: 'esc' },
    { id: '1', u: 1.0, role: 'alpha', icon: 'plain' }, { id: '2', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: '3', u: 1.0, role: 'alpha', icon: 'plain' }, { id: '4', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: '5', u: 1.0, role: 'alpha', icon: 'plain' }, { id: '6', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: '7', u: 1.0, role: 'alpha', icon: 'plain' }, { id: '8', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: '9', u: 1.0, role: 'alpha', icon: 'plain' }, { id: '0', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'bs', u: 1.4, role: 'mod', icon: 'bs' },
  ],
  [
    { id: 'tab', u: 1.3, role: 'mod', icon: 'plain' },
    { id: 'q', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'w', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'e', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'r', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 't', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'y', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'u', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'i', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'o', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'p', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'bsl', u: 1.1, role: 'mod', icon: 'plain' }, { id: 'del', u: 1.0, role: 'mod', icon: 'plain' },
  ],
  [
    { id: 'cap', u: 1.5, role: 'mod', icon: 'plain' },
    { id: 'a', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 's', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'd', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'f', u: 1.0, role: 'alpha', icon: 'homing' },
    { id: 'g', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'h', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'j', u: 1.0, role: 'alpha', icon: 'homing' }, { id: 'k', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'l', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'ent', u: 1.9, role: 'accent2', icon: 'enter' },
    { id: 'pgup', u: 1.0, role: 'mod', icon: 'plain' },
  ],
  [
    { id: 'lsh', u: 1.4, role: 'mod', icon: 'shift' },
    { id: 'z', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'x', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'c', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'v', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'b', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'n', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'm', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'com', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'dot', u: 1.0, role: 'alpha', icon: 'plain' }, { id: 'sl', u: 1.0, role: 'alpha', icon: 'plain' },
    { id: 'up', u: 1.0, role: 'mod', icon: 'up' }, { id: 'pgdn', u: 1.0, role: 'mod', icon: 'plain' },
  ],
  [
    { id: 'lct', u: 1.25, role: 'mod', icon: 'plain' },
    { id: 'fn', u: 1.05, role: 'mod', icon: 'plain' },
    { id: 'lalt', u: 1.1, role: 'mod', icon: 'plain' },
    { id: 'spc', u: 5.8, role: 'space', icon: 'space' },
    { id: 'ralt', u: 1.2, role: 'mod', icon: 'plain' },
    { id: 'left', u: 1.0, role: 'mod', icon: 'left' },
    { id: 'down', u: 1.0, role: 'mod', icon: 'down' },
    { id: 'right', u: 1.0, role: 'mod', icon: 'right' },
  ],
];

const VK_TO_KEY_ID = {
  0x1B: 'esc', 0x08: 'bs', 0x09: 'tab', 0x14: 'cap', 0x0D: 'ent', 0x20: 'spc',
  0x10: 'lsh', 0xA0: 'lsh', 0xA1: 'lsh', 0x11: 'lct', 0xA2: 'lct', 0xA3: 'lct',
  0x12: 'lalt', 0xA4: 'lalt', 0xA5: 'ralt',
  0x25: 'left', 0x26: 'up', 0x27: 'right', 0x28: 'down',
  0x2E: 'del', 0x21: 'pgup', 0x22: 'pgdn',
  0xBC: 'com', 0xBE: 'dot', 0xBF: 'sl', 0xDC: 'bsl',
  0xBA: 'l', 0xDE: 'ent', 0xDB: 'p', 0xDD: 'bsl', 0xBD: '0', 0xBB: 'bs',
  0xC0: 'esc', 0x6A: '8', 0x6B: 'bs', 0x6D: '0', 0x6E: 'dot', 0x6F: 'sl',
};
for (let c = 0x30; c <= 0x39; c++) VK_TO_KEY_ID[c] = String.fromCharCode(c);
for (let c = 0x41; c <= 0x5A; c++) VK_TO_KEY_ID[c] = String.fromCharCode(c).toLowerCase();
for (let n = 0; n <= 9; n++) VK_TO_KEY_ID[0x60 + n] = String(n);

// Legends on the pet's US-style keyboard. IME composition stays in the focused app.
const KEY_LEGENDS = {
  0x08: '⌫', 0x09: '⇥', 0x0D: '↵', 0x20: '␣',
  0x25: '←', 0x26: '↑', 0x27: '→', 0x28: '↓',
  0x6A: '*', 0x6B: '+', 0x6D: '-', 0x6E: '.', 0x6F: '/',
  0xBA: ';:', 0xBB: '=+', 0xBC: ',<', 0xBD: '-_', 0xBE: '.>', 0xBF: '/?',
  0xC0: '`~', 0xDB: '[{', 0xDC: '\\|', 0xDD: ']}', 0xDE: `'"`,
};

export function keyLegend(vk, shift = false, caps = false) {
  if (vk >= 0x41 && vk <= 0x5A) {
    const letter = String.fromCharCode(vk);
    return shift !== caps ? letter : letter.toLowerCase();
  }
  if (vk >= 0x30 && vk <= 0x39) return (shift ? ')!@#$%^&*(' : '0123456789')[vk - 0x30];
  if (vk >= 0x60 && vk <= 0x69) return String(vk - 0x60);
  const legend = KEY_LEGENDS[vk] || '';
  return (shift && legend[1]) || legend.charAt(0);
}

export class Desk3D {
  constructor() {
    this.group = new THREE.Group();
    this.keys = [];
    this.keyById = new Map();
    this.heldVks = new Map();
    this.movingKeys = new Set();
    this._activeThemeKey = '';
    this._knobAngle = 0.25;
    this._knobTarget = 0.25;

    // ---- 1) Custom Sculpted 65% Mechanical Keyboard + Rotary Knob (facing the pet at z=0) ----
    this.deck = new THREE.Group();
    this.deck.position.set(-0.22, 0.082, 0.82);
    this.deck.rotation.set(0.20, -0.015, 0.0);
    this.group.add(this.deck);

    this.deckBody = new THREE.Group();
    this.deckBody.rotation.y = Math.PI;
    this.deck.add(this.deckBody);

    const kbShadow = new THREE.Mesh(
      new THREE.PlaneGeometry(1.98, 0.96),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.56 }),
    );
    kbShadow.rotation.x = -Math.PI / 2;
    kbShadow.position.set(0, -0.056, 0.04);
    this.deck.add(kbShadow);

    this.caseTrimMat = new THREE.MeshStandardMaterial({ color: '#D6A87C', roughness: 0.34, metalness: 0.42 });
    this.caseBodyMat = new THREE.MeshStandardMaterial({ color: '#FAF4EA', roughness: 0.42, metalness: 0.06 });
    this.plateMat = new THREE.MeshStandardMaterial({ color: '#E7DDD0', roughness: 0.58, metalness: 0.08 });
    this.knobCapMat = new THREE.MeshStandardMaterial({ color: '#E5BD96', roughness: 0.28, metalness: 0.48 });
    this.ledMat = new THREE.MeshStandardMaterial({
      color: '#FFFFFF',
      roughness: 0.25,
      emissive: new THREE.Color('#FF9E7A'),
      emissiveIntensity: 0.55,
    });

    // Two-tone stepped chassis: satin metallic base + recessed hollow top bezel
    const baseGeo = makeRoundedBoxGeometry(1.56, 0.61, 0.022, 0.052, 4, 0.014, 0.010);
    baseGeo.rotateX(Math.PI / 2);
    const caseBase = new THREE.Mesh(baseGeo, this.caseTrimMat);
    caseBase.position.y = -0.026;
    this.deckBody.add(caseBase);

    const topGeo = makeRoundedBoxGeometry(1.60, 0.635, 0.036, 0.055, 4, 0.018, 0.012, {
      w: 1.505,
      h: 0.555,
      r: 0.024,
    });
    topGeo.rotateX(Math.PI / 2);
    const caseTop = new THREE.Mesh(topGeo, this.caseBodyMat);
    caseTop.position.y = 0.008;
    this.deckBody.add(caseTop);

    const plate = new THREE.Mesh(new THREE.PlaneGeometry(1.49, 0.54), this.plateMat);
    plate.rotation.x = -Math.PI / 2;
    plate.position.y = 0.026;
    this.deckBody.add(plate);

    // Subtle status LED indicator dots on viewer-side bezel lip (beside ESC once rotated 180°)
    const ledGeo = new THREE.SphereGeometry(0.0068, 10, 8);
    for (let i = 0; i < 3; i++) {
      const dot = new THREE.Mesh(ledGeo, this.ledMat);
      dot.scale.set(1.0, 0.45, 1.0);
      dot.position.set(-0.66 + i * 0.026, 0.036, -0.295);
      this.deckBody.add(dot);
    }

    this.roleSideMats = {
      alpha: new THREE.MeshStandardMaterial({ color: '#EFE5D5', roughness: 0.46, metalness: 0.03 }),
      mod: new THREE.MeshStandardMaterial({ color: '#DDD0BC', roughness: 0.46, metalness: 0.03 }),
      accent1: new THREE.MeshStandardMaterial({ color: '#C85E3F', roughness: 0.42, metalness: 0.04 }),
      accent2: new THREE.MeshStandardMaterial({ color: '#D58F56', roughness: 0.42, metalness: 0.04 }),
      space: new THREE.MeshStandardMaterial({ color: '#EADCC8', roughness: 0.46, metalness: 0.03 }),
    };

    const totalW = 1.44;
    const totalD = 0.50;
    const unitW = totalW / ROW_TOTAL_UNITS;
    const rowH = totalD / 5;
    const capH = 0.054;

    for (let r = 0; r < KEY_ROWS.length; r++) {
      const row = KEY_ROWS[r];
      let cursor = -totalW * 0.5;
      const z = -totalD * 0.5 + (r + 0.5) * rowH;

      for (const spec of row) {
        const slotW = spec.u * unitW;
        const w = slotW - 0.011;
        const d = rowH - 0.012;
        const x = cursor + slotW * 0.5;
        cursor += slotW;

        const sideMat = this.roleSideMats[spec.role] || this.roleSideMats.alpha;
        const topMat = new THREE.MeshStandardMaterial({
          roughness: 0.42,
          metalness: 0.03,
          emissive: new THREE.Color('#FF9E7A'),
          emissiveIntensity: 0,
        });

        const geo = makeSculptedKeycapGeometry(w, capH, d);
        const mesh = new THREE.Mesh(geo, [sideMat, topMat]);
        const baseY = 0.052;
        mesh.position.set(x, baseY, z);
        this.deckBody.add(mesh);

        const idx = this.keys.length;
        const info = {
          idx,
          id: spec.id,
          role: spec.role,
          icon: spec.icon,
          mesh,
          topMat,
          baseY,
          halfHeight: capH / 2,
          depth: 0,
          holds: 0,
          tapLeft: 0,
          x,
          z,
          side: x < 0 ? 1 : 0,
          isSpace: spec.id === 'spc',
        };
        this.keys.push(info);
        this.keyById.set(spec.id, info);
      }
    }

    // Top-right fluted satin-metal rotary encoder knob (occupies rightmost 1.0u of Row 0)
    const knobX = -totalW * 0.5 + 12.9 * unitW;
    const knobZ = -totalD * 0.5 + 0.5 * rowH;
    this.knobBase = new THREE.Group();
    this.knobBase.position.set(knobX, 0.028, knobZ);
    this.deckBody.add(this.knobBase);

    const knobCollar = new THREE.Mesh(new THREE.CylinderGeometry(0.043, 0.045, 0.012, 24), this.plateMat);
    knobCollar.position.y = 0.005;
    this.knobGroup = new THREE.Group();
    this.knobGroup.position.y = 0.027;
    const knobDrum = new THREE.Mesh(makeFlutedKnobGeometry(0.036, 0.042), this.knobCapMat);
    const knobIndicator = new THREE.Mesh(new THREE.SphereGeometry(0.0052, 8, 8), this.ledMat);
    knobIndicator.scale.set(1, 0.5, 1);
    knobIndicator.position.set(0, 0.022, -0.019);
    this.knobGroup.add(knobDrum, knobIndicator);
    this.knobBase.add(knobCollar, this.knobGroup);

    // ---- 2) Sculpted Ergonomic Wireless Pebble Mouse on Right (x ~ 0.78, z ~ 0.78) ----
    this.mouseHome = new THREE.Vector3(0.78, 0.072, 0.78);
    this.mousePos = this.mouseHome.clone();
    this.mouseTarget = this.mouseHome.clone();
    this.mouseGroup = new THREE.Group();
    this.mouseGroup.position.copy(this.mouseHome);
    this.mouseGroup.rotation.set(0.14, -0.08, 0);
    this.group.add(this.mouseGroup);

    const mShadow = new THREE.Mesh(
      new THREE.PlaneGeometry(0.54, 0.64),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.54 }),
    );
    mShadow.rotation.x = -Math.PI / 2;
    mShadow.position.set(0, -0.044, 0);
    this.mouseGroup.add(mShadow);

    const mBaseGeo = makeRoundedBoxGeometry(0.285, 0.39, 0.014, 0.125, 5, 0.012, 0.008);
    mBaseGeo.rotateX(Math.PI / 2);
    const mBase = new THREE.Mesh(mBaseGeo, this.caseTrimMat);
    mBase.position.y = -0.028;

    this.mouseBody = new THREE.Group();
    this.mouseBody.rotation.y = Math.PI;
    this.mouseGroup.add(this.mouseBody);

    this.mouseShellMat = new THREE.MeshStandardMaterial({ color: '#FBF7EF', roughness: 0.36, metalness: 0.04 });
    const mShell = new THREE.Mesh(makeMouseShellGeometry(), this.mouseShellMat);

    this.mouseLMat = new THREE.MeshStandardMaterial({
      color: '#FFFFFF',
      roughness: 0.32,
      metalness: 0.03,
      emissive: new THREE.Color('#FF9E7A'),
      emissiveIntensity: 0,
    });
    this.mouseRMat = new THREE.MeshStandardMaterial({
      color: '#FFFFFF',
      roughness: 0.32,
      metalness: 0.03,
      emissive: new THREE.Color('#EA7E5D'),
      emissiveIntensity: 0,
    });

    this.mouseLBtn = new THREE.Mesh(makeMouseButtonGeometry(-1, 0.024), this.mouseLMat);
    this.mouseLBtn.position.set(-0.064, 0.056, -0.108);

    this.mouseRBtn = new THREE.Mesh(makeMouseButtonGeometry(1, 0.024), this.mouseRMat);
    this.mouseRBtn.position.set(0.064, 0.056, -0.108);

    this.mouseWellMat = new THREE.MeshStandardMaterial({ color: '#CBB9A6', roughness: 0.65, metalness: 0.05 });
    const wheelWell = new THREE.Mesh(
      makeRoundedBoxGeometry(0.028, 0.072, 0.014, 0.012, 3, 0.003, 0.003),
      this.mouseWellMat,
    );
    wheelWell.rotation.x = Math.PI / 2;
    wheelWell.position.set(0, 0.048, -0.114);

    this.mouseWheelMat = new THREE.MeshStandardMaterial({ color: '#DFB68E', roughness: 0.34, metalness: 0.35 });
    const wheel = new THREE.Mesh(new THREE.CylinderGeometry(0.027, 0.027, 0.022, 22), this.mouseWheelMat);
    wheel.rotation.z = Math.PI / 2;
    wheel.position.set(0, 0.058, -0.114);

    const dpiDot = new THREE.Mesh(new THREE.SphereGeometry(0.0055, 8, 8), this.ledMat);
    dpiDot.scale.set(1.0, 0.45, 1.0);
    dpiDot.position.set(0, 0.068, -0.056);

    this.mouseBody.add(mBase, mShell, this.mouseLBtn, this.mouseRBtn, wheelWell, wheel, dpiDot);
    this._lbtn = false;
    this._rbtn = false;

    this.setTheme('rongrong', 'calico');
  }

  setTheme(charId, skinId) {
    const themeKey = charId === 'xiaozhi'
      ? (DESK_THEMES[`xiaozhi:${skinId || 'cyber'}`] ? `xiaozhi:${skinId || 'cyber'}` : 'xiaozhi:cyber')
      : (DESK_THEMES[charId] ? charId : 'rongrong');
    if (themeKey === this._activeThemeKey) return;
    this._activeThemeKey = themeKey;
    const t = DESK_THEMES[themeKey];

    this.caseBodyMat.color.set(t.caseBody);
    this.caseTrimMat.color.set(t.caseTrim);
    this.plateMat.color.set(t.plate);
    this.knobCapMat.color.set(t.knobCap);
    this.ledMat.emissive.set(t.glow);
    this.ledMat.color.set(t.accent1Top);

    this.roleSideMats.alpha.color.set(t.alphaSide);
    this.roleSideMats.mod.color.set(t.modSide);
    this.roleSideMats.accent1.color.set(t.accent1Side);
    this.roleSideMats.accent2.color.set(t.accent2Side);
    this.roleSideMats.space.color.set(t.spaceSide);

    this.mouseShellMat.color.set(t.mouseShell);
    this.mouseLMat.color.set(t.mouseBtn);
    this.mouseRMat.color.set(t.mouseBtn);
    this.mouseLMat.emissive.set(t.glow);
    this.mouseRMat.emissive.set(t.accent1Top);
    this.mouseWheelMat.color.set(t.mouseWheel);
    this.mouseWellMat.color.set(t.mouseWell);

    for (const key of this.keys) {
      const bg = key.role === 'accent1'
        ? t.accent1Top
        : key.role === 'accent2'
          ? t.accent2Top
          : key.role === 'mod'
            ? t.modTop
            : key.role === 'space'
              ? t.spaceTop
              : t.alphaTop;
      const fg = (key.role === 'accent1' || key.role === 'accent2') ? '#FFFFFF' : t.glyph;
      const icon = key.icon === 'esc' ? t.escIcon : key.icon;
      key.topMat.map = makeKeycapIconTexture(themeKey, icon, bg, fg, t.spaceBar);
      key.topMat.emissive.set(t.glow);
      key.topMat.needsUpdate = true;
    }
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
    const held = this.heldVks.get(vk);
    if (down) {
      if (held) return held;
      const info = this.resolveKeyByVk(vk);
      this.heldVks.set(vk, info);
      info.holds++;
      this.tapKey(info);
      return info;
    }
    if (held) {
      held.holds--;
      this.heldVks.delete(vk);
    }
    return held;
  }

  releaseKeys() {
    for (const info of this.heldVks.values()) info.holds = 0;
    this.heldVks.clear();
  }

  tapKey(info) {
    info.tapLeft = 0.10;
    this.movingKeys.add(info);
    this._knobTarget += info.side === 0 ? -0.09 : 0.09;
  }

  pressRandomForPaw(pawSide, preferSpace = false) {
    const pool = preferSpace
      ? this.keys.filter((k) => k.isSpace)
      : this.keys.filter((k) => !k.isSpace && k.side === pawSide);
    const info = pool[Math.floor(Math.random() * pool.length)] || this.keys[0];
    this.tapKey(info);
    return info;
  }

  getKeyWorldPos(idxOrInfo, out = new THREE.Vector3()) {
    const info = typeof idxOrInfo === 'number'
      ? this.keys[clamp(idxOrInfo, 0, this.keys.length - 1)]
      : idxOrInfo;
    return info.mesh.localToWorld(out.set(0, info.halfHeight, 0));
  }

  setMouseState(gx, gy, lbtn, rbtn) {
    const nx = clamp(gx, 0, 1) - 0.5;
    const ny = clamp(gy, 0, 1) - 0.5;
    this.mouseTarget.set(
      this.mouseHome.x + nx * 0.14,
      this.mouseHome.y,
      this.mouseHome.z + ny * 0.11,
    );
    this._lbtn = Boolean(lbtn);
    this._rbtn = Boolean(rbtn);
  }

  getMouseTopWorld(out = new THREE.Vector3()) {
    const cap = this._rbtn && !this._lbtn ? this.mouseRBtn : this.mouseLBtn;
    const halfH = (cap.geometry && cap.geometry.parameters ? cap.geometry.parameters.height : 0.024) * 0.5;
    return cap.localToWorld(out.set(0, halfH, 0));
  }

  update(dt) {
    // Update mouse slide, contoured click tilt & subtle glow
    this.mousePos.lerp(this.mouseTarget, 1 - Math.exp(-18 * dt));
    this.mouseGroup.position.copy(this.mousePos);
    const dx = this.mouseTarget.x - this.mousePos.x;
    this.mouseGroup.rotation.z = approach(this.mouseGroup.rotation.z, clamp(-dx * 0.65, -0.14, 0.14), 14, dt);

    this.mouseLBtn.position.y = approach(this.mouseLBtn.position.y, this._lbtn ? 0.047 : 0.056, 26, dt);
    this.mouseRBtn.position.y = approach(this.mouseRBtn.position.y, this._rbtn ? 0.047 : 0.056, 26, dt);
    this.mouseLBtn.rotation.x = approach(this.mouseLBtn.rotation.x, this._lbtn ? -0.05 : 0.0, 26, dt);
    this.mouseRBtn.rotation.x = approach(this.mouseRBtn.rotation.x, this._rbtn ? -0.05 : 0.0, 26, dt);
    this.mouseLMat.emissiveIntensity = approach(this.mouseLMat.emissiveIntensity, this._lbtn ? 0.42 : 0.0, 22, dt);
    this.mouseRMat.emissiveIntensity = approach(this.mouseRMat.emissiveIntensity, this._rbtn ? 0.42 : 0.0, 22, dt);

    // Rotary knob smooth settle
    this._knobAngle = approach(this._knobAngle, this._knobTarget, 12, dt);
    this.knobGroup.rotation.y = this._knobAngle;

    // Update sculpted keycap travel & glow
    for (const key of this.movingKeys) {
      const pressed = key.holds > 0 || key.tapLeft > 0;
      key.tapLeft = Math.max(0, key.tapLeft - dt);
      key.depth = approach(key.depth, pressed ? 1 : 0, pressed ? 32 : 22, dt);
      if (!pressed && key.depth < 0.002) {
        key.depth = 0;
        this.movingKeys.delete(key);
      }
      key.mesh.position.y = key.baseY - 0.020 * key.depth;
      key.topMat.emissiveIntensity = 0.48 * key.depth;
    }
  }
}

export class StudioMic3D {
  constructor() {
    this.group = new THREE.Group();
    this.group.position.set(0.86, 0.0, 0.44);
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
    out.set(-0.07, 0.52, 0.06);
    this.group.localToWorld(out);
    return out;
  }

  update(blend, level, dt) {
    this._blend = approach(this._blend, blend, 12, dt);
    this.group.visible = this._blend > 0.02;
    if (!this.group.visible) return;
    this.group.scale.setScalar(smoothstep(0, 1, this._blend));
    this.group.position.y = -0.08 * (1 - this._blend);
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

export class ListenHalo3D {
  constructor() {
    this.group = new THREE.Group();
    this.group.position.set(0, 0.012, 0.08);
    this.group.renderOrder = 2;
    this.group.visible = false;
    this._blend = 0;

    this._mint = new THREE.Color('#4EDCA0');
    this._warm = new THREE.Color('#F59E0B');
    this.rings = [];
    const geo = new THREE.RingGeometry(0.68, 0.725, 48);
    for (let i = 0; i < 2; i++) {
      const mat = new THREE.MeshBasicMaterial({
        color: this._mint.clone(),
        transparent: true,
        opacity: 0,
        side: THREE.DoubleSide,
        depthWrite: false,
      });
      const mesh = new THREE.Mesh(geo, mat);
      mesh.rotation.x = -Math.PI / 2;
      mesh.userData.phase = i * 0.5;
      this.group.add(mesh);
      this.rings.push(mesh);
    }
  }

  update(blend, level, loud, dt) {
    this._blend = approach(this._blend, blend, 10, dt);
    this.group.visible = this._blend > 0.02;
    if (!this.group.visible) return;
    const warmAmt = smoothstep(0.25, 0.75, loud);
    for (const r of this.rings) {
      r.userData.phase = (r.userData.phase + dt * (0.65 + level * 0.75)) % 1.0;
      const u = r.userData.phase;
      const sc = mix(0.95, 1.42 + level * 0.28, u);
      r.scale.setScalar(sc);
      r.material.color.lerpColors(this._mint, this._warm, warmAmt);
      r.material.opacity = Math.sin(u * Math.PI) * (0.22 + level * 0.34) * this._blend;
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
  } else if (kind === 'sweat') {
    ctx.fillStyle = '#7DD3FC';
    ctx.beginPath();
    ctx.moveTo(32, 8);
    ctx.bezierCurveTo(48, 28, 49, 44, 32, 54);
    ctx.bezierCurveTo(15, 44, 16, 28, 32, 8);
    ctx.fill();
    ctx.fillStyle = '#F0F9FF';
    ctx.beginPath();
    ctx.ellipse(27, 36, 4, 8, -0.22, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === 'frost') {
    ctx.strokeStyle = '#BAE6FD';
    ctx.lineWidth = 4;
    ctx.lineCap = 'round';
    for (let i = 0; i < 6; i++) {
      const a = (i / 6) * Math.PI * 2;
      ctx.beginPath();
      ctx.moveTo(32, 32);
      ctx.lineTo(32 + Math.cos(a) * 20, 32 + Math.sin(a) * 20);
      ctx.stroke();
    }
    ctx.fillStyle = '#FFFFFF';
    ctx.beginPath();
    ctx.arc(32, 32, 5, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === 'drop') {
    ctx.fillStyle = '#A5F3FC';
    ctx.beginPath();
    ctx.arc(32, 34, 14, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#FFFFFF';
    ctx.beginPath();
    ctx.arc(27, 29, 5, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === 'bubble') {
    const g = ctx.createRadialGradient(24, 22, 3, 32, 32, 24);
    g.addColorStop(0.0, 'rgba(255, 255, 255, 0.72)');
    g.addColorStop(0.55, 'rgba(186, 230, 253, 0.24)');
    g.addColorStop(0.84, 'rgba(196, 181, 253, 0.56)');
    g.addColorStop(0.96, 'rgba(125, 211, 252, 0.85)');
    g.addColorStop(1.0, 'rgba(255, 255, 255, 0)');
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(32, 32, 24, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.92)';
    ctx.lineWidth = 3.2;
    ctx.lineCap = 'round';
    ctx.beginPath();
    ctx.arc(32, 32, 16, Math.PI * 1.08, Math.PI * 1.48);
    ctx.stroke();
    ctx.fillStyle = '#FFFFFF';
    ctx.beginPath();
    ctx.arc(43, 42, 3.0, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === 'confetti') {
    const pieces = [
      [18, 22, 16, 8, -0.45, '#FF6B93'],
      [44, 18, 12, 10, 0.55, '#FFD166'],
      [34, 42, 15, 8, 0.28, '#38BDF8'],
      [18, 46, 10, 10, -0.78, '#34D399'],
    ];
    for (const [px, py, pw, ph, rot, col] of pieces) {
      ctx.save();
      ctx.translate(px, py);
      ctx.rotate(rot);
      ctx.fillStyle = col;
      ctx.beginPath();
      ctx.roundRect(-pw * 0.5, -ph * 0.5, pw, ph, 2.5);
      ctx.fill();
      ctx.restore();
    }
  } else if (kind === 'snowball') {
    const g = ctx.createRadialGradient(26, 25, 3, 32, 32, 23);
    g.addColorStop(0.0, 'rgba(255, 255, 255, 1.0)');
    g.addColorStop(0.68, 'rgba(224, 242, 254, 0.96)');
    g.addColorStop(0.90, 'rgba(186, 230, 253, 0.72)');
    g.addColorStop(1.0, 'rgba(186, 230, 253, 0)');
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(32, 32, 23, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = 'rgba(255, 255, 255, 0.92)';
    ctx.beginPath();
    ctx.arc(24, 24, 6.5, 0, Math.PI * 2);
    ctx.fill();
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
      if (p.kind === 'drop' || p.kind === 'sweat') p.vy -= 2.4 * dt;
      if (p.kind === 'frost') {
        p.sprite.material.rotation += dt * 1.6;
        p.vx *= 0.98;
      }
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
  const tail = new THREE.Mesh(new THREE.CylinderGeometry(0.024, 0.07, 0.11, 12), gold);
  tail.rotation.z = Math.PI / 2;
  tail.scale.set(1, 1, 0.45);
  tail.position.set(0.17, 0, 0);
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

export class Firefly3D {
  constructor() {
    this.group = new THREE.Group();
    this.group.visible = false;
    this.group.renderOrder = 28;

    const core = new THREE.Mesh(
      new THREE.SphereGeometry(0.036, 14, 10),
      new THREE.MeshBasicMaterial({ color: '#FFF3A1' }),
    );
    const haloTex = (() => {
      const c = document.createElement('canvas');
      c.width = 64;
      c.height = 64;
      const ctx = c.getContext('2d');
      const g = ctx.createRadialGradient(32, 32, 2, 32, 32, 30);
      g.addColorStop(0, 'rgba(255, 246, 165, 0.92)');
      g.addColorStop(0.42, 'rgba(255, 224, 102, 0.44)');
      g.addColorStop(1, 'rgba(255, 224, 102, 0)');
      ctx.fillStyle = g;
      ctx.fillRect(0, 0, 64, 64);
      const tex = new THREE.CanvasTexture(c);
      tex.colorSpace = THREE.SRGBColorSpace;
      return tex;
    })();
    const halo = new THREE.Sprite(
      new THREE.SpriteMaterial({
        map: haloTex,
        transparent: true,
        depthWrite: false,
        blending: THREE.AdditiveBlending,
      }),
    );
    halo.scale.setScalar(0.28);

    const wingGeo = new THREE.CircleGeometry(0.038, 12);
    wingGeo.scale(1.25, 0.72, 1);
    const wingMat = new THREE.MeshBasicMaterial({
      color: '#E6F7FF',
      transparent: true,
      opacity: 0.72,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    this.wings = [];
    for (const s of [-1, 1]) {
      const w = new THREE.Mesh(wingGeo, wingMat);
      w.position.set(s * 0.036, 0.024, -0.008);
      this.group.add(w);
      this.wings.push({ mesh: w, s });
    }
    this.group.add(halo, core);
    this._halo = halo;
  }

  update(t, dur, now) {
    const u = clamp(t / Math.max(0.1, dur), 0, 1);
    // Graceful figure-8 flight dipping cleanly to upper-right swat zone around u ≈ 0.52, then zipping up
    const x = Math.sin(u * Math.PI * 2.2 - 0.5) * 0.68 * (1 - smoothstep(0.62, 1.0, u) * 0.20) + 0.42;
    const swatDip = Math.exp(-Math.pow((u - 0.52) / 0.12, 2)) * 0.14;
    const flyAway = smoothstep(0.58, 1.0, u) * 0.72;
    const y = 1.66 + Math.sin(u * Math.PI * 4.0) * 0.14 - swatDip + flyAway;
    const z = 0.64 + Math.cos(u * Math.PI * 2.0) * 0.08;
    this.group.position.set(x, y, z);

    const fade = smoothstep(0, 0.08, u) * (1 - smoothstep(0.86, 1.0, u));
    this.group.scale.setScalar(Math.max(0.01, fade));
    this._halo.material.opacity = 0.75 + 0.25 * Math.sin(now * 16);
    const flap = Math.sin(now * 24 * Math.PI * 2) * 0.55;
    for (const w of this.wings) {
      w.mesh.rotation.z = w.s * (0.45 + flap);
    }
  }

  getWorldPos(out = new THREE.Vector3()) {
    return this.group.getWorldPosition(out);
  }
}
