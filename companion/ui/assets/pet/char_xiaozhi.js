/**
 * XiaozhiBot3D — 3D retro-modern AI Passport desktop terminal companion,
 * directly honoring main/apps/xiaozhi/xiaozhi_face.cc.
 *
 * Features:
 * - Matte obsidian-charcoal beveled vinyl chassis + brushed silver rim + stubby feet
 * - Curved glossy visor screen driven at 60fps by CanvasTexture:
 *   all signature Xiaozhi eyes (open, happy, heart, shades, angry, sad, sleepy, dizzy spirals,
 *   cross-eyed boop, privacy lock/closed), talking/yawn mouth, + 13 live emerald->sky->violet PCM bars!
 * - Spring-physics top antenna + status LED sphere + expanding voice ripple rings
 * - Articulated side ear-pods + magnetic floating orb hands for typing, mic, waving & privacy cover
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  Spring1D,
  Spring3D,
  TaperTube3D,
  approach,
  clamp,
  makeSoftShadowTexture,
  mix,
} from './pet_props.js';

function makeRoundedChassisGeo(w, h, d, r = 0.22) {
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
    bevelSegments: 5,
    steps: 1,
    bevelSize: 0.08,
    bevelThickness: 0.08,
  });
  geo.center();
  return geo;
}

export const XIAOZHI_SKIN_PRESETS = {
  cyber: {
    shell: '#21252E',
    bezel: '#3B4252',
    pod: '#2B313E',
    foot: '#2E3442',
    hand: '#363E4F',
    accent: '#38BDF8',
    eye: '#34D399',
  },
  snow: {
    shell: '#E8EDF5',
    bezel: '#C4CEDF',
    pod: '#D8E0ED',
    foot: '#B8C4D8',
    hand: '#CFD8E8',
    accent: '#3B82F6',
    eye: '#38BDF8',
  },
  amber: {
    shell: '#2B221D',
    bezel: '#4A3A30',
    pod: '#3B2F27',
    foot: '#342A23',
    hand: '#44362E',
    accent: '#FF8A3D',
    eye: '#FFB454',
  },
  sakura: {
    shell: '#F4DCE6',
    bezel: '#DFB6C7',
    pod: '#EAC4D4',
    foot: '#D9AEBE',
    hand: '#EBC7D6',
    accent: '#F472B6',
    eye: '#FF7EA8',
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

    // Soft studio contact shadow
    this.shadow = new THREE.Mesh(
      new THREE.PlaneGeometry(1.95, 1.55),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.72 }),
    );
    this.shadow.rotation.x = -Math.PI / 2;
    this.shadow.position.set(0, 0.004, 0.04);
    this.botRoot.add(this.shadow);

    // Body pivot (from feet top upward)
    this.bodyPivot = new THREE.Group();
    this.bodyPivot.position.set(0, 0.92, 0);
    this.botRoot.add(this.bodyPivot);

    // Stubby rounded feet
    this.footMat = new THREE.MeshStandardMaterial({ color: this._skin.foot, roughness: 0.45, metalness: 0.22 });
    this.feet = [];
    for (const s of [-1, 1]) {
      const foot = new THREE.Mesh(new THREE.CapsuleGeometry(0.11, 0.12, 8, 16), this.footMat);
      foot.rotation.x = Math.PI / 2;
      foot.scale.set(1.05, 1.0, 0.75);
      const bx = s * 0.34;
      const by = 0.085;
      const bz = 0.08;
      foot.position.set(bx, by, bz);
      this.botRoot.add(foot);
      this.feet.push({ mesh: foot, bx, by, bz });
      this._regHit(foot, 'body');
    }

    // Main matte obsidian rounded terminal chassis
    const bodyGeo = makeRoundedChassisGeo(1.22, 1.24, 0.74, 0.28);
    this.bodyMat = new THREE.MeshStandardMaterial({
      color: this._skin.shell,
      roughness: 0.48,
      metalness: 0.22,
    });
    this.chassisMesh = new THREE.Mesh(bodyGeo, this.bodyMat);
    this.bodyPivot.add(this.chassisMesh);
    this._regHit(this.chassisMesh, 'body');

    // Subtle metallic bezel frame around visor
    const bezelGeo = makeRoundedChassisGeo(1.06, 1.00, 0.08, 0.20);
    this.bezelMat = new THREE.MeshStandardMaterial({
      color: this._skin.bezel,
      roughness: 0.32,
      metalness: 0.55,
    });
    const bezel = new THREE.Mesh(bezelGeo, this.bezelMat);
    bezel.position.set(0, 0.02, 0.41);
    this.bodyPivot.add(bezel);

    // Tiny status LED on the chin lip
    this.ledMat = new THREE.MeshBasicMaterial({ color: this._skin.accent, toneMapped: false });
    const led = new THREE.Mesh(new THREE.CapsuleGeometry(0.014, 0.05, 4, 10), this.ledMat);
    led.rotation.z = Math.PI / 2;
    led.position.set(0.36, -0.555, 0.455);
    this.bodyPivot.add(led);

    // Dynamic 512x440 CanvasTexture visor screen
    this.screenCanvas = document.createElement('canvas');
    this.screenCanvas.width = 512;
    this.screenCanvas.height = 440;
    this.sctx = this.screenCanvas.getContext('2d');
    this.screenTex = new THREE.CanvasTexture(this.screenCanvas);
    this.screenTex.colorSpace = THREE.SRGBColorSpace;
    this.screenTex.minFilter = THREE.LinearFilter;

    // Rounded screen quad (positioned cleanly in front of bezel bevel!)
    const scrW = 0.98;
    const scrH = 0.90;
    const scrShape = new THREE.Shape();
    const sr = 0.16;
    scrShape.moveTo(-scrW * 0.5 + sr, -scrH * 0.5);
    scrShape.lineTo(scrW * 0.5 - sr, -scrH * 0.5);
    scrShape.quadraticCurveTo(scrW * 0.5, -scrH * 0.5, scrW * 0.5, -scrH * 0.5 + sr);
    scrShape.lineTo(scrW * 0.5, scrH * 0.5 - sr);
    scrShape.quadraticCurveTo(scrW * 0.5, scrH * 0.5, scrW * 0.5 - sr, scrH * 0.5);
    scrShape.lineTo(-scrW * 0.5 + sr, scrH * 0.5);
    scrShape.quadraticCurveTo(-scrW * 0.5, scrH * 0.5, -scrW * 0.5, scrH * 0.5 - sr);
    scrShape.lineTo(-scrW * 0.5, -scrH * 0.5 + sr);
    scrShape.quadraticCurveTo(-scrW * 0.5, -scrH * 0.5, -scrW * 0.5 + sr, -scrH * 0.5);
    const scrGeo = new THREE.ShapeGeometry(scrShape, 14);
    const uvAttr = scrGeo.attributes.uv;
    const posAttr = scrGeo.attributes.position;
    for (let i = 0; i < posAttr.count; i++) {
      uvAttr.setXY(i, (posAttr.getX(i) / scrW) + 0.5, (posAttr.getY(i) / scrH) + 0.5);
    }

    const scrMat = new THREE.MeshBasicMaterial({ map: this.screenTex, toneMapped: false });
    this.screenMesh = new THREE.Mesh(scrGeo, scrMat);
    this.screenMesh.position.set(0, 0.02, 0.538);
    this.screenMesh.renderOrder = 6;
    this.bodyPivot.add(this.screenMesh);

    // Subtle curved glass sheen overlay
    const glassMat = new THREE.MeshBasicMaterial({
      map: this._makeGlassSheenTex(),
      transparent: true,
      depthWrite: false,
      opacity: 0.62,
    });
    const glass = new THREE.Mesh(scrGeo, glassMat);
    glass.position.set(0, 0.02, 0.544);
    glass.renderOrder = 7;
    this.bodyPivot.add(glass);

    // Invisible interactive hit zones: top head/crown, chin, nose
    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.55, 10, 8), invMat);
    headHit.position.set(0, 0.58, 0.12);
    this.bodyPivot.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.30, 10, 8), invMat);
    chinHit.position.set(0, -0.45, 0.36);
    this.bodyPivot.add(chinHit);
    this._regHit(chinHit, 'chin');

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.20, 10, 8), invMat);
    noseHit.position.set(0, 0.02, 0.48);
    this.bodyPivot.add(noseHit);
    this._regHit(noseHit, 'nose');

    // Side ear-pods (pivot gently with emotions & glow on music)
    this.podMat = new THREE.MeshStandardMaterial({ color: this._skin.pod, roughness: 0.4, metalness: 0.35 });
    this.podGlowMat = new THREE.MeshBasicMaterial({ color: this._skin.accent });
    this.earPods = [];
    for (const s of [-1, 1]) {
      const pod = new THREE.Group();
      pod.position.set(s * 0.72, 0.08, 0.0);
      const cap = new THREE.Mesh(new THREE.CylinderGeometry(0.18, 0.16, 0.13, 22), this.podMat);
      cap.rotation.z = s * Math.PI * 0.5;
      const ring = new THREE.Mesh(new THREE.TorusGeometry(0.11, 0.018, 8, 22), this.podGlowMat);
      ring.rotation.y = s * Math.PI * 0.5;
      ring.position.x = s * 0.068;
      pod.add(cap, ring);
      this.bodyPivot.add(pod);
      this.earPods.push({ group: pod, s });
      this._regHit(cap, 'head');
    }

    // Spring-physics top antenna + LED bulb + voice ripples
    this.antennaPivot = new THREE.Group();
    this.antennaPivot.position.set(0, 0.68, -0.02);
    this.bodyPivot.add(this.antennaPivot);

    const stemMat = new THREE.MeshStandardMaterial({ color: '#A8B3C5', roughness: 0.25, metalness: 0.75 });
    this.bulbMat = new THREE.MeshStandardMaterial({
      color: '#34D399',
      emissive: new THREE.Color('#34D399'),
      emissiveIntensity: 0.7,
      roughness: 0.25,
    });
    this.antennaBulb = new THREE.Mesh(new THREE.SphereGeometry(0.105, 18, 14), this.bulbMat);
    this.antennaTube = new TaperTube3D(10, 8, stemMat, 5);
    this.antennaPivot.add(this.antennaTube.mesh, this.antennaBulb);
    this._regHit(this.antennaBulb, 'tail');

    this.antennaRings = [];
    for (let i = 0; i < 3; i++) {
      const ringMat = new THREE.MeshBasicMaterial({ color: '#38BDF8', transparent: true, opacity: 0, side: THREE.DoubleSide, depthWrite: false });
      const ring = new THREE.Mesh(new THREE.RingGeometry(0.13, 0.155, 28), ringMat);
      ring.userData.phase = i / 3;
      this.antennaPivot.add(ring);
      this.antennaRings.push(ring);
    }

    // Floating magnetic orb hands
    this.hands = [];
    this.handSprings = [
      new Spring3D(-0.76, 0.34, 0.42, 6.6, 0.56),
      new Spring3D(0.76, 0.34, 0.42, 6.6, 0.56),
    ];
    this.handPressAmt = [0, 0];
    this.handMat = new THREE.MeshStandardMaterial({ color: this._skin.hand, roughness: 0.32, metalness: 0.45 });
    this.palmLedMat = new THREE.MeshBasicMaterial({ color: this._skin.accent });
    for (let i = 0; i < 2; i++) {
      const hg = new THREE.Group();
      const sphere = new THREE.Mesh(new THREE.SphereGeometry(0.135, 18, 14), this.handMat);
      sphere.scale.set(1.08, 0.85, 1.05);
      const stripe = new THREE.Mesh(new THREE.TorusGeometry(0.115, 0.015, 8, 20), this.palmLedMat);
      stripe.rotation.x = Math.PI * 0.5;
      hg.add(sphere, stripe);
      this.botRoot.add(hg);
      this.hands.push(hg);
      this._regHit(sphere, 'body');
    }

    // Accessories mount on chassis top
    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.48, 0.02);
    this.bodyPivot.add(this.accessoryMount);

    // Continuous physics state
    this.leanSpring = new Spring1D(0, 3.8, 0.62);
    this.tiltSpring = new Spring1D(0, 3.5, 0.62);
    this.nodSpring = new Spring1D(0, 5.2, 0.52);
    this.antSpringX = new Spring1D(0, 4.6, 0.32);
    this.antSpringZ = new Spring1D(0, 4.6, 0.32);
    this.bars = new Array(13).fill(0);
    this._lastDragVx = 0;
  }

  setSkin(skinId) {
    const p = XIAOZHI_SKIN_PRESETS[skinId] || XIAOZHI_SKIN_PRESETS.cyber;
    this._skin = p;
    this._skinId = XIAOZHI_SKIN_PRESETS[skinId] ? skinId : 'cyber';
    this.bodyMat.color.set(p.shell);
    this.bezelMat.color.set(p.bezel);
    this.podMat.color.set(p.pod);
    this.footMat.color.set(p.foot);
    this.handMat.color.set(p.hand);
    this.ledMat.color.set(p.accent);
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
    // Soft corner bloom
    const g = ctx.createLinearGradient(0, 0, 256, 256);
    g.addColorStop(0.0, 'rgba(255,255,255,0.30)');
    g.addColorStop(0.28, 'rgba(255,255,255,0.05)');
    g.addColorStop(0.42, 'rgba(255,255,255,0.0)');
    g.addColorStop(1.0, 'rgba(255,255,255,0.0)');
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 256, 256);
    // Curved glass reflection band + a thin sharp streak (reads as a real glass visor)
    ctx.save();
    ctx.translate(128, 128);
    ctx.rotate(-0.72);
    const band = ctx.createLinearGradient(0, -150, 0, -104);
    band.addColorStop(0, 'rgba(255,255,255,0)');
    band.addColorStop(0.5, 'rgba(255,255,255,0.34)');
    band.addColorStop(1, 'rgba(255,255,255,0)');
    ctx.fillStyle = band;
    ctx.beginPath();
    ctx.ellipse(0, -126, 170, 22, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = 'rgba(255,255,255,0.5)';
    ctx.beginPath();
    ctx.ellipse(-8, -100, 110, 4, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
    // Inner vignette so the screen feels recessed
    const vg = ctx.createRadialGradient(128, 128, 70, 128, 128, 190);
    vg.addColorStop(0, 'rgba(0,0,0,0)');
    vg.addColorStop(1, 'rgba(0,0,0,0.35)');
    ctx.fillStyle = vg;
    ctx.fillRect(0, 0, 256, 256);
    const tex = new THREE.CanvasTexture(c);
    tex.colorSpace = THREE.SRGBColorSpace;
    return tex;
  }

  triggerNod(impulse = 0.25) {
    this.nodSpring.v = clamp(this.nodSpring.v + impulse, -2.5, 2.5);
    this.antSpringZ.v = clamp(this.antSpringZ.v + impulse * 0.8, -2.5, 2.5);
  }

  triggerSquash(impulse = -0.22) {
    this.nodSpring.v = clamp(this.nodSpring.v + impulse * 0.6, -2.5, 2.5);
    this.antSpringX.v = clamp(this.antSpringX.v + (Math.random() - 0.5) * 1.4, -2.5, 2.5);
  }

  strikePaw(pawIdx, worldTarget) {
    const sp = this.handSprings[pawIdx];
    this.botRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.6;
    this.handPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, 2.08, 0.25);
    this.botRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, 1.04, 0.50);
    this.botRoot.localToWorld(out);
    return out;
  }

  _drawVisor(state, now) {
    const ctx = this.sctx;
    const W = 512;
    const H = 440;
    const {
      mode,
      level,
      listenBlend,
      lookX,
      lookY,
      blink,
      happy,
      angry,
      curious,
      dizzy,
      dizzyPhase,
      boop,
      privacy,
      hwMode,
    } = state;

    // Deep obsidian studio screen
    ctx.fillStyle = '#0F131A';
    ctx.fillRect(0, 0, W, H);

    // Subtle radial glow behind face
    const bg = ctx.createRadialGradient(256, 185, 20, 256, 185, 240);
    bg.addColorStop(0, hwMode === 'low_battery' ? 'rgba(255, 92, 92, 0.12)' : 'rgba(56, 189, 248, 0.10)');
    bg.addColorStop(1, 'rgba(15, 19, 26, 0)');
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    const eyeCol = angry > 0.35 ? '#FF6B35'
      : hwMode === 'low_battery' ? '#FF5C5C'
      : curious > 0.35 ? '#FBBF24'
      : this._skin.eye;

    const lx = 166 + lookX * 22 + boop * 26;
    const rx = 346 + lookX * 22 - boop * 26;
    const ey = 166 - lookY * 18;
    const isSleep = mode === 'sleep';

    // Blush glow
    {
      // always a faint rosy cheek; brighter when happy / listening / curious
      const glow = (happy > 0.25 || listenBlend > 0.25 || curious > 0.3) ? 0.58 : 0.24;
      for (const bx of [108, 404]) {
        const bg2 = ctx.createRadialGradient(bx, 224, 2, bx, 224, 38);
        bg2.addColorStop(0, `rgba(244, 114, 182, ${glow})`);
        bg2.addColorStop(1, 'rgba(244, 114, 182, 0)');
        ctx.fillStyle = bg2;
        ctx.beginPath();
        ctx.arc(bx, 224, 38, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    // Eyes
    const drawRoundedEye = (cx, cy, w, h, col) => {
      const eh = Math.max(10, h * (1 - blink * 0.92));
      ctx.save();
      ctx.shadowColor = col;
      ctx.shadowBlur = 22;
      ctx.fillStyle = col;
      ctx.beginPath();
      ctx.roundRect(cx - w * 0.5, cy - eh * 0.5, w, eh, Math.min(w, eh) * 0.48);
      ctx.fill();
      ctx.restore();
      if (eh > 30) {
        ctx.fillStyle = '#FFFFFF';
        ctx.beginPath();
        ctx.arc(cx + w * 0.17, cy - eh * 0.22, 10, 0, Math.PI * 2);
        ctx.fill();
        ctx.globalAlpha = 0.65;
        ctx.beginPath();
        ctx.arc(cx - w * 0.18, cy + eh * 0.20, 5.5, 0, Math.PI * 2);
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
      ctx.scale(s * 1.35, s * 1.35);
      ctx.shadowColor = '#FF6B93';
      ctx.shadowBlur = 20;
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
      // Privacy shield eyes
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
    } else if (hwMode === 'media' && happy < 0.3 && angry < 0.3) {
      // Cool shades while listening to music!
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
      ctx.strokeStyle = 'rgba(255,255,255,0.7)';
      ctx.lineWidth = 5;
      for (const cx of [lx, rx]) {
        ctx.beginPath();
        ctx.moveTo(cx - 34, ey - 16);
        ctx.lineTo(cx - 10, ey - 16);
        ctx.stroke();
      }
      ctx.restore();
    } else if (happy > 0.65) {
      const beat = 1 + 0.08 * Math.sin(now * 9);
      drawHeart(lx, ey, beat);
      drawHeart(rx, ey, beat);
    } else if (happy > 0.3) {
      ctx.save();
      ctx.strokeStyle = '#34D399';
      ctx.shadowColor = '#34D399';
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
      drawRoundedEye(lx, ey, 72, 86, eyeCol);
      drawRoundedEye(rx, ey, 72, 86, eyeCol);
      ctx.fillStyle = '#0F131A';
      ctx.fillRect(lx - 48, ey - 54, 96, 56);
      ctx.fillRect(rx - 48, ey - 54, 96, 56);
      ctx.fillStyle = eyeCol;
      ctx.fillRect(lx - 38, ey, 76, 9);
      ctx.fillRect(rx - 38, ey, 76, 9);
    } else {
      const ew = curious > 0.3 ? 82 : listenBlend > 0.3 ? 80 : angry > 0.25 ? 78 : 74;
      const eh = curious > 0.3 ? 104 : listenBlend > 0.3 ? 102 : angry > 0.25 ? 92 : 94;
      drawRoundedEye(lx, ey, ew, eh, eyeCol);
      drawRoundedEye(rx, ey, ew, eh, eyeCol);

      if (angry > 0.25) {
        // Slanted angry visor brow cut
        ctx.fillStyle = '#0F131A';
        ctx.beginPath();
        ctx.moveTo(lx - 46, ey - 56);
        ctx.lineTo(lx + 46, ey - 56);
        ctx.lineTo(lx + 46, ey - 56 + 56 * angry);
        ctx.closePath();
        ctx.fill();
        ctx.beginPath();
        ctx.moveTo(rx - 46, ey - 56);
        ctx.lineTo(rx + 46, ey - 56);
        ctx.lineTo(rx - 46, ey - 56 + 56 * angry);
        ctx.closePath();
        ctx.fill();
      }
    }

    // Mouth (honoring xiaozhi_face.cc Talk / Smile / Grin / Frown)
    const mx = 256 + lookX * 10;
    const my = 258;
    ctx.save();
    ctx.strokeStyle = eyeCol;
    ctx.fillStyle = eyeCol;
    ctx.lineWidth = 10;
    ctx.lineCap = 'round';
    const openAmt = Math.max(listenBlend > 0.25 ? level : 0, state.mouthExtra || 0);
    if (openAmt > 0.10 && privacy < 0.5) {
      const mh = clamp(14 + openAmt * 38, 14, 52);
      const mw = 44 + mh * 0.45;
      ctx.beginPath();
      ctx.roundRect(mx - mw * 0.5, my - mh * 0.5, mw, mh, Math.min(mw, mh) * 0.45);
      ctx.fill();
      if (mh >= 24) {
        ctx.fillStyle = '#0F131A';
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
      ctx.arc(mx, my + 24, 26, 1.18 * Math.PI, 1.82 * Math.PI);
      ctx.stroke();
    } else if (isSleep) {
      ctx.fillRect(mx - 12, my, 24, 8);
    } else {
      ctx.beginPath();
      ctx.arc(mx, my - 12, 26, 0.18 * Math.PI, 0.82 * Math.PI);
      ctx.stroke();
    }
    ctx.restore();

    // 13 live PCM audio spectrum bars at bottom of visor (Emerald -> Sky -> Violet)
    const barCount = 13;
    const barW = 20;
    const barGap = 13;
    const totalBarW = barCount * barW + (barCount - 1) * barGap;
    const bx0 = (W - totalBarW) * 0.5;
    const byBot = 398;

    for (let i = 0; i < barCount; i++) {
      const dist = Math.abs(i - 6) / 6;
      const env = listenBlend > 0.1
        ? level * (1.0 - dist * 0.45) * (0.65 + 0.35 * Math.sin(now * 16 + i * 1.15))
        : hwMode === 'media'
          ? (0.32 + 0.55 * (0.5 + 0.5 * Math.sin(now * 8 + i * 0.9))) * (1 - dist * 0.35)
          : 0.10 + 0.04 * Math.sin(now * 2.5 + i * 0.5);
      this.bars[i] = approach(this.bars[i], clamp(env, 0.08, 1.0), 18, 0.033);
      const bh = 8 + this.bars[i] * 66;
      const col = i < 4 ? '#34D399' : i < 9 ? '#38BDF8' : '#C084FC';
      ctx.fillStyle = col;
      ctx.globalAlpha = listenBlend > 0.1 || hwMode === 'media' ? 0.95 : 0.48;
      ctx.beginPath();
      ctx.roundRect(bx0 + i * (barW + barGap), byBot - bh, barW, bh, 8);
      ctx.fill();
    }
    ctx.globalAlpha = 1;

    this.screenTex.needsUpdate = true;
  }

  update(state, dt, now) {
    const {
      mode,
      level,
      typingBlend,
      listenBlend,
      mousing,
      mouseTopWorld,
      lbtn,
      rbtn,
      lookX,
      lookY,
      happy,
      angry,
      curious,
      dizzy,
      boop,
      privacy,
      dragging,
      dragVx,
      byeWave,
      hwMode,
      pawTargets,
      pawKeyActive,
      micHoldWorld,
    } = state;

    const hoverBob = (mode === 'sleep' ? 0.02 : 0.05) * Math.sin(now * 2.5);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * -0.10) + (typingBlend * 0.08) + (mousing ? -0.12 : 0) + clamp(-dragVx * 0.03, -0.25, 0.25);
    const targetTilt = (listenBlend * 0.08) + (curious * 0.12) + (musicBeat * 0.07) + clamp(-dragVx * 0.04, -0.32, 0.32)
      + (dizzy * Math.sin(now * 8.5) * 0.14);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);

    this.bodyPivot.position.set(lean * 0.35, 0.92 + hoverBob - Math.abs(nod) * 0.08 + (boop * -0.06), typingBlend * 0.07);
    this.bodyPivot.rotation.set(
      typingBlend * 0.10 - listenBlend * 0.04 + nod * 0.32,
      lookX * 0.20,
      tilt,
    );

    // Ear pods tilt & glow (expand & pulse prismatically during music mode!)
    if (hwMode === 'media') {
      const pulse = 0.5 + 0.5 * Math.sin(now * 5.2);
      this.podGlowMat.color.setHSL(0.56 + pulse * 0.22, 0.95, 0.64);
      this.palmLedMat.color.setHSL(0.56 + pulse * 0.22, 0.95, 0.64);
    } else if (listenBlend > 0.2) {
      this.podGlowMat.color.set('#34D399');
      this.palmLedMat.color.set('#34D399');
    } else {
      this.podGlowMat.color.set(this._skin.accent);
      this.palmLedMat.color.set(this._skin.accent);
    }

    const podScale = hwMode === 'media' ? 1.24 : 1.0;
    for (const ep of this.earPods) {
      ep.group.scale.setScalar(podScale);
      ep.group.rotation.z = ep.s * (-0.06 + angry * 0.22 - listenBlend * 0.08);
    }

    // Spring-physics antenna + status LED color
    const dragAcc = (dragVx - this._lastDragVx) / Math.max(0.016, dt);
    this._lastDragVx = dragVx;
    const antDroop = (hwMode === 'low_battery' || mode === 'sleep') ? 0.32 : 0;
    const ax = clamp(this.antSpringX.step(clamp(-dragVx * 0.08 - dragAcc * 0.004 - tilt * 0.45, -0.45, 0.45), dt), -0.45, 0.45);
    const az = clamp(this.antSpringZ.step(antDroop + clamp(nod * 0.5 + Math.sin(now * 3) * 0.04, -0.35, 0.45), dt), -0.35, 0.45);
    const topPos = new THREE.Vector3(ax, 0.44 - Math.abs(ax) * 0.18, az);
    this.antennaTube.update(
      (t, out) => {
        out.set(topPos.x * t * t, topPos.y * t, topPos.z * t * t);
      },
      (t) => mix(0.032, 0.018, t),
    );
    this.antennaBulb.position.copy(topPos);

    if (angry > 0.3 || hwMode === 'low_battery') {
      this.bulbMat.color.set('#FF5C5C');
      this.bulbMat.emissive.set('#FF5C5C');
    } else if (listenBlend > 0.2) {
      this.bulbMat.color.set('#4EDCA0');
      this.bulbMat.emissive.set('#4EDCA0');
    } else if (hwMode === 'media') {
      this.bulbMat.color.set('#C084FC');
      this.bulbMat.emissive.set('#C084FC');
    } else {
      this.bulbMat.color.set(this._skin.accent);
      this.bulbMat.emissive.set(this._skin.accent);
    }
    this.bulbMat.emissiveIntensity = 0.5 + level * 0.9 + (happy * 0.5);

    for (const r of this.antennaRings) {
      r.position.copy(topPos);
      if (listenBlend > 0.15 && level > 0.12) {
        r.userData.phase = (r.userData.phase + dt * (0.9 + level * 0.8)) % 1.0;
        const u = r.userData.phase;
        r.scale.setScalar(1 + u * (1.2 + level * 0.85));
        r.material.opacity = (1 - u) * Math.min(0.55, level * 0.8) * listenBlend;
      } else {
        r.material.opacity = approach(r.material.opacity, 0, 10, dt);
      }
    }

    // Feet dangle when dragged
    const dragAmt = dragging ? 1 : 0;
    for (let i = 0; i < this.feet.length; i++) {
      const f = this.feet[i];
      const sw = Math.sin(now * 10 + i) * 0.09 * dragAmt;
      f.mesh.position.set(f.bx + sw, f.by - 0.10 * dragAmt, f.bz);
      f.mesh.rotation.z = sw * 1.6;
    }

    // Floating orb hands (rest beside body, hold wireless mouse on left, strike real keys on both sides)
    const tmpTarget = new THREE.Vector3();
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.handSprings[i];
      this.handPressAmt[i] = approach(this.handPressAmt[i], 0, 14, dt);
      const useMouse = (i === 0) && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, 1.02, 0.62);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.95, 1.48 + Math.sin(now * 12) * 0.14, 0.36);
      } else if (dragging) {
        sp.target.set(s * 0.85, 0.88 + Math.sin(now * 10 + i) * 0.08, 0.35);
      } else if (useMouse) {
        this.botRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        const clickDrop = (lbtn || rbtn) ? -0.025 : 0.0;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.04 + clickDrop, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.botRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        const hop = Math.sin(this.handPressAmt[i] * Math.PI) * 0.16;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.04 + hop, tmpTarget.z);
      } else if (listenBlend > 0.35) {
        sp.target.set(s * 0.72, 0.68 + Math.sin(now * 7 + i) * 0.06 * (0.4 + level), 0.44);
      } else {
        sp.target.set(s * 0.74, 0.36 + Math.sin(now * 2.8 + i * 0.7) * 0.04, 0.46);
      }
      this.hands[i].position.copy(sp.step(dt));
    }

    this._drawVisor(state, now);
  }
}
