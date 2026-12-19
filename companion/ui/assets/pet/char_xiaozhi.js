/**
 * XiaozhiBot3D — Cute Designer-Toy AI Companion Bot:
 * - Soft pillowy ceramic-vinyl rounded chassis (zero boxy toaster / radio handle / stickers)
 * - Twin glowing cat-ear acoustic pods + sleek halo ear-cups
 * - Large curved glossy glass visor driven at 60fps by CanvasTexture (xiaozhi_face.cc DNA)
 * - Floating ceramic pill-mitt hands + stubby boots + signature heart pose ("比个心")
 * - 4 designer finishes: 'cyber' (曜石青), 'snow' (星霜白), 'amber' (暖金黑), 'sakura' (樱雾粉)
 */

import * as THREE from '../vendor/three.module.min.js';
import { buildBotAntenna, buildBotHalo, buildSakuraFlower } from './pet_plush.js';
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
    shellEmissive: '#0B121E',
    bezel: '#344154',
    pod: '#273140',
    foot: '#262E3C',
    hand: '#2E3A4D',
    accent: '#34E8B0',
    eye: '#34E8B0',
    eyeTop: '#107E68',
    eyeBottom: '#A6FFE0',
    earGlow: '#38BDF8',
    bgGlow: 'rgba(52, 232, 176, 0.14)',
    eqCols: ['#34D399', '#38BDF8', '#A78BFA'],
    starEye: false,
    lashFlick: false,
    prop: 'earRings',
  },
  snow: {
    shell: '#F2F5FA',
    shellEmissive: '#000000',
    bezel: '#D4DFEE',
    pod: '#E2E9F4',
    foot: '#C7D3E6',
    hand: '#E8EFF8',
    accent: '#38BDF8',
    eye: '#4CC9FF',
    eyeTop: '#1A76C8',
    eyeBottom: '#BFF2FF',
    earGlow: '#60A5FA',
    bgGlow: 'rgba(96, 165, 250, 0.15)',
    eqCols: ['#60A5FA', '#38BDF8', '#BAE6FD'],
    starEye: true,
    lashFlick: false,
    prop: 'halo',
  },
  amber: {
    shell: '#241E1B',
    shellEmissive: '#160E09',
    bezel: '#4A3C32',
    pod: '#362B25',
    foot: '#2E2520',
    hand: '#3E3129',
    accent: '#FFB84D',
    eye: '#FFB84D',
    eyeTop: '#A85C0E',
    eyeBottom: '#FFF0A8',
    earGlow: '#FF8A3D',
    bgGlow: 'rgba(255, 184, 77, 0.14)',
    eqCols: ['#F59E0B', '#FBBF24', '#FDE68A'],
    starEye: false,
    lashFlick: false,
    prop: 'antenna',
  },
  sakura: {
    shell: '#F7DCE7',
    shellEmissive: '#000000',
    bezel: '#E7B9CB',
    pod: '#EFC6D6',
    foot: '#DFB2C3',
    hand: '#F1C8D8',
    accent: '#FF6B9D',
    eye: '#FF7EB0',
    eyeTop: '#A82658',
    eyeBottom: '#FFD4E6',
    earGlow: '#F472B6',
    bgGlow: 'rgba(244, 114, 182, 0.15)',
    eqCols: ['#F472B6', '#FB7185', '#FDE047'],
    starEye: true,
    lashFlick: true,
    prop: 'sakura',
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
    this.footMat = new THREE.MeshStandardMaterial({ color: this._skin.foot, roughness: 0.28, metalness: 0.14 });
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
      roughness: 0.24,
      metalness: 0.12,
      emissive: new THREE.Color(this._skin.shellEmissive),
      emissiveIntensity: 0.35,
    });
    this.chassisMesh = new THREE.Mesh(bodyGeo, this.bodyMat);
    this.bodyPivot.add(this.chassisMesh);
    this._regHit(this.chassisMesh, 'body');

    // Smooth metallic visor bezel frame
    const bezelGeo = makeRoundedChassisGeo(1.08, 0.92, 0.08, 0.28, 0.045);
    this.bezelMat = new THREE.MeshStandardMaterial({
      color: this._skin.bezel,
      roughness: 0.24,
      metalness: 0.42,
    });
    const bezel = new THREE.Mesh(bezelGeo, this.bezelMat);
    bezel.position.set(0, 0.01, 0.45);
    this.bodyPivot.add(bezel);

    // Cute rounded cat-ear acoustic pods on top + cyber/sakura ear accents!
    this.earPodsTop = [];
    const catEarGeo = makeCatEarPodGeo();
    this.earShellMat = new THREE.MeshStandardMaterial({
      color: this._skin.shell,
      roughness: 0.24,
      metalness: 0.12,
      emissive: new THREE.Color(this._skin.shellEmissive),
      emissiveIntensity: 0.35,
    });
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

    // Signature per-finish 3D hardware accents + clickable spring hitboxes
    const invMat = new THREE.MeshBasicMaterial({ visible: false });

    this.earRingsGroup = new THREE.Group();
    const cuffMat = new THREE.MeshBasicMaterial({ color: '#38BDF8' });
    for (const [cy, cr] of [[0.01, 0.072], [0.09, 0.060]]) {
      const cuff = new THREE.Mesh(new THREE.TorusGeometry(cr, 0.015, 8, 22), cuffMat);
      cuff.position.set(0.112, cy, 0.042);
      cuff.rotation.set(0.32, 0.28, -0.42);
      this.earRingsGroup.add(cuff);
    }
    const ringsHit = new THREE.Mesh(new THREE.SphereGeometry(0.14, 8, 8), invMat);
    ringsHit.position.set(0.11, 0.05, 0.04);
    this.earRingsGroup.add(ringsHit);
    this._regHit(ringsHit, 'head_prop');
    this.earPodsTop[1].group.add(this.earRingsGroup);

    this.sakuraGroup = buildSakuraFlower();
    this.sakuraGroup.position.set(0.032, 0.045, 0.115);
    this.sakuraGroup.rotation.set(0.05, 0.25, -0.22);
    this.sakuraGroup.scale.setScalar(0.92);
    const sakuraHit = new THREE.Mesh(new THREE.SphereGeometry(0.15, 8, 8), invMat);
    this.sakuraGroup.add(sakuraHit);
    this._regHit(sakuraHit, 'head_prop');
    this.earPodsTop[1].group.add(this.sakuraGroup);

    this.haloGroup = buildBotHalo('#7DD3FC');
    this.haloGroup.position.set(0, 0.94, 0.0);
    this.haloGroup.rotation.x = 0.08;
    const haloHit = new THREE.Mesh(new THREE.SphereGeometry(0.24, 8, 8), invMat);
    haloHit.scale.set(1.2, 0.45, 1.0);
    this.haloGroup.add(haloHit);
    this._regHit(haloHit, 'head_prop');
    this.bodyPivot.add(this.haloGroup);

    this.antennaGroup = buildBotAntenna('#D9A84E', '#FFB84D');
    this.antennaGroup.position.set(0, 0.70, -0.02);
    const antHit = new THREE.Mesh(new THREE.SphereGeometry(0.17, 8, 8), invMat);
    antHit.position.set(0, 0.14, 0);
    this.antennaGroup.add(antHit);
    this._regHit(antHit, 'head_prop');
    this.bodyPivot.add(this.antennaGroup);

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
      this._regHit(cap, 'charm');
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
    this.handMat = new THREE.MeshStandardMaterial({ color: this._skin.hand, roughness: 0.22, metalness: 0.14 });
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
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.podSpring = new Spring1D(0, 6.8, 0.28);
    this.bars = new Array(13).fill(0);
    this.setSkin('cyber');
  }

  setSkin(skinId) {
    const p = XIAOZHI_SKIN_PRESETS[skinId] || XIAOZHI_SKIN_PRESETS.cyber;
    this._skin = p;
    this._skinId = XIAOZHI_SKIN_PRESETS[skinId] ? skinId : 'cyber';
    this.bodyMat.color.set(p.shell);
    this.bodyMat.emissive.set(p.shellEmissive);
    this.earShellMat.color.set(p.shell);
    this.earShellMat.emissive.set(p.shellEmissive);
    this.bezelMat.color.set(p.bezel);
    this.podMat.color.set(p.pod);
    this.footMat.color.set(p.foot);
    this.handMat.color.set(p.hand);
    this.earGlowMat.color.set(p.earGlow);
    this.earRingsGroup.visible = p.prop === 'earRings';
    this.sakuraGroup.visible = p.prop === 'sakura';
    this.haloGroup.visible = p.prop === 'halo';
    this.antennaGroup.visible = p.prop === 'antenna';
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

  pokeHeadProp() {
    this.headPropSpring.v = clamp(this.headPropSpring.v + (Math.random() > 0.5 ? 7.5 : -7.5), -10, 10);
    this.triggerNod(0.24);
  }

  pokeCharm() {
    this.podSpring.v = clamp(this.podSpring.v + (Math.random() > 0.5 ? 6.5 : -6.5), -8, 8);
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
    out.set(this.gazeX * 0.018, -0.05, 0.68);
    this.bodyPivot.localToWorld(out);
    return out;
  }

  _drawVisor(state, now, sigHeart) {
    const ctx = this.sctx;
    const W = 512;
    const H = 440;
    const {
      mode, level, listenBlend, listenPause = 0, listenLoud = 0, listenDone = 0, blink, happy, angry, curious, dizzy, dizzyPhase, boop, privacy, hwMode,
      trick = '', trickTime = -1, trickDur = 0, melt = 0,
    } = state;
    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const isReboot = trick === 'reboot' && tu >= 0;
    const isRebootLoad = isReboot && tu < 0.54;
    const isRebootWink = isReboot && tu >= 0.54;
    const isDJ = trick === 'dj' && tu >= 0;
    const isSpin = trick === 'spin360' && tu >= 0;
    const isRadar = trick === 'radar_scan' && tu >= 0;
    const isDisco = trick === 'party_disco' && tu >= 0;

    ctx.fillStyle = '#0E121A';
    ctx.fillRect(0, 0, W, H);

    const bg = ctx.createRadialGradient(256, 190, 20, 256, 190, 240);
    bg.addColorStop(0, hwMode === 'low_battery' ? 'rgba(255, 92, 92, 0.16)' : this._skin.bgGlow);
    bg.addColorStop(1, 'rgba(14, 18, 26, 0)');
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    const isDefaultMood = !(angry > 0.35 || hwMode === 'low_battery' || curious > 0.35);
    const eyeCol = angry > 0.35 ? '#FF6B35'
      : hwMode === 'low_battery' ? '#FF5C5C'
      : curious > 0.35 ? '#FBBF24'
      : this._skin.eye;
    const eyeTopCol = isDefaultMood ? this._skin.eyeTop : eyeCol;
    const eyeBotCol = isDefaultMood ? this._skin.eyeBottom : eyeCol;

    const lx = 166 + this.gazeX * 26 + boop * 24;
    const rx = 346 + this.gazeX * 26 - boop * 24;
    const ey = 172 - this.gazeY * 22;
    const isSleep = mode === 'sleep';

    // Soft glowing rosy cheek blush + twin sparkle highlights
    {
      const glow = (happy > 0.25 || melt > 0.25 || isSpin || isDisco || isRadar || isRebootWink || sigHeart > 0.25 || listenBlend > 0.25 || curious > 0.3) ? 0.68 : 0.36;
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

    const drawRoundedEye = (cx, cy, w, h, col, side = 1) => {
      const eh = Math.max(10, h * (1 - blink * 0.92));
      ctx.save();
      ctx.shadowColor = col;
      ctx.shadowBlur = 16;
      const irisGrad = ctx.createRadialGradient(
        cx + this.gazeX * w * 0.10,
        cy + eh * 0.24,
        w * 0.08,
        cx,
        cy + eh * 0.12,
        Math.max(w, eh) * 0.68,
      );
      irisGrad.addColorStop(0.0, eyeBotCol);
      irisGrad.addColorStop(0.55, col);
      irisGrad.addColorStop(1.0, eyeTopCol);
      ctx.fillStyle = irisGrad;
      ctx.beginPath();
      ctx.roundRect(cx - w * 0.5, cy - eh * 0.5, w, eh, Math.min(w, eh) * 0.48);
      ctx.fill();
      ctx.restore();

      if (eh > 30) {
        // Clip interior layers to eye capsule
        ctx.save();
        ctx.beginPath();
        ctx.roundRect(cx - w * 0.5, cy - eh * 0.5, w, eh, Math.min(w, eh) * 0.48);
        ctx.clip();

        // Lower bounce crescent glow
        const cGlow = ctx.createRadialGradient(cx, cy + eh * 0.42, 4, cx, cy + eh * 0.42, w * 0.58);
        cGlow.addColorStop(0, 'rgba(255, 255, 255, 0.48)');
        cGlow.addColorStop(1, 'rgba(255, 255, 255, 0)');
        ctx.fillStyle = cGlow;
        ctx.fillRect(cx - w * 0.5, cy, w, eh * 0.55);

        // Deep dark pupil
        const px = cx + this.gazeX * w * 0.12;
        const py = cy - this.gazeY * eh * 0.10;
        ctx.fillStyle = '#101520';
        ctx.beginPath();
        ctx.ellipse(px, py, w * 0.27, eh * 0.29, 0, 0, Math.PI * 2);
        ctx.fill();

        // Cool-blue upper cornea sky reflection over pupil
        const sky = ctx.createLinearGradient(cx, cy - eh * 0.48, cx, cy - eh * 0.02);
        sky.addColorStop(0, 'rgba(195, 224, 255, 0.30)');
        sky.addColorStop(1, 'rgba(195, 224, 255, 0.0)');
        ctx.fillStyle = sky;
        ctx.beginPath();
        ctx.ellipse(cx, cy - eh * 0.26, w * 0.42, eh * 0.24, 0, 0, Math.PI * 2);
        ctx.fill();

        // Layer 5: multi-sparkle catchlights (soft halo + tilted oval + companion dot + lower dot/star)
        const hx = px - w * 0.13;
        const hy = py - eh * 0.16;
        const hHalo = ctx.createRadialGradient(hx, hy, 2, hx, hy, 22);
        hHalo.addColorStop(0, 'rgba(255, 255, 255, 0.42)');
        hHalo.addColorStop(1, 'rgba(255, 255, 255, 0)');
        ctx.fillStyle = hHalo;
        ctx.beginPath();
        ctx.arc(hx, hy, 22, 0, Math.PI * 2);
        ctx.fill();

        ctx.fillStyle = '#FFFFFF';
        ctx.beginPath();
        ctx.ellipse(hx, hy, 10.5, 13.0, 0.42, 0, Math.PI * 2);
        ctx.fill();

        ctx.globalAlpha = 0.88;
        ctx.beginPath();
        ctx.arc(px + w * 0.02, py - eh * 0.22, 4.2, 0, Math.PI * 2);
        ctx.fill();

        const sx = px + w * 0.16;
        const sy = py + eh * 0.16;
        if (this._skin.starEye) {
          ctx.save();
          ctx.translate(sx, sy);
          ctx.beginPath();
          ctx.moveTo(0, -8);
          ctx.quadraticCurveTo(1.8, -1.8, 8, 0);
          ctx.quadraticCurveTo(1.8, 1.8, 0, 8);
          ctx.quadraticCurveTo(-1.8, 1.8, -8, 0);
          ctx.quadraticCurveTo(-1.8, -1.8, 0, -8);
          ctx.fill();
          ctx.restore();
        } else {
          ctx.beginPath();
          ctx.arc(sx, sy, 5.2, 0, Math.PI * 2);
          ctx.fill();
        }
        ctx.globalAlpha = 1;
        ctx.restore();

        // Delicate outer-corner glowing lash flicks on Sakura
        if (this._skin.lashFlick) {
          ctx.save();
          ctx.strokeStyle = eyeCol;
          ctx.shadowColor = eyeCol;
          ctx.shadowBlur = 8;
          ctx.lineWidth = 4.2;
          ctx.lineCap = 'round';
          const oxEdge = cx + side * (w * 0.44);
          ctx.beginPath();
          ctx.moveTo(oxEdge, cy - eh * 0.22);
          ctx.quadraticCurveTo(oxEdge + side * 12, cy - eh * 0.29, oxEdge + side * 17, cy - eh * 0.34);
          ctx.moveTo(oxEdge + side * 3, cy - eh * 0.08);
          ctx.quadraticCurveTo(oxEdge + side * 13, cy - eh * 0.13, oxEdge + side * 17, cy - eh * 0.16);
          ctx.stroke();
          ctx.restore();
        }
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
    } else if (state.behavior.loaf > 0.45) {
      ctx.save();
      ctx.fillStyle = eyeCol;
      for (let i = 0; i < 3; i++) {
        const phase = now * 5 - i * 1.3;
        ctx.globalAlpha = 0.65 + 0.35 * Math.sin(phase);
        ctx.beginPath();
        ctx.arc(256 + (i - 1) * 64, ey - Math.sin(phase) * 16, 17, 0, Math.PI * 2);
        ctx.fill();
      }
      ctx.restore();
    } else if (state.lift > 0.45 || state.behavior.surprise || state.behavior.flinch > 0.3) {
      for (const cx of [lx, rx]) drawRoundedEye(cx, ey, 52, 54, eyeCol);
    } else if (isRebootLoad) {
      // Cute "?" buffering dots while rebooting
      ctx.save();
      ctx.fillStyle = '#FBBF24';
      ctx.shadowColor = '#FBBF24';
      ctx.shadowBlur = 14;
      ctx.font = 'bold 64px "Segoe UI", sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('?', 256, ey - 32);
      for (let i = 0; i < 3; i++) {
        const phase = trickTime * 9 - i * 1.1;
        ctx.globalAlpha = 0.45 + 0.55 * (0.5 + 0.5 * Math.sin(phase));
        ctx.beginPath();
        ctx.arc(216 + i * 40, ey + 28, 12, 0, Math.PI * 2);
        ctx.fill();
      }
      ctx.restore();
    } else if (isRebootWink) {
      drawRoundedEye(lx, ey, 94, 118, eyeCol, -1);
      ctx.save();
      ctx.strokeStyle = eyeCol;
      ctx.shadowColor = eyeCol;
      ctx.shadowBlur = 18;
      ctx.lineWidth = 14;
      ctx.lineCap = 'round';
      ctx.beginPath();
      ctx.arc(rx, ey + 18, 38, 1.15 * Math.PI, 1.85 * Math.PI);
      ctx.stroke();
      ctx.restore();
    } else if (sigHeart > 0.25 || happy > 0.65) {
      const beat = 1 + 0.09 * Math.sin(now * 9.5);
      drawHeart(lx, ey, beat);
      drawHeart(rx, ey, beat);
    } else if (isDisco) {
      const drawStarEye = (cx, cy, s, col) => {
        ctx.save();
        ctx.translate(cx, cy);
        ctx.scale(s, s);
        ctx.fillStyle = col;
        ctx.shadowColor = col;
        ctx.shadowBlur = 22;
        ctx.beginPath();
        for (let i = 0; i < 10; i++) {
          const a = (i * Math.PI) / 5 - Math.PI / 2;
          const r = i % 2 === 0 ? 46 : 20;
          const px = Math.cos(a) * r;
          const py = Math.sin(a) * r;
          if (i === 0) ctx.moveTo(px, py);
          else ctx.lineTo(px, py);
        }
        ctx.closePath();
        ctx.fill();
        ctx.restore();
      };
      const beat = 1 + 0.14 * Math.abs(Math.sin(trickTime * 13));
      const hueL = `hsl(${Math.floor((now * 240) % 360)}, 95%, 68%)`;
      const hueR = `hsl(${Math.floor((now * 240 + 120) % 360)}, 95%, 68%)`;
      drawStarEye(lx, ey, beat, hueL);
      drawStarEye(rx, ey, beat, hueR);
    } else if (isRadar) {
      drawRoundedEye(lx, ey, 94, 120, '#2DD4BF', -1);
      drawRoundedEye(rx, ey, 94, 120, '#2DD4BF', 1);
      ctx.save();
      ctx.strokeStyle = '#5EEAD4';
      ctx.shadowColor = '#2DD4BF';
      ctx.shadowBlur = 14;
      ctx.lineWidth = 5;
      // 4 HUD reticle corner brackets
      for (const [bx, by, sx, sy] of [[86, 86, 1, 1], [426, 86, -1, 1], [86, 260, 1, -1], [426, 260, -1, -1]]) {
        ctx.beginPath();
        ctx.moveTo(bx + sx * 30, by);
        ctx.lineTo(bx, by);
        ctx.lineTo(bx, by + sy * 30);
        ctx.stroke();
      }
      const scanY = 80 + (0.5 + 0.5 * Math.sin(trickTime * 5.2)) * 220;
      const sg = ctx.createLinearGradient(0, scanY - 22, 0, scanY + 22);
      sg.addColorStop(0, 'rgba(94, 234, 212, 0)');
      sg.addColorStop(0.5, 'rgba(94, 234, 212, 0.85)');
      sg.addColorStop(1, 'rgba(94, 234, 212, 0)');
      ctx.fillStyle = sg;
      ctx.fillRect(72, scanY - 22, 368, 44);
      ctx.strokeStyle = '#CCFBF1';
      ctx.lineWidth = 3.5;
      ctx.beginPath();
      ctx.moveTo(72, scanY);
      ctx.lineTo(440, scanY);
      ctx.stroke();
      ctx.restore();
    } else if ((hwMode === 'media' || isDJ) && happy < 0.3 && angry < 0.3) {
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
    } else if (happy > 0.3 || isSpin || listenDone > 0.25) {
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
      ctx.save();
      ctx.beginPath();
      ctx.rect(0, ey, W, H - ey);
      ctx.clip();
      drawRoundedEye(lx, ey, 74, 88, eyeCol);
      drawRoundedEye(rx, ey, 74, 88, eyeCol);
      ctx.restore();
      ctx.fillStyle = eyeCol;
      ctx.fillRect(lx - 38, ey, 76, 9);
      ctx.fillRect(rx - 38, ey, 76, 9);
    } else {
      const ew = (curious > 0.3 || listenPause > 0.3 || listenLoud > 0.3) ? 98 : listenBlend > 0.3 ? 92 : 90;
      const eh = (curious > 0.3 || listenPause > 0.3 || listenLoud > 0.3) ? 126 : listenBlend > 0.3 ? 120 : 114;
      ctx.save();
      if (angry > 0.25) {
        const top = ey - eh / 2;
        const inner = top + 56 * angry;
        ctx.beginPath();
        ctx.moveTo(0, top);
        ctx.lineTo(lx - ew / 2, top);
        ctx.lineTo(lx + ew / 2, inner);
        ctx.lineTo(rx - ew / 2, inner);
        ctx.lineTo(rx + ew / 2, top);
        ctx.lineTo(W, top);
        ctx.lineTo(W, H);
        ctx.lineTo(0, H);
        ctx.closePath();
        ctx.clip();
      }
      drawRoundedEye(lx, ey, ew, eh, eyeCol, -1);
      drawRoundedEye(rx, ey, ew, eh, eyeCol, 1);
      ctx.restore();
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
      // Sweet soft cat-like w smile
      ctx.beginPath();
      ctx.arc(mx - 12, my - 5, 13, 0.15 * Math.PI, 0.92 * Math.PI);
      ctx.arc(mx + 12, my - 5, 13, 0.08 * Math.PI, 0.85 * Math.PI);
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
    const [eqA, eqB, eqC] = this._skin.eqCols;
    for (let i = 0; i < barCount; i++) {
      const dist = Math.abs(i - 6) / 6;
      const env = listenBlend > 0.1
        ? level * (1.0 - dist * 0.45) * (0.65 + 0.35 * Math.sin(now * 16 + i * 1.15))
        : (hwMode === 'media' || isDJ || isSpin || isDisco)
          ? (0.35 + 0.58 * (0.5 + 0.5 * Math.sin(now * (isDisco ? 18 : 11) + i * 0.9))) * (1 - dist * 0.35)
          : 0.10 + 0.04 * Math.sin(now * 2.5 + i * 0.5);
      this.bars[i] = approach(this.bars[i], clamp(env, 0.08, 1.0), 18, 0.033);
      const bh = 7 + this.bars[i] * 54;
      const col = isDisco ? `hsl(${Math.floor((now * 280 + i * 26) % 360)}, 95%, 65%)`
        : listenLoud > 0.35 ? (i < 4 ? '#F59E0B' : i < 9 ? '#FB7185' : '#F59E0B')
        : (i < 4 ? eqA : i < 9 ? eqB : eqC);
      ctx.fillStyle = col;
      ctx.globalAlpha = (listenBlend > 0.1 || hwMode === 'media' || isDJ || isSpin || isDisco) ? 0.94 : 0.42;
      ctx.beginPath();
      ctx.roundRect(bx0 + i * (barW + barGap), byBot - bh, barW, bh, 7);
      ctx.fill();
    }
    ctx.globalAlpha = 1;

    // Tiny pulsing REC dot when actively listening
    if (listenBlend > 0.25 && privacy < 0.5 && dizzy < 0.3 && !isReboot && !isDisco && !isRadar) {
      const pulse = 0.55 + 0.45 * Math.sin(now * 7.5);
      ctx.save();
      ctx.fillStyle = listenLoud > 0.35 ? '#F59E0B' : '#FF5C7C';
      ctx.shadowColor = ctx.fillStyle;
      ctx.shadowBlur = 12 * pulse;
      ctx.globalAlpha = pulse;
      ctx.beginPath();
      ctx.arc(402, 86, 14, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
    }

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
      mode, level, typingBlend, listenBlend, listenPause = 0, listenLoud = 0, listenDone = 0, mousing, mouseTopWorld,
      lookX, lookY, happy, angry, curious, dizzy, boop,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive,
      trick = '', trickTime = -1, trickDur = 0, typingCombo = 0, melt = 0,
      chaseSwat = 0, chasePawTarget = null,
    } = state;

    const sigT = state.signatureTime ?? -1;
    const handsBusy = dragging || mousing || pawKeyActive?.some(Boolean) || state.eating || byeWave > 0.1;
    const canSig = mode === 'idle' && privacy < 0.1 && !handsBusy && dizzy < 0.1 && angry < 0.1 && boop < 0.1;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.26, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 7.0)) * sig : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isSpin = trick === 'spin360' && tu >= 0;
    const isDJ = trick === 'dj' && tu >= 0;
    const isReboot = trick === 'reboot' && tu >= 0;
    const isRadar = trick === 'radar_scan' && tu >= 0;
    const isDisco = trick === 'party_disco' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;
    const spinY = isSpin ? smoothstep(0.08, 0.92, tu) * Math.PI * 2 : 0;
    const spinLift = isSpin ? Math.sin(tu * Math.PI) * 0.24 : 0;
    const djBob = isDJ ? Math.abs(Math.sin(trickTime * 11)) * 0.055 * tenv : 0;
    const discoBob = isDisco ? Math.abs(Math.sin(trickTime * 13)) * 0.075 * tenv : 0;

    const hoverBob = (mode === 'sleep' ? 0.008 : 0.016) * Math.sin(now * 2.5);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * -0.05) + (typingBlend * 0.07) + typingCombo * 0.06 + (mousing ? -0.12 : 0) + clamp(-dragVx * 0.03, -0.25, 0.25);
    const targetTilt = state.behavior.tilt - state.nuzzle * 0.26 + (listenBlend * 0.09 + listenPause * 0.14) + (curious * 0.12) + (musicBeat * 0.07)
      + clamp(-dragVx * 0.04, -0.32, 0.32) + (dizzy * Math.sin(now * 8.5) * 0.14) + sig * Math.sin(sigT * 5.0) * 0.10
      + (isDJ ? Math.sin(trickTime * 5.5) * 0.13 * tenv : 0)
      + (isDisco ? Math.sin(trickTime * 6.5) * 0.18 * tenv : 0)
      + (isRadar ? Math.sin(trickTime * 3.6) * 0.14 * tenv : 0)
      + (isReboot && tu < 0.54 ? 0.26 * smoothstep(0, 0.16, tu) : 0);
    const targetSquash = (boop * 0.08) + melt * 0.09 + djBob * 0.8 + discoBob * 0.7 - sigHop * 0.08;

    const keySide = this.keyAge[0] < this.keyAge[1] ? -1 : 1;
    this.gazeX = approach(this.gazeX, clamp(lookX + typingBlend * keySide * 0.18, -1, 1), 14, dt);
    this.gazeY = approach(this.gazeY, clamp(lookY - typingBlend * 0.56, -1, 1), 14, dt);
    this.liftBlend = approach(this.liftBlend, dragging ? 1 : 0, 10, dt);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.16, 0.22);
    const hpS = this.headPropSpring.step(0, dt);
    const podBounce = this.podSpring.step(0, dt);

    this.bodyPivot.position.set(lean * 0.32, 0.88 + hoverBob + sigHop * 0.08 + spinLift + discoBob * 0.65 + listenDone * 0.08 - djBob * 0.45 - melt * 0.04 - Math.abs(nod) * 0.08 + (boop * -0.06), typingBlend * 0.06 + listenBlend * 0.04);
    this.shadow.scale.setScalar(clamp(1.0 - (spinLift + sigHop * 0.08 + discoBob * 0.65) * 0.65, 0.68, 1.05));
    this.bodyPivot.rotation.set(
      typingBlend * 0.09 - listenBlend * 0.04 + nod * 0.32,
      lookX * 0.18 + state.behavior.turn + spinY,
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
    } else if (isReboot && tu < 0.54) {
      this.earGlowMat.color.set('#FBBF24');
      this.podGlowMat.color.set('#FBBF24');
      this.palmLedMat.color.set('#FBBF24');
    } else if (isRadar) {
      this.earGlowMat.color.set('#2DD4BF');
      this.podGlowMat.color.set('#2DD4BF');
      this.palmLedMat.color.set('#2DD4BF');
    } else if (hwMode === 'media' || isSpin || isDJ || isDisco) {
      const pulse = 0.5 + 0.5 * Math.sin(now * (isDisco ? 12.0 : 6.5));
      this.earGlowMat.color.setHSL((now * (isDisco ? 1.1 : 0.45) + pulse * 0.15) % 1.0, 0.95, 0.64);
      this.podGlowMat.color.setHSL((now * (isDisco ? 1.1 : 0.45) + pulse * 0.15) % 1.0, 0.95, 0.64);
      this.palmLedMat.color.setHSL((now * (isDisco ? 1.1 : 0.45) + pulse * 0.15) % 1.0, 0.95, 0.64);
    } else if (listenBlend > 0.2 && listenLoud > 0.35) {
      this.earGlowMat.color.set('#FBBF24');
      this.podGlowMat.color.set('#FBBF24');
      this.palmLedMat.color.set('#FBBF24');
    } else if (listenBlend > 0.2) {
      this.earGlowMat.color.set('#34D399');
      this.podGlowMat.color.set('#34D399');
      this.palmLedMat.color.set('#34D399');
    } else {
      this.earGlowMat.color.set(this._skin.earGlow);
      this.podGlowMat.color.set(this._skin.accent);
      this.palmLedMat.color.set(this._skin.accent);
    }

    // Cat-ear sensor pods + crown hardware accents animate gently (auto-hide crown props when wearing headphones)
    for (const ear of this.earPodsTop) {
      const wiggle = sig * Math.sin(sigT * 12 + ear.s) * 0.12 + curious * 0.10 - angry * 0.25;
      ear.group.rotation.z = -ear.s * (0.22 - wiggle);
    }
    if (this.earRingsGroup.visible) {
      this.earRingsGroup.rotation.z = hpS * 0.10;
    }
    if (this.sakuraGroup.visible) {
      this.sakuraGroup.rotation.z = -0.22 + hpS * 0.09;
    }
    this.haloGroup.visible = this._skin.prop === 'halo' && hwMode !== 'media';
    if (this.haloGroup.visible) {
      this.haloGroup.position.y = 0.94 + Math.sin(now * 3.0) * 0.025 + sigHop * 0.04 + Math.abs(hpS) * 0.014;
      this.haloGroup.rotation.z = hpS * 0.10;
    }
    this.antennaGroup.visible = this._skin.prop === 'antenna' && hwMode !== 'media';
    if (this.antennaGroup.visible) {
      this.antennaGroup.rotation.z = tilt * 0.45 + Math.sin(now * 4.5) * 0.04 + hpS * 0.14;
    }
    const podScale = (hwMode === 'media' ? 1.18 : 1.0) * (1 + Math.abs(podBounce) * 0.03);
    for (const sp of this.sidePods) {
      sp.group.scale.setScalar(podScale);
    }

    // Feet grounded cleanly (tuck up neatly during floating spin360!)
    const dragAmt = Math.max(this.liftBlend, isSpin ? tenv : 0);
    for (let i = 0; i < this.feet.length; i++) {
      const f = this.feet[i];
      const ankle = this.localHand.set(f.bx, -0.62, f.bz).applyMatrix4(this.bodyPivot.matrix);
      const halfHeight = mix(Math.max(0.065, ankle.y * 0.5), f.by, dragAmt);
      const sw = Math.sin(now * 8 + i * 0.9) * 0.038 * dragAmt;
      f.mesh.position.set(ankle.x + sw, ankle.y - halfHeight + sigHop * 0.04 + spinLift * 0.35, ankle.z);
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
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const goal = this.handGoal;
      let contactY = -Infinity;
      if (privacy > 0.5) {
        goal.set(s * 0.18, 0.14, 0.68).applyMatrix4(this.bodyPivot.matrix);
      } else if (swatting) {
        this.botRoot.worldToLocal(goal.copy(chasePawTarget));
        goal.lerpVectors(new THREE.Vector3(0.54, 0.86, 0.52), goal.clone(), chaseSwat);
      } else if (isWipe && i === 1) {
        goal.set(0.32 + Math.sin(tu * Math.PI * 2) * 0.18, 1.46, 0.72);
      } else if (isSpin) {
        const ang = spinY + (s < 0 ? Math.PI : 0);
        const rad = 0.78 + 0.12 * Math.sin(tu * Math.PI);
        goal.set(Math.cos(ang) * rad, 0.65 + spinLift, -Math.sin(ang) * rad + 0.20);
      } else if (isDJ) {
        if (i === 0) goal.set(-0.78, 1.02, 0.24);
        else goal.set(0.54, 0.68 + Math.sin(trickTime * 14) * 0.14 * tenv, 0.66);
      } else if (isReboot && tu < 0.54) {
        goal.set(s * 0.68, 0.64 + Math.sin(trickTime * 4 + i) * 0.04 * tenv, 0.48);
      } else if (isRadar) {
        if (i === 0) goal.set(-0.66, 0.96, 0.44);
        else goal.set(0.42 + Math.sin(trickTime * 5.2) * 0.26 * tenv, 0.72, 0.64);
      } else if (isDisco) {
        const pump = Math.max(0, Math.sin(trickTime * 13 + i * Math.PI)) * tenv;
        goal.set(s * 0.68, 0.76 + pump * 0.58, 0.46);
      } else if (sig > 0.15) {
        // Signature "比个心": raise both hands warmly beside cheeks!
        goal.set(s * 0.56, 0.95 + Math.sin(sigT * 8) * 0.05, 0.58);
      } else if (byeWave > 0.1 && i === 1) {
        goal.set(0.92, 1.44 + Math.sin(now * 12) * 0.14, 0.36);
      } else if (dragging) {
        goal.set(s * 0.76 + state.swing * 0.42, 0.10 + Math.sin(now * 4 + i) * 0.025, 0.38);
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
      } else if (listenBlend > 0.25 || listenDone > 0.2) {
        if (listenDone > 0.25) goal.set(s * 0.68, 1.04, 0.48);
        else goal.set(s * 0.66, 0.68 + level * 0.24 + Math.sin(now * 7 + i) * 0.04 * (0.4 + level), 0.50);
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
