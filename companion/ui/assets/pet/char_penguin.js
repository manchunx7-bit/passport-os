/**
 * AuroraPenguin3D — KuroCat-style Chibi Baby Emperor Penguin:
 * - Seamless one-piece plump mochi-pear silhouette + downy volumetric plush shells
 * - Crisp GLSL heart-lobe white face mask & wide snow-white belly (zero noisy dots)
 * - Sparkling starlight cabochon eyes + winged eyeliner + rosy blush + honey-apricot beak
 * - Plump teardrop flippers (no spindly tubes) + minimalist star charm collar
 * - 4 coats: 'midnight' (极夜蓝), 'ice' (冰雾蓝), 'plum' (奶霜灰), 'silver' (星炭黑)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_HEAD_CY,
  MOCHI_Z_SCALE,
  PlushFurSystem,
  buildMochiPearBody,
  buildSlimCollar,
  buildStarCharm,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushPawGeo,
  deformMochiPearBody,
  makeCurvedFacePatchGeo,
  makeSoftBlushTexture,
} from './pet_plush.js';
import { Spring1D, Spring3D, TaperTube3D, approach, clamp, mix, smoothstep } from './pet_props.js';

const PENGUIN_PEAR_PTS = [
  [0.0, 0.0],
  [0.48, 0.008],
  [0.64, 0.07],
  [0.78, 0.22],
  [0.82, 0.46], // round plump baby penguin tummy
  [0.77, 0.72],
  [0.68, 0.96],
  [0.62, 1.15],
  [0.60, 1.32],
  [0.67, 1.50], // rounder chubbier cheeks
  [0.63, 1.69],
  [0.53, 1.87],
  [0.35, 1.948],
  [0.0, MOCHI_BODY_H],
];

export const PENGUIN_SKIN_PRESETS = {
  midnight: {
    fur: '#2E4766',
    hood: '#1D2F47',
    light: '#FCFDFB',
    foot: '#EEAC6A',
    eyeTop: '#24588E',
    eyeBottom: '#82D8EA',
    collar: '#3E8F98',
    star: '#F7D874',
    isDark: 0.0,
    plushAmt: 0.62,
  },
  ice: {
    fur: '#7398B5',
    hood: '#4F718E',
    light: '#FCFDFD',
    foot: '#F0B678',
    eyeTop: '#2B649A',
    eyeBottom: '#93E2FA',
    collar: '#5E8AB4',
    star: '#FCE48B',
    isDark: 0.0,
    plushAmt: 0.62,
  },
  plum: {
    fur: '#948B88',
    hood: '#665E5E',
    light: '#FFFBF4',
    foot: '#EBB076',
    eyeTop: '#6B4828',
    eyeBottom: '#DFB66E',
    collar: '#A8786E',
    star: '#F5D576',
    isDark: 0.0,
    plushAmt: 0.66,
  },
  silver: {
    fur: '#1E232D',
    hood: '#141820',
    light: '#FBFBF9',
    foot: '#ECAA6A',
    eyeTop: '#3E4898',
    eyeBottom: '#92B8FF',
    collar: '#6972A8',
    star: '#F6DA7B',
    isDark: 1.0,
    plushAmt: 0.56,
  },
};

export class AuroraPenguin3D {
  constructor() {
    this.id = 'penguin';
    this.root = new THREE.Group();
    this.pengRoot = new THREE.Group();
    this.pengRoot.scale.setScalar(0.92);
    this.root.add(this.pengRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = PENGUIN_SKIN_PRESETS.midnight;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uPupilCol: { value: new THREE.Color('#101722') },
      uLashCol: { value: new THREE.Color('#1B2432') },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.50, 0.64) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uCatchlightStyle: { value: 3.0 },
      uLimbalAmt: { value: 0.28 },
      uEyeliner: { value: 0.18 },
    };

    this.shadow = createContactShadow(2.12, 1.72, 0.74);
    this.pengRoot.add(this.shadow);

    // 1) Plump Baby-Emperor Mochi-Pear body + 3 downy plush shells
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(PENGUIN_PEAR_PTS, 0.84);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, MOCHI_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.pengRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    this.bodyShells = [0.33, 0.67, 1.0].map((frac, idx) => {
      const sh = new THREE.Mesh(this.bodyGeo, this.furSystem.createPlushShellMaterial('CAT_BODY', frac));
      sh.frustumCulled = false;
      sh.renderOrder = 2 + idx;
      this.pengRoot.add(sh);
      return sh;
    });

    // 2) Warm honey-apricot plump webbed feet
    this.footMat = new THREE.MeshStandardMaterial({ color: p0.foot, roughness: 0.68 });
    const footGeo = createPlushPawGeo();
    this.feet = [];
    for (const s of [-1, 1]) {
      const f = new THREE.Mesh(footGeo, this.footMat);
      f.scale.set(0.205, 0.095, 0.22);
      const bx = s * 0.45;
      const by = 0.065;
      const bz = 0.40;
      f.position.set(bx, by, bz);
      f.rotation.y = s * 0.34;
      this.pengRoot.add(f);
      this.feet.push({ mesh: f, bx, by, bz });
      this._regHit(f, 'body');
    }

    // 3) Minimalist aurora star collar charm
    this.collarY = 1.23;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, 0.84, p0.collar, 0.017);
    this.collarMat = collarMat;
    this.collarGroup.add(band.mesh);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.015, (neckR + 0.044) * 0.84);
    const { group: starGroup, starMat } = buildStarCharm(p0.star, '#C89B32');
    this.starMat = starMat;
    this.pendantPivot.add(starGroup);
    this.collarGroup.add(this.pendantPivot);
    this.pengRoot.add(this.collarGroup);

    // 4) Head Mount
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.pengRoot.add(this.headMount);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.54, 12, 10), invMat);
    headHit.position.set(0, 0.14, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Wide sparkling starlight eyes + rosy cheek blush (no floating brows!)
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#1B2432' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('248, 142, 162'),
      transparent: true,
      depthWrite: false,
      opacity: 0.52,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.244;
      const ly = 0.092;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.172, 0.162, 0.018, 20, MOCHI_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.92, 0.92], tilt: -0.04 });
      const eyeMesh = new THREE.Mesh(eyeGeo, eyeMat);
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.120, 0.120, t);
          const y = ly - 0.010 + 0.046 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.120, 0.120, t);
          const y = ly - 0.038 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.095, ly - 0.140, 0.112, 0.052, 0.014, 8, MOCHI_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 6) Sweet rounded honey-apricot beak (articulated lower mandible for speech/treats/yawn)
    const billGeo = new THREE.SphereGeometry(1, 20, 14);
    const verts = billGeo.attributes.position;
    for (let i = 0; i < verts.count; i++) {
      const z = verts.getZ(i);
      verts.setXYZ(i, verts.getX(i) * (1 - Math.max(0, z) * 0.56), verts.getY(i), z);
    }
    billGeo.computeVertexNormals();
    const by = -0.030;
    const bz = this._surfaceZ(0, by) + 0.036;
    const upperMat = new THREE.MeshStandardMaterial({ color: '#F0B676', roughness: 0.45 });
    const lowerMat = new THREE.MeshStandardMaterial({ color: '#D38B58', roughness: 0.50 });
    this.upperBeak = new THREE.Mesh(billGeo, upperMat);
    this.upperBeak.scale.set(0.094, 0.046, 0.100);
    this.upperBeak.position.set(0, by, bz);
    this.upperBeak.renderOrder = 13;

    this.lowerBeak = new THREE.Mesh(billGeo, lowerMat);
    this.lowerBeak.scale.set(0.072, 0.030, 0.080);
    this.lowerBeak.position.set(0, by - 0.028, bz - 0.005);
    this.lowerBeak.renderOrder = 12;

    this.headMount.add(this.lowerBeak, this.upperBeak);
    this._regHit(this.upperBeak, 'nose');

    // 7) Plump teardrop penguin flippers (short & chubby paddle shape, never thin noodles!)
    this.arms = [];
    this.paws = [];
    this.pawSprings = [
      new Spring3D(-0.62, 0.54, 0.30, 6.5, 0.68),
      new Spring3D(0.62, 0.54, 0.30, 6.5, 0.68),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    const wingTipGeo = new THREE.SphereGeometry(1, 18, 12);
    for (const s of [-1, 1]) {
      const flipperMat = this.furSystem.createMaterial('ARM', s);
      const flipperTube = new TaperTube3D(16, 12, flipperMat, 0);
      const tipCap = new THREE.Mesh(wingTipGeo, flipperMat);
      tipCap.scale.set(0.098, 0.068, 0.115);
      tipCap.renderOrder = 19;
      this.pengRoot.add(flipperTube.mesh, tipCap);
      this.arms.push(flipperTube);
      this.paws.push(tipCap);
      this._regHit(flipperTube.mesh, 'body');
      this._regHit(tipCap, 'body');
    }

    this.accessoryMount = this.headMount;
    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.tmpVec = new THREE.Vector3();
    this.setSkin('midnight');
  }

  setSkin(skinId) {
    const p = PENGUIN_SKIN_PRESETS[skinId] || PENGUIN_SKIN_PRESETS.midnight;
    this._skinId = PENGUIN_SKIN_PRESETS[skinId] ? skinId : 'midnight';
    const u = this.uniforms;
    u.uSpecies.value = 3;
    u.uFur.value.set(p.fur);
    u.uPoint.value.set(p.hood);
    u.uLight.value.set(p.light);
    u.uPawColor.value.set(p.fur);
    u.uCalico.value = 0.0;
    u.uPoints.value = 0.0;
    u.uMuzzle.value = 0.0;
    u.uBib.value = 1.0;
    u.uTuxedo.value = 0.0;
    u.uStripes.value = 0.0;
    u.uIsDark.value = p.isDark;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = p.isDark > 0.5 ? 0.80 : 0.40;
    u.uPlushGhost.value = 0.0;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    this.footMat.color.set(p.foot);
    this.collarMat.color.set(p.collar);
    this.starMat.color.set(p.star);
    this.starMat.emissive.set(p.star);
  }

  _regHit(mesh, zone) {
    this.hitMeshes.push(mesh);
    this.zoneMap.set(mesh.uuid, zone);
  }

  triggerNod(impulse = 0.25) {
    this.nodSpring.v = clamp(this.nodSpring.v + impulse, -2.5, 2.5);
  }

  triggerSquash(impulse = -0.22) {
    this.squashSpring.v = clamp(this.squashSpring.v + impulse, -1.8, 1.8);
  }

  strikePaw(pawIdx, worldTarget) {
    const sp = this.pawSprings[pawIdx];
    this.pengRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, MOCHI_HEAD_CY + 0.55, 0.2);
    this.pengRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.055, 0.56);
    this.headMount.localToWorld(out);
    return out;
  }

  update(state, dt, now) {
    const {
      mode, level, typingBlend, listenBlend, mousing, mouseTopWorld,
      lookX, lookY, blink, happy, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld,
    } = state;

    const breath = Math.sin(now * 2.4);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 9.0)) * sig : 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.10) + (typingBlend * 0.06) + (mousing ? -0.13 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.06) + (curious * 0.14) + (mousing ? 0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) + sig * Math.sin(sigT * 8.0) * 0.10;
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sigHop * 0.08;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.22);

    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + sigHop * 0.04, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.4 - sig * 0.14,
      lookX * 0.15,
      tilt,
    );
    this.headMount.updateMatrix();

    deformMochiPearBody({
      bodyGeo: this.bodyGeo,
      bodyRest: this.bodyRest,
      bodyNormalRest: this.bodyNormalRest,
      bodyH: MOCHI_BODY_H,
      headCy: MOCHI_HEAD_CY,
      lean,
      squash,
      puff,
      breath,
      typingBlend,
      nod,
      headMatrix: this.headMount.matrix,
      headQuat: this.headMount.quaternion,
      tmpVec: this.tmpVec,
    });

    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || sig > 0.30) && dizzy < 0.2;
    const showArcClosed = (isSleep || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLook.value.set(clamp(lookX, -1, 1), clamp(lookY, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : 0;
    this.uniforms.uCurious.value = curious;
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showArcHappy && !showArcClosed;
      eye.happyArc.visible = showArcHappy;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.38 + happy * 0.42 + sig * 0.32 + listenBlend * 0.16, 0.26, 0.86);
    }

    const mouthOpen = clamp(Math.max(level * 1.15 * listenBlend, state.mouthExtra || 0), 0, 1);
    this.lowerBeak.position.y = -0.058 - mouthOpen * 0.034;

    const dragAmt = dragging ? 1.0 : 0.0;
    for (let i = 0; i < this.feet.length; i++) {
      const f = this.feet[i];
      const swing = Math.sin(now * 9 + i) * 0.08 * dragAmt + clamp(-dragVx * 0.02, -0.18, 0.18) * dragAmt;
      f.mesh.position.set(f.bx + swing, f.by - 0.10 * dragAmt + sigHop * 0.03, f.bz);
      f.mesh.rotation.z = swing * 1.6;
    }

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);

    // Plump teardrop flippers
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const wantTuck = !useMouse && !useKey && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !(listenBlend > 0.35 && i === 1) && sig < 0.05;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, 0.08, this._surfaceZ(s * 0.24, 0.08) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.pengRoot.worldToLocal(sp.target);
      } else if (sig > 0.05) {
        // Joyful penguin wing flap ("拍拍翅")!
        const flap = Math.sin(sigT * 17 + i * 0.25);
        sp.target.set(s * (0.82 + flap * 0.06), 0.92 + flap * 0.30, 0.32);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.84, 1.25 + Math.sin(now * 12) * 0.16, 0.36);
      } else if (dragging) {
        sp.target.set(s * 0.80, 0.82 + Math.sin(now * 14 + i) * 0.12, 0.24);
      } else if (useMouse) {
        this.pengRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.068, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.pengRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.068), tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.pengRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        // Plump short paddle flippers resting softly beside hips
        sp.target.set(s * (0.68 + happy * 0.08), 0.44 + breath * 0.015 + Math.abs(happy * Math.sin(now * 10)) * 0.12, 0.28);
      }

      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.42 + lean * 0.20, 0.92 - squash * 0.06, 0.06);
      const flare = 1 - tuck * 0.72;
      const c1 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.38).add(
        new THREE.Vector3(s * (0.15 + 0.08 * flare), 0.02, 0.12),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.74).add(
        new THREE.Vector3(s * 0.08 * flare, 0.0, 0.06),
      );

      this.arms[i].update(
        (u, out) => {
          const m = 1 - u;
          const m2 = m * m;
          const u2 = u * u;
          out.set(
            m2 * m * shoulder.x + 3 * m2 * u * c1.x + 3 * m * u2 * c2.x + u2 * u * pawLocal.x,
            m2 * m * shoulder.y + 3 * m2 * u * c1.y + 3 * m * u2 * c2.y + u2 * u * pawLocal.y,
            m2 * m * shoulder.z + 3 * m2 * u * c1.z + 3 * m * u2 * c2.z + u2 * u * pawLocal.z,
          );
        },
        // Wide plump flipper cross-section (1.5x thicker than old noodle arms!)
        (u) => 0.055 + 0.115 * Math.pow(Math.sin(clamp(u, 0.02, 0.98) * Math.PI), 0.52) + 0.045 * (1 - u),
      );
      this.paws[i].position.copy(pawLocal);
      this.paws[i].scale.set(0.095, 0.065, 0.115);
      this.paws[i].rotation.y = Math.atan2(pawLocal.x - c2.x, Math.max(0.1, pawLocal.z - c2.z)) * 0.45;
    }
  }
}
