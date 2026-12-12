/**
 * XiaozhiBot3D — Cute Designer-Toy AI Companion Bot:
 * - Soft pillowy ceramic-vinyl rounded chassis (zero boxy toaster / radio handle / stickers)
 * - Twin glowing cat-ear acoustic pods + sleek halo ear-cups
 * - Large curved glossy glass visor driven at 60fps by CanvasTexture (xiaozhi_face.cc DNA)
 * - Floating ceramic pill-mitt hands + stubby boots + signature heart pose ("比个心")
 * - 4 designer finishes: 'cyber' (曜石青), 'snow' (星霜白), 'amber' (暖金黑), 'sakura' (樱雾粉)
 */

import * as THREE from '../vendor/three.module.min.js';
import { Spring1D, Spring3D, approach, clamp, makeSoftShadowTexture, mix, smoothstep } from './pet_props.js';

const PALM_RADIUS_Y = 0.115;

function makeRoundedChassisGeo(w, h, d, r = 0.34, bevel = 0.11) {
  const shape = new THREE.Shape();
  const hw = w * 0.5;
  const hh = h * 0.5;
  shape.moveTo(-hw + r, -hh);
  shape.lineTo(hw - r, -hh);
  shape.quadraticCurveTo(hw, -hh, hw, -hh + r);
  shape.lineTo(hw, hh - r);
  shape.quadraticCurveTo(hw, hh, hw - r, hh);
  shape.lineTo(-hw + r, hh);
  shape.quadraticCurveTo(-hw, hh, -hw, hh - r);
  shape.lineTo(-hw, -hh + r);
  shape.quadraticCurveTo(-hw, -hh, -hw + r, -hh);

  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: d,
    bevelEnabled: true,
    bevelSegments: 6,
    steps: 1,
    bevelSize: bevel,
    bevelThickness: bevel,
  });
  geo.center();
  return geo;
}

function makeCatEarPodGeo() {
  const shape = new THREE.Shape();
  shape.moveTo(-0.145, -0.02);
  shape.quadraticCurveTo(-0.155, 0.12, -0.055, 0.24);
  shape.quadraticCurveTo(0.0, 0.285, 0.055, 0.24);
  shape.quadraticCurveTo(0.155, 0.12, 0.145, -0.02);
  shape.closePath();
  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: 0.11,
    bevelEnabled: true,
    bevelSegments: 4,
    steps: 1,
    bevelSize: 0.036,
    bevelThickness: 0.036,
  });
  geo.center();
  return geo;
}

export const XIAOZHI_SKIN_PRESETS = {
  cyber: {
    shell: '#1D2430',
    bezel: '#344154',
    pod: '#273140',
    foot: '#262E3C',
    hand: '#2E3A4D',
    accent: '#34E8B0',
    eye: '#34E8B0',
    earGlow: '#38BDF8',
  },
  snow: {
    shell: '#F2F5FA',
    bezel: '#D4DFEE',
    pod: '#E2E9F4',
    foot: '#C7D3E6',
    hand: '#E8EFF8',
    accent: '#38BDF8',
    eye: '#38BDF8',
    earGlow: '#60A5FA',
  },
  amber: {
    shell: '#241E1B',
    bezel: '#4A3C32',
    pod: '#362B25',
    foot: '#2E2520',
    hand: '#3E3129',
    accent: '#FFB84D',
    eye: '#FFB84D',
    earGlow: '#FF8A3D',
  },
  sakura: {
    shell: '#F7DCE7',
    bezel: '#E7B9CB',
    pod: '#EFC6D6',
    foot: '#DFB2C3',
    hand: '#F1C8D8',
    accent: '#FF6B9D',
    eye: '#FF6B9D',
    earGlow: '#F472B6',
  },
};

export class XiaozhiBot3D {
  constructor() {
    this.id = 'xiaozhi';
    this._skin = XIAOZHI_SKIN_PRESETS.cyber;
    this._skinId = 'cyber';
    this.root = new THREE.Group();
    this.botRoot = new THREE.Group();
    this.root.add(this.botRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    // Soft contact shadow
    this.shadow = new THREE.Mesh(
      new THREE.PlaneGeometry(1.90, 1.50),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.72 }),
    );
    this.shadow.rotation.x = -Math.PI / 2;
    this.shadow.position.set(0, 0.004, 0.04);
    this.botRoot.add(this.shadow);

    // Body pivot
    this.bodyPivot = new THREE.Group();
    this.bodyPivot.position.set(0, 0.88, 0);
    this.botRoot.add(this.bodyPivot);

    // Stubby rounded ceramic feet
    this.footMat = new THREE.MeshStandardMaterial({ color: this._skin.foot, roughness: 0.36, metalness: 0.14 });
    this.feet = [];
    for (const s of [-1, 1]) {
      const foot = new THREE.Mesh(new THREE.CapsuleGeometry(0.108, 0.10, 8, 16), this.footMat);
      foot.rotation.x = Math.PI / 2;
      foot.scale.set(1.08, 1.0, 1.12);
      const bx = s * 0.32;
      const by = 0.105;
      const bz = 0.08;
      foot.position.set(bx, by, bz);
      this.botRoot.add(foot);
      this.feet.push({ mesh: foot, bx, by, bz });
      this._regHit(foot, 'body');
    }

    // Pillowy ceramic-vinyl rounded body chassis
    const bodyGeo = makeRoundedChassisGeo(1.16, 1.14, 0.76, 0.36, 0.13);
    this.bodyMat = new THREE.MeshStandardMaterial({
      color: this._skin.shell,
      roughness: 0.34,
      metalness: 0.12,
    });
    this.chassisMesh = new THREE.Mesh(bodyGeo, this.bodyMat);
    this.bodyPivot.add(this.chassisMesh);
    this._regHit(this.chassisMesh, 'body');

    // Smooth metallic visor bezel frame
    const bezelGeo = makeRoundedChassisGeo(1.08, 0.92, 0.08, 0.28, 0.045);
    this.bezelMat = new THREE.MeshStandardMaterial({
      color: this._skin.bezel,
      roughness: 0.28,
      metalness: 0.42,
    });
    const bezel = new THREE.Mesh(bezelGeo, this.bezelMat);
    bezel.position.set(0, 0.01, 0.45);
    this.bodyPivot.add(bezel);

    // Cute rounded cat-ear acoustic pods on top!
    this.earPodsTop = [];
    const catEarGeo = makeCatEarPodGeo();
    this.earShellMat = new THREE.MeshStandardMaterial({ color: this._skin.shell, roughness: 0.34, metalness: 0.12 });
    this.earGlowMat = new THREE.MeshBasicMaterial({ color: this._skin.earGlow });
    const innerEarShape = new THREE.Shape();
    innerEarShape.moveTo(-0.072, 0.0);
    innerEarShape.quadraticCurveTo(0.0, 0.16, 0.072, 0.0);
    innerEarShape.quadraticCurveTo(0.0, -0.02, -0.072, 0.0);
    const innerEarGeo = new THREE.ShapeGeometry(innerEarShape, 12);

    for (const s of [-1, 1]) {
      const ear = new THREE.Group();
      ear.position.set(s * 0.37, 0.68, 0.02);
      ear.rotation.set(0.05, s * 0.08, -s * 0.22);
      ear.scale.setScalar(1.12);
      const outer = new THREE.Mesh(catEarGeo, this.earShellMat);
      const inner = new THREE.Mesh(innerEarGeo, this.earGlowMat);
      inner.position.set(0, -0.04, 0.095);
      ear.add(outer, inner);
      this.bodyPivot.add(ear);
      this.earPodsTop.push({ group: ear, s });
      this._regHit(outer, 'head');
    }

    // Dynamic 512x440 curved visor screen
    this.screenCanvas = document.createElement('canvas');
    this.screenCanvas.width = 512;
    this.screenCanvas.height = 440;
    this.sctx = this.screenCanvas.getContext('2d');
    this.screenTex = new THREE.CanvasTexture(this.screenCanvas);
    this.screenTex.colorSpace = THREE.SRGBColorSpace;
    this.screenTex.minFilter = THREE.LinearFilter;

    const scrW = 1.02;
    const scrH = 0.86;
    const scrShape = new THREE.Shape();
    const sr = 0.24;
    scrShape.moveTo(-scrW * 0.5 + sr, -scrH * 0.5);
    scrShape.lineTo(scrW * 0.5 - sr, -scrH * 0.5);
    scrShape.quadraticCurveTo(scrW * 0.5, -scrH * 0.5, scrW * 0.5, -scrH * 0.5 + sr);
    scrShape.lineTo(scrW * 0.5, scrH * 0.5 - sr);
    scrShape.quadraticCurveTo(scrW * 0.5, scrH * 0.5, scrW * 0.5 - sr, scrH * 0.5);
    scrShape.lineTo(-scrW * 0.5 + sr, scrH * 0.5);
    scrShape.quadraticCurveTo(-scrW * 0.5, scrH * 0.5, -scrW * 0.5, scrH * 0.5 - sr);
    scrShape.lineTo(-scrW * 0.5, -scrH * 0.5 + sr);
    scrShape.quadraticCurveTo(-scrW * 0.5, -scrH * 0.5, -scrW * 0.5 + sr, -scrH * 0.5);
    const scrGeo = new THREE.ShapeGeometry(scrShape, 16);
    const uvAttr = scrGeo.attributes.uv;
    const posAttr = scrGeo.attributes.position;
    for (let i = 0; i < posAttr.count; i++) {
      uvAttr.setXY(i, posAttr.getX(i) / scrW + 0.5, posAttr.getY(i) / scrH + 0.5);
    }

    const scrMat = new THREE.MeshBasicMaterial({ map: this.screenTex, toneMapped: false });
    this.screenMesh = new THREE.Mesh(scrGeo, scrMat);
    this.screenMesh.position.set(0, 0.01, 0.538);
    this.screenMesh.renderOrder = 6;
    this.bodyPivot.add(this.screenMesh);

    // Glossy glass sheen overlay
    const glassMat = new THREE.MeshBasicMaterial({
      map: this._makeGlassSheenTex(),
      transparent: true,
      depthWrite: false,
      opacity: 0.58,
    });
    const glass = new THREE.Mesh(scrGeo, glassMat);
    glass.position.set(0, 0.01, 0.544);
    glass.renderOrder = 7;
    this.bodyPivot.add(glass);

    // Interactive hit zones
    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.55, 10, 8), invMat);
    headHit.position.set(0, 0.45, 0.12);
    this.bodyPivot.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.28, 10, 8), invMat);
    chinHit.position.set(0, -0.46, 0.36);
    this.bodyPivot.add(chinHit);
    this._regHit(chinHit, 'chin');

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.20, 10, 8), invMat);
    noseHit.position.set(0, 0.01, 0.50);
    this.bodyPivot.add(noseHit);
    this._regHit(noseHit, 'nose');

    // Sleek side acoustic ear-pods
    this.podMat = new THREE.MeshStandardMaterial({ color: this._skin.pod, roughness: 0.36, metalness: 0.28 });
    this.podGlowMat = new THREE.MeshBasicMaterial({ color: this._skin.accent });
    this.sidePods = [];
    for (const s of [-1, 1]) {
      const pod = new THREE.Group();
      pod.position.set(s * 0.72, 0.02, 0.0);
      const cap = new THREE.Mesh(new THREE.CylinderGeometry(0.165, 0.15, 0.12, 24), this.podMat);
      cap.rotation.z = s * Math.PI * 0.5;
      const ring = new THREE.Mesh(new THREE.TorusGeometry(0.105, 0.017, 8, 24), this.podGlowMat);
      ring.rotation.y = s * Math.PI * 0.5;
      ring.position.x = s * 0.062;
      pod.add(cap, ring);
      this.bodyPivot.add(pod);
      this.sidePods.push({ group: pod, s });
      this._regHit(cap, 'head');
    }

    // Floating ceramic pill-mitt hands
    this.hands = [];
    this.handSprings = [
      new Spring3D(-0.60, 0.42, 0.48, 4.4, 0.82),
      new Spring3D(0.60, 0.42, 0.48, 4.4, 0.82),
    ];
    this.keyAge = [Infinity, Infinity];
    this.handGoal = new THREE.Vector3();
    this.localHand = new THREE.Vector3();
    this.hullNormal = new THREE.Vector3();
    this.chassisInverse = new THREE.Matrix4();
    this.gazeX = 0;
    this.gazeY = 0;
    this.liftBlend = 0;
    this.handMat = new THREE.MeshStandardMaterial({ color: this._skin.hand, roughness: 0.28, metalness: 0.14 });
    this.palmLedMat = new THREE.MeshBasicMaterial({ color: this._skin.accent });

    for (let i = 0; i < 2; i++) {
      const hg = new THREE.Group();
      const sphere = new THREE.Mesh(new THREE.SphereGeometry(0.132, 20, 14), this.handMat);
      sphere.scale.set(1.06, 0.84, 1.04);
      const thumb = new THREE.Mesh(new THREE.SphereGeometry(0.052, 12, 8), this.handMat);
      thumb.scale.set(1.04, 0.86, 0.94);
      thumb.position.set(i === 0 ? 0.092 : -0.092, 0.022, 0.064);
      const stripe = new THREE.Mesh(new THREE.CapsuleGeometry(0.013, 0.045, 4, 8), this.palmLedMat);
      stripe.rotation.z = Math.PI * 0.5;
      stripe.position.set(0, 0.018, 0.132);
      hg.add(sphere, thumb, stripe);
      this.botRoot.add(hg);
      this.hands.push(hg);
      this._regHit(sphere, 'body');
    }

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.44, 0.02);
    this.bodyPivot.add(this.accessoryMount);

    this.leanSpring = new Spring1D(0, 3.8, 0.62);
    this.tiltSpring = new Spring1D(0, 3.5, 0.62);
    this.nodSpring = new Spring1D(0, 5.2, 0.52);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.bars = new Array(13).fill(0);
  }

  setSkin(skinId) {
    const p = XIAOZHI_SKIN_PRESETS[skinId] || XIAOZHI_SKIN_PRESETS.cyber;
    this._skin = p;
    this._skinId = XIAOZHI_SKIN_PRESETS[skinId] ? skinId : 'cyber';
    this.bodyMat.color.set(p.shell);
    this.earShellMat.color.set(p.shell);
    this.bezelMat.color.set(p.bezel);
    this.podMat.color.set(p.pod);
    this.footMat.color.set(p.foot);
    this.handMat.color.set(p.hand);
    this.earGlowMat.color.set(p.earGlow);
  }

  _regHit(mesh, zone) {
    this.hitMeshes.push(mesh);
    this.zoneMap.set(mesh.uuid, zone);
  }

  _makeGlassSheenTex() {
    const c = document.createElement('canvas');
    c.width = 256;
    c.height = 256;
    const ctx = c.getContext('2d');
    const g = ctx.createLinearGradient(0, 0, 256, 256);
    g.addColorStop(0.0, 'rgba(255,255,255,0.28)');
    g.addColorStop(0.30, 'rgba(255,255,255,0.04)');
    g.addColorStop(0.45, 'rgba(255,255,255,0.0)');
    g.addColorStop(1.0, 'rgba(255,255,255,0.0)');
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 256, 256);

    ctx.save();
    ctx.translate(128, 128);
    ctx.rotate(-0.72);
    const band = ctx.createLinearGradient(0, -150, 0, -104);
    band.addColorStop(0, 'rgba(255,255,255,0)');
    band.addColorStop(0.5, 'rgba(255,255,255,0.30)');
    band.addColorStop(1, 'rgba(255,255,255,0)');
    ctx.fillStyle = band;
    ctx.beginPath();
    ctx.ellipse(0, -126, 170, 22, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();

    const vg = ctx.createRadialGradient(128, 128, 72, 128, 128, 192);
    vg.addColorStop(0, 'rgba(0,0,0,0)');
    vg.addColorStop(1, 'rgba(0,0,0,0.34)');
    ctx.fillStyle = vg;
    ctx.fillRect(0, 0, 256, 256);
    const tex = new THREE.CanvasTexture(c);
    tex.colorSpace = THREE.SRGBColorSpace;
    return tex;
  }

  triggerNod(impulse = 0.25) {
    this.nodSpring.v = clamp(this.nodSpring.v + impulse, -2.5, 2.5);
  }

  triggerSquash(impulse = -0.22) {
    this.squashSpring.v = clamp(this.squashSpring.v + impulse, -1.8, 1.8);
  }

  strikePaw(pawIdx) {
    this.keyAge[pawIdx] = 0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, 2.02, 0.25);
    this.botRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(this.gazeX * 0.018, -0.05, 0.56);
    this.bodyPivot.localToWorld(out);
    return out;
  }

  _drawVisor(state, now, sigHeart) {
    const ctx = this.sctx;
    const W = 512;
    const H = 440;
    const {
      mode, level, listenBlend, blink, happy, angry, curious, dizzy, dizzyPhase, boop, privacy, hwMode,
    } = state;

    ctx.fillStyle = '#0E121A';
    ctx.fillRect(0, 0, W, H);

    const bg = ctx.createRadialGradient(256, 190, 20, 256, 190, 240);
    bg.addColorStop(0, hwMode === 'low_battery' ? 'rgba(255, 92, 92, 0.14)' : 'rgba(56, 189, 248, 0.12)');
    bg.addColorStop(1, 'rgba(14, 18, 26, 0)');
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    const eyeCol = angry > 0.35 ? '#FF6B35'
      : hwMode === 'low_battery' ? '#FF5C5C'
      : curious > 0.35 ? '#FBBF24'
      : this._skin.eye;

    const lx = 166 + this.gazeX * 26 + boop * 24;
    const rx = 346 + this.gazeX * 26 - boop * 24;
    const ey = 172 - this.gazeY * 22;
    const isSleep = mode === 'sleep';

    // Soft glowing rosy cheek blush
    {
      const glow = (happy > 0.25 || sigHeart > 0.25 || listenBlend > 0.25 || curious > 0.3) ? 0.62 : 0.30;
      for (const bx of [104, 408]) {
        const bg2 = ctx.createRadialGradient(bx, 232, 2, bx, 232, 42);
        bg2.addColorStop(0, `rgba(244, 114, 182, ${glow})`);
        bg2.addColorStop(1, 'rgba(244, 114, 182, 0)');
        ctx.fillStyle = bg2;
        ctx.beginPath();
        ctx.arc(bx, 232, 42, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    const drawRoundedEye = (cx, cy, w, h, col) => {
      const eh = Math.max(10, h * (1 - blink * 0.92));
      ctx.save();
      ctx.shadowColor = col;
      ctx.shadowBlur = 14;
      ctx.fillStyle = col;
      ctx.beginPath();
      ctx.roundRect(cx - w * 0.5, cy - eh * 0.5, w, eh, Math.min(w, eh) * 0.48);
      ctx.fill();
      ctx.restore();
      if (eh > 30) {
        const px = cx + this.gazeX * w * 0.12;
        const py = cy - this.gazeY * eh * 0.11;
        ctx.fillStyle = '#142934';
        ctx.beginPath();
        ctx.ellipse(px, py, w * 0.32, eh * 0.34, 0, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = '#FFFFFF';
        ctx.beginPath();
        ctx.ellipse(px - w * 0.11, py - eh * 0.17, 12, 14, 0.35, 0, Math.PI * 2);
        ctx.fill();
        ctx.globalAlpha = 0.72;
        ctx.beginPath();
        ctx.arc(px + w * 0.13, py + eh * 0.14, 4.5, 0, Math.PI * 2);
        ctx.fill();
        ctx.globalAlpha = 1;
      }
    };

    const drawDizzyEye = (cx, cy, side) => {
      ctx.save();
      ctx.strokeStyle = '#FBBF24';
      ctx.lineWidth = 9.5;
      ctx.lineCap = 'round';
      ctx.beginPath();
      for (let a = 0; a < Math.PI * 5.5; a += 0.18) {
        const r = 4 + a * 2.95;
        const th = side * a - dizzyPhase;
        const px = cx + Math.cos(th) * r;
        const py = cy + Math.sin(th) * r;
        if (a === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.stroke();
      ctx.restore();
    };

    const drawHeart = (cx, cy, s) => {
      ctx.save();
      ctx.translate(cx, cy);
      ctx.scale(s * 1.42, s * 1.42);
      ctx.shadowColor = '#FF6B93';
      ctx.shadowBlur = 22;
      ctx.fillStyle = '#FF6B93';
      ctx.beginPath();
      ctx.moveTo(0, 26);
      ctx.bezierCurveTo(-34, 4, -36, -24, -15, -28);
      ctx.bezierCurveTo(-4, -30, 0, -18, 0, -14);
      ctx.bezierCurveTo(0, -18, 4, -30, 15, -28);
      ctx.bezierCurveTo(36, -24, 34, 4, 0, 26);
      ctx.fill();
      ctx.restore();
    };

    if (privacy > 0.5) {
      ctx.strokeStyle = '#38BDF8';
      ctx.lineWidth = 12;
      ctx.lineCap = 'round';
      for (const cx of [lx, rx]) {
        ctx.beginPath();
        ctx.arc(cx, ey - 4, 30, 0.2 * Math.PI, 0.8 * Math.PI);
        ctx.stroke();
      }
    } else if (dizzy > 0.3) {
      drawDizzyEye(lx, ey, -1);
      drawDizzyEye(rx, ey, 1);
    } else if (sigHeart > 0.25 || happy > 0.65) {
      const beat = 1 + 0.09 * Math.sin(now * 9.5);
      drawHeart(lx, ey, beat);
      drawHeart(rx, ey, beat);
    } else if (hwMode === 'media' && happy < 0.3 && angry < 0.3) {
      ctx.save();
      ctx.shadowColor = '#38BDF8';
      ctx.shadowBlur = 18;
      ctx.fillStyle = '#1E293B';
      ctx.strokeStyle = '#38BDF8';
      ctx.lineWidth = 6;
      for (const cx of [lx, rx]) {
        ctx.beginPath();
        ctx.roundRect(cx - 58, ey - 32, 116, 64, 18);
        ctx.fill();
        ctx.stroke();
      }
      ctx.beginPath();
      ctx.moveTo(lx + 56, ey - 8);
      ctx.lineTo(rx - 56, ey - 8);
      ctx.stroke();
      ctx.restore();
    } else if (happy > 0.3) {
      ctx.save();
      ctx.strokeStyle = eyeCol;
      ctx.shadowColor = eyeCol;
      ctx.shadowBlur = 18;
      ctx.lineWidth = 14;
      ctx.lineCap = 'round';
      for (const cx of [lx, rx]) {
        ctx.beginPath();
        ctx.arc(cx, ey + 18, 38, 1.15 * Math.PI, 1.85 * Math.PI);
        ctx.stroke();
      }
      ctx.restore();
    } else if (isSleep || hwMode === 'low_battery') {
      drawRoundedEye(lx, ey, 74, 88, eyeCol);
      drawRoundedEye(rx, ey, 74, 88, eyeCol);
      ctx.fillStyle = '#0E121A';
      ctx.fillRect(lx - 48, ey - 54, 96, 56);
      ctx.fillRect(rx - 48, ey - 54, 96, 56);
      ctx.fillStyle = eyeCol;
      ctx.fillRect(lx - 38, ey, 76, 9);
      ctx.fillRect(rx - 38, ey, 76, 9);
    } else {
      const ew = curious > 0.3 ? 96 : listenBlend > 0.3 ? 92 : 90;
      const eh = curious > 0.3 ? 124 : listenBlend > 0.3 ? 120 : 114;
      drawRoundedEye(lx, ey, ew, eh, eyeCol);
      drawRoundedEye(rx, ey, ew, eh, eyeCol);
      if (angry > 0.25) {
        ctx.fillStyle = '#0E121A';
        ctx.beginPath();
        ctx.moveTo(lx - 48, ey - 58);
        ctx.lineTo(lx + 48, ey - 58);
        ctx.lineTo(lx + 48, ey - 58 + 56 * angry);
        ctx.closePath();
        ctx.fill();
        ctx.beginPath();
        ctx.moveTo(rx - 48, ey - 58);
        ctx.lineTo(rx + 48, ey - 58);
        ctx.lineTo(rx - 48, ey - 58 + 56 * angry);
        ctx.closePath();
        ctx.fill();
      }
    }

    // Sweet mouth
    const mx = 256 + this.gazeX * 10;
    const my = 268;
    ctx.save();
    ctx.strokeStyle = eyeCol;
    ctx.fillStyle = eyeCol;
    ctx.lineWidth = 12;
    ctx.lineCap = 'round';
    const openAmt = Math.max(listenBlend > 0.25 ? level : 0, state.mouthExtra || 0);
    if (openAmt > 0.10 && privacy < 0.5) {
      const mh = clamp(14 + openAmt * 38, 14, 52);
      const mw = 44 + mh * 0.45;
      ctx.beginPath();
      ctx.roundRect(mx - mw * 0.5, my - mh * 0.5, mw, mh, Math.min(mw, mh) * 0.45);
      ctx.fill();
      if (mh >= 24) {
        ctx.fillStyle = '#0E121A';
        ctx.beginPath();
        ctx.roundRect(mx - mw * 0.5 + 8, my - mh * 0.5 + 8, mw - 16, mh - 16, (mh - 16) * 0.4);
        ctx.fill();
        ctx.fillStyle = '#F472B6';
        ctx.beginPath();
        ctx.roundRect(mx - mw * 0.28, my + mh * 0.14, mw * 0.56, 11, 5);
        ctx.fill();
      }
    } else if (angry > 0.35 || hwMode === 'low_battery') {
      ctx.beginPath();
      ctx.arc(mx, my + 24, 24, 1.18 * Math.PI, 1.82 * Math.PI);
      ctx.stroke();
    } else if (isSleep) {
      ctx.fillRect(mx - 12, my, 24, 8);
    } else {
      ctx.beginPath();
      ctx.arc(mx, my - 10, 24, 0.18 * Math.PI, 0.82 * Math.PI);
      ctx.stroke();
    }
    ctx.restore();

    // Minimalist bottom 13-bar audio equalizer
    const barCount = 13;
    const barW = 18;
    const barGap = 14;
    const totalBarW = barCount * barW + (barCount - 1) * barGap;
    const bx0 = (W - totalBarW) * 0.5;
    const byBot = 404;
    for (let i = 0; i < barCount; i++) {
      const dist = Math.abs(i - 6) / 6;
      const env = listenBlend > 0.1
        ? level * (1.0 - dist * 0.45) * (0.65 + 0.35 * Math.sin(now * 16 + i * 1.15))
        : hwMode === 'media'
          ? (0.32 + 0.55 * (0.5 + 0.5 * Math.sin(now * 8 + i * 0.9))) * (1 - dist * 0.35)
          : 0.10 + 0.04 * Math.sin(now * 2.5 + i * 0.5);
      this.bars[i] = approach(this.bars[i], clamp(env, 0.08, 1.0), 18, 0.033);
      const bh = 7 + this.bars[i] * 54;
      const col = i < 4 ? '#34D399' : i < 9 ? '#38BDF8' : '#C084FC';
      ctx.fillStyle = col;
      ctx.globalAlpha = listenBlend > 0.1 || hwMode === 'media' ? 0.92 : 0.42;
      ctx.beginPath();
      ctx.roundRect(bx0 + i * (barW + barGap), byBot - bh, barW, bh, 7);
      ctx.fill();
    }
    ctx.globalAlpha = 1;

    this.screenTex.needsUpdate = true;
  }

  _keepPalmOutside(sp) {
    const p = this.localHand.copy(sp.pos).applyMatrix4(this.chassisInverse);
    const n = this.hullNormal.set(
      p.x - clamp(p.x, -0.52, 0.52),
      p.y - clamp(p.y, -0.52, 0.52),
      p.z - clamp(p.z, -0.36, 0.42),
    );
    const d = n.length();
    const r = 0.255;
    if (d >= r) return;
    if (d < 1e-6) n.set(0, 0, 1);
    else n.divideScalar(d);
    p.addScaledVector(n, r - d).applyMatrix4(this.bodyPivot.matrix);
    sp.pos.copy(p);
    n.applyQuaternion(this.bodyPivot.quaternion);
    sp.vel.addScaledVector(n, -Math.min(0, sp.vel.dot(n)));
  }

  update(state, dt, now) {
    const {
      mode, level, typingBlend, listenBlend, mousing, mouseTopWorld,
      lookX, lookY, happy, angry, curious, dizzy, boop,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive,
    } = state;

    const sigT = state.signatureTime ?? -1;
    const handsBusy = dragging || mousing || pawKeyActive?.some(Boolean) || state.eating || byeWave > 0.1;
    const canSig = mode === 'idle' && privacy < 0.1 && !handsBusy && dizzy < 0.1 && angry < 0.1 && boop < 0.1;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.26, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 7.0)) * sig : 0;

    const hoverBob = (mode === 'sleep' ? 0.008 : 0.016) * Math.sin(now * 2.5);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * -0.10) + (typingBlend * 0.07) + (mousing ? -0.12 : 0) + clamp(-dragVx * 0.03, -0.25, 0.25);
    const targetTilt = (listenBlend * 0.08) + (curious * 0.12) + (musicBeat * 0.07)
      + clamp(-dragVx * 0.04, -0.32, 0.32) + (dizzy * Math.sin(now * 8.5) * 0.14) + sig * Math.sin(sigT * 5.0) * 0.10;
    const targetSquash = (boop * 0.08) - sigHop * 0.08;

    const keySide = this.keyAge[0] < this.keyAge[1] ? -1 : 1;
    this.gazeX = approach(this.gazeX, clamp(lookX + typingBlend * keySide * 0.18, -1, 1), 14, dt);
    this.gazeY = approach(this.gazeY, clamp(lookY - typingBlend * 0.56, -1, 1), 14, dt);
    this.liftBlend = approach(this.liftBlend, dragging ? 1 : 0, 10, dt);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.16, 0.18);

    this.bodyPivot.position.set(lean * 0.32, 0.88 + hoverBob + sigHop * 0.08 - Math.abs(nod) * 0.08 + (boop * -0.06), typingBlend * 0.06);
    this.bodyPivot.rotation.set(
      typingBlend * 0.09 - listenBlend * 0.04 + nod * 0.32,
      lookX * 0.18,
      tilt,
    );
    this.bodyPivot.scale.set(1 + squash * 0.25, 1 - squash * 0.25, 1 + squash * 0.15);
    this.bodyPivot.updateMatrix();
    this.chassisInverse.copy(this.bodyPivot.matrix).invert();

    // Accent glow colors
    if (sig > 0.25) {
      this.earGlowMat.color.set('#FF6B9D');
      this.podGlowMat.color.set('#FF6B9D');
      this.palmLedMat.color.set('#FF6B9D');
    } else if (hwMode === 'media') {
      const pulse = 0.5 + 0.5 * Math.sin(now * 5.2);
      this.earGlowMat.color.setHSL(0.56 + pulse * 0.22, 0.95, 0.64);
      this.podGlowMat.color.setHSL(0.56 + pulse * 0.22, 0.95, 0.64);
      this.palmLedMat.color.setHSL(0.56 + pulse * 0.22, 0.95, 0.64);
    } else if (listenBlend > 0.2) {
      this.earGlowMat.color.set('#34D399');
      this.podGlowMat.color.set('#34D399');
      this.palmLedMat.color.set('#34D399');
    } else {
      this.earGlowMat.color.set(this._skin.earGlow);
      this.podGlowMat.color.set(this._skin.accent);
      this.palmLedMat.color.set(this._skin.accent);
    }

    // Cat-ear sensor pods animate gently
    for (const ear of this.earPodsTop) {
      const wiggle = sig * Math.sin(sigT * 12 + ear.s) * 0.12 + curious * 0.10 - angry * 0.25;
      ear.group.rotation.z = -ear.s * (0.22 - wiggle);
    }
    const podScale = hwMode === 'media' ? 1.18 : 1.0;
    for (const sp of this.sidePods) {
      sp.group.scale.setScalar(podScale);
    }

    // Feet grounded cleanly
    const dragAmt = this.liftBlend;
    for (let i = 0; i < this.feet.length; i++) {
      const f = this.feet[i];
      const ankle = this.localHand.set(f.bx, -0.62, f.bz).applyMatrix4(this.bodyPivot.matrix);
      const halfHeight = mix(Math.max(0.065, ankle.y * 0.5), f.by, dragAmt);
      const sw = Math.sin(now * 8 + i * 0.9) * 0.038 * dragAmt;
      f.mesh.position.set(ankle.x + sw, ankle.y - halfHeight + sigHop * 0.04, ankle.z);
      f.mesh.scale.z = halfHeight / 0.105;
      f.mesh.rotation.z = sw * 1.8;
    }

    // Floating ceramic pill-mitt hands
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.handSprings[i];
      this.keyAge[i] += dt;
      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const goal = this.handGoal;
      let contactY = -Infinity;
      if (privacy > 0.5) {
        goal.set(s * 0.18, 0.14, 0.68).applyMatrix4(this.bodyPivot.matrix);
      } else if (sig > 0.15) {
        // Signature "比个心": raise both hands warmly beside cheeks!
        goal.set(s * 0.56, 0.95 + Math.sin(sigT * 8) * 0.05, 0.58);
      } else if (byeWave > 0.1 && i === 1) {
        goal.set(0.92, 1.44 + Math.sin(now * 12) * 0.14, 0.36);
      } else if (dragging) {
        goal.set(s * 0.82, 0.78 + Math.sin(now * 8 + i) * 0.045, 0.38);
      } else if (useMouse) {
        this.botRoot.worldToLocal(goal.copy(mouseTopWorld));
        contactY = goal.y + PALM_RADIUS_Y;
        goal.y = contactY;
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.botRoot.worldToLocal(goal.copy(pawTargets[i]));
        if (state.eating) {
          goal.x += s * 0.02;
          goal.y += 0.03;
        } else {
          contactY = goal.y + PALM_RADIUS_Y;
          const age = this.keyAge[i];
          const lift = smoothstep(0, 0.048, age) * (1 - smoothstep(0.048, 0.14, age));
          goal.y = contactY + lift * 0.085;
        }
      } else if (listenBlend > 0.35) {
        goal.set(s * 0.66, 0.62 + Math.sin(now * 7 + i) * 0.045 * (0.4 + level), 0.50);
      } else {
        goal.set(s * 0.60, 0.42 + Math.sin(now * 2.8 + i * 0.7) * 0.020, 0.48);
      }

      sp.target.lerp(goal, -Math.expm1(-14 * dt));
      sp.step(dt);
      this._keepPalmOutside(sp);
      if (sp.pos.y < contactY && Math.hypot(sp.pos.x - goal.x, sp.pos.z - goal.z) < 0.13) {
        sp.pos.y = contactY;
        sp.vel.y = Math.max(0, sp.vel.y);
      }
      this.hands[i].position.copy(sp.pos);
      this.hands[i].rotation.z = sig > 0.15 ? s * 0.25 : 0;
    }

    this._drawVisor(state, now, sig);
  }
}
