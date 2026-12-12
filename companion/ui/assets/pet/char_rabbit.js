/**
 * LopRabbit3D — KuroCat-style 3D Marshmallow Lop-Eared Bunny:
 * - Seamless one-piece mochi-pear silhouette + 3 lush volumetric plush shells + cheek tufts
 * - Graceful 3D sculpted drooping lop ears framing cheeks with spring bounce physics
 * - Starlight cabochon eyes with winged upper eyeliner + rosy peach blush + dainty bunny nose
 * - Minimalist pastel satin bow collar (no chest daisy) + cotton-puff tail
 * - 4 coats: 'cream' (奶油雪兔), 'cocoa' (焦糖摩卡), 'mist' (星雾灰兔), 'peach' (蜜桃奶兔)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_HEAD_CY,
  MOCHI_PEAR_PTS,
  MOCHI_Z_SCALE,
  PlushFurSystem,
  buildCheekTuftsGeo,
  buildDaintyBow,
  buildEarLathe,
  buildMochiPearBody,
  buildSlimCollar,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushPawGeo,
  deformMochiPearBody,
  makeCurvedFacePatchGeo,
  makeSoftBlushTexture,
} from './pet_plush.js';
import { Spring1D, Spring3D, TaperTube3D, approach, clamp, mix, smoothstep } from './pet_props.js';

export const RABBIT_SKIN_PRESETS = {
  cream: {
    fur: '#F6EFE6',
    light: '#FFFDFB',
    earOuter: '#8B685B',
    earTip: '#63463B',
    earInner: '#F6BDC4',
    paw: '#FFFDFB',
    eyeTop: '#4A2C22',
    eyeBottom: '#BD7A56',
    nose: '#F38FA2',
    mouth: '#6C514A',
    collar: '#F29EB2',
    bow: '#E66785',
    knot: '#F9B8C7',
    plushAmt: 0.74,
  },
  cocoa: {
    fur: '#B68A6C',
    light: '#FFF6EA',
    earOuter: '#73503D',
    earTip: '#4E3325',
    earInner: '#EBB0AE',
    paw: '#FFF6EA',
    eyeTop: '#4A2B16',
    eyeBottom: '#C98544',
    nose: '#EC8A96',
    mouth: '#593D32',
    collar: '#EFE5D5',
    bow: '#E5D3BA',
    knot: '#FFF8EE',
    plushAmt: 0.76,
  },
  mist: {
    fur: '#B9B5C6',
    light: '#FAF8FC',
    earOuter: '#7E798E',
    earTip: '#565066',
    earInner: '#EABBC8',
    paw: '#FAF8FC',
    eyeTop: '#36457A',
    eyeBottom: '#9AC0EC',
    nose: '#EE95AA',
    mouth: '#5E586C',
    collar: '#A394C9',
    bow: '#8977B8',
    knot: '#C5BAE4',
    plushAmt: 0.76,
  },
  peach: {
    fur: '#F5C7BA',
    light: '#FFF8F4',
    earOuter: '#D98E7E',
    earTip: '#B86454',
    earInner: '#FAD0CC',
    paw: '#FFF8F4',
    eyeTop: '#6A2E38',
    eyeBottom: '#E07F86',
    nose: '#E86E84',
    mouth: '#78484D',
    collar: '#69B597',
    bow: '#4FA080',
    knot: '#9AD4BC',
    plushAmt: 0.78,
  },
};

export class LopRabbit3D {
  constructor() {
    this.id = 'rabbit';
    this.root = new THREE.Group();
    this.bunnyRoot = new THREE.Group();
    this.bunnyRoot.scale.setScalar(0.92);
    this.root.add(this.bunnyRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = RABBIT_SKIN_PRESETS.cream;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uPupilCol: { value: new THREE.Color('#19110E') },
      uLashCol: { value: new THREE.Color('#2A1E1B') },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.56, 0.72) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uCatchlightStyle: { value: 3.0 }, // 4-point starlight sparkle
      uLimbalAmt: { value: 0.28 },
      uEyeliner: { value: 1.0 },
    };

    this.shadow = createContactShadow(2.05, 1.66, 0.72);
    this.bunnyRoot.add(this.shadow);

    // 1) Continuous Mochi-Pear silhouette + 3 lush volumetric plush shells
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(MOCHI_PEAR_PTS, MOCHI_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, MOCHI_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.bunnyRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    this.bodyShells = [0.33, 0.67, 1.0].map((frac, idx) => {
      const sh = new THREE.Mesh(this.bodyGeo, this.furSystem.createPlushShellMaterial('CAT_BODY', frac));
      sh.frustumCulled = false;
      sh.renderOrder = 2 + idx;
      this.bunnyRoot.add(sh);
      return sh;
    });

    // 2) Tucked rounded hind paws + fluffy marshmallow cotton tail
    const pawMat = this.furSystem.createMaterial('PAW');
    const hindGeo = createPlushPawGeo();
    this.hindPaws = [];
    for (const s of [-1, 1]) {
      const hp = new THREE.Mesh(hindGeo, pawMat);
      hp.scale.set(0.185, 0.105, 0.175);
      const bx = s * 0.54;
      const by = 0.068;
      const bz = 0.34;
      hp.position.set(bx, by, bz);
      hp.rotation.y = s * 0.24;
      this.bunnyRoot.add(hp);
      this.hindPaws.push({ mesh: hp, bx, by, bz });
      this._regHit(hp, 'body');
    }

    this.tailMesh = new THREE.Mesh(new THREE.SphereGeometry(0.19, 20, 14), pawMat);
    this.tailMesh.scale.set(1.05, 1.0, 0.95);
    this.tailBase = new THREE.Vector3(0.56, 0.28, -0.35);
    this.tailMesh.position.copy(this.tailBase);
    this.bunnyRoot.add(this.tailMesh);
    this._regHit(this.tailMesh, 'tail');

    // 3) Minimalist pastel satin collar + dainty bow
    this.collarY = 1.24;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, MOCHI_Z_SCALE, p0.collar, 0.017);
    this.collarMat = collarMat;
    this.collarGroup.add(band.mesh);

    const { group: bowGroup, wingMat: bowMat, knotMat: bowKnotMat } = buildDaintyBow(p0.bow, p0.knot);
    bowGroup.position.set(0, -0.028, (neckR + 0.044) * MOCHI_Z_SCALE);
    this.bowGroup = bowGroup;
    this.bowMat = bowMat;
    this.bowKnotMat = bowKnotMat;
    this.collarGroup.add(bowGroup);
    this.bunnyRoot.add(this.collarGroup);

    // 4) Head Mount + soft plush cheek tufts
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.bunnyRoot.add(this.headMount);

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(MOCHI_HEAD_CY, 0.98, 0.78),
      this.furSystem.createMaterial('CAT_BODY'),
    );
    this.headMount.add(this.cheekTuftsMesh);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.54, 12, 10), invMat);
    headHit.position.set(0, 0.16, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Sculpted 3D drooping lop ears framing the cheeks + plush ear shells
    this.ears = [];
    const earGeo = buildEarLathe('floppy');
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.425, 0.285, 0.02);
      g.rotation.set(-0.08, s * 0.10, s * 0.19);
      const earMesh = new THREE.Mesh(earGeo, this.furSystem.createMaterial('EAR', s));
      earMesh.scale.set(1.0, 1.04, 0.92);
      g.add(earMesh);
      for (const [idx, frac] of [0.45, 0.95].entries()) {
        const sh = new THREE.Mesh(earGeo, this.furSystem.createPlushShellMaterial('EAR', frac));
        sh.scale.set(1.0, 1.04, 0.92);
        sh.renderOrder = 2 + idx;
        g.add(sh);
      }
      this.headMount.add(g);
      this.ears.push({ group: g, s, spring: new Spring1D(0, 3.2, 0.48) });
      this._regHit(earMesh, 'head');
    }

    // 6) Starlight cabochon eyes + curved eyelids + peach blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2A1E1B' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('248, 138, 160'),
      transparent: true,
      depthWrite: false,
      opacity: 0.62,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.232;
      const ly = 0.092;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.180, 0.168, 0.016, 20, MOCHI_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.88], tilt: -0.04 });
      const eyeMesh = new THREE.Mesh(eyeGeo, eyeMat);
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.125, 0.125, t);
          const y = ly - 0.012 + 0.048 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.125, 0.125, t);
          const y = ly - 0.040 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.095, ly - 0.145, 0.118, 0.056, 0.012, 8, MOCHI_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 7) Cute pink bunny nose + tiny ω mouth + open talk/eat mouth
    const ny = -0.048;
    const noseGeo = new THREE.SphereGeometry(0.030, 14, 10);
    noseGeo.scale(1.18, 0.85, 0.60);
    this.noseMat = new THREE.MeshBasicMaterial({ color: p0.nose });
    this.noseMesh = new THREE.Mesh(noseGeo, this.noseMat);
    this.noseMesh.position.set(0, ny, this._surfaceZ(0, ny) + 0.022);
    this.noseMesh.renderOrder = 12;
    this.headMount.add(this.noseMesh);

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.11, 10, 8), invMat);
    noseHit.position.copy(this.noseMesh.position);
    this.headMount.add(noseHit);
    this._regHit(noseHit, 'nose');

    this.mouthMat = new THREE.MeshBasicMaterial({ color: p0.mouth });
    this.mouthTube = new TaperTube3D(24, 4, this.mouthMat, 12);
    this.mouthTube.update(
      (t, out) => {
        const u = t * 2 - 1;
        const x = u * 0.062;
        const arch = Math.sin(Math.abs(u) * Math.PI);
        const y = ny - 0.038 - 0.020 * arch + 0.008 * u * u;
        out.set(x, y, this._surfaceZ(x, y) + 0.020);
      },
      (t) => 0.0052 + 0.0020 * Math.sin(t * Math.PI),
    );
    this.headMount.add(this.mouthTube.mesh);

    this.openMouthGroup = new THREE.Group();
    const openShape = new THREE.Shape();
    openShape.moveTo(-0.040, 0);
    openShape.bezierCurveTo(-0.045, -0.064, 0.045, -0.064, 0.040, 0);
    openShape.closePath();
    const openCavity = new THREE.Mesh(
      new THREE.ShapeGeometry(openShape, 14),
      new THREE.MeshBasicMaterial({ color: '#632234', side: THREE.DoubleSide }),
    );
    const tongueShape = new THREE.Shape();
    tongueShape.moveTo(-0.026, -0.036);
    tongueShape.quadraticCurveTo(0, -0.020, 0.026, -0.036);
    tongueShape.bezierCurveTo(0.022, -0.058, -0.022, -0.058, -0.026, -0.036);
    const tongue = new THREE.Mesh(
      new THREE.ShapeGeometry(tongueShape, 12),
      new THREE.MeshBasicMaterial({ color: '#FF95AE', side: THREE.DoubleSide }),
    );
    tongue.position.z = 0.004;
    this.openMouthGroup.add(openCavity, tongue);
    this.openMouthGroup.position.set(0, ny - 0.040, this._surfaceZ(0, ny - 0.055) + 0.022);
    this.openMouthGroup.visible = false;
    this.headMount.add(this.openMouthGroup);

    // 8) Seamless arms & paws
    this.arms = [];
    this.paws = [];
    this.pawSprings = [
      new Spring3D(-0.24, 0.16, 0.56, 6.8, 0.64),
      new Spring3D(0.24, 0.16, 0.56, 6.8, 0.64),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(16, 10, this.furSystem.createMaterial('ARM', s), 0);
      const pawBall = new THREE.Mesh(hindGeo, pawMat);
      pawBall.scale.set(0.136, 0.094, 0.132);
      pawBall.renderOrder = 20;
      this.bunnyRoot.add(armTube.mesh, pawBall);
      this.arms.push(armTube);
      this.paws.push(pawBall);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pawBall, 'body');
    }

    this.accessoryMount = this.headMount;
    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.tmpVec = new THREE.Vector3();
    this.setSkin('cream');
  }

  setSkin(skinId) {
    const p = RABBIT_SKIN_PRESETS[skinId] || RABBIT_SKIN_PRESETS.cream;
    this._skinId = RABBIT_SKIN_PRESETS[skinId] ? skinId : 'cream';
    const u = this.uniforms;
    u.uSpecies.value = 2;
    u.uFur.value.set(p.fur);
    u.uLight.value.set(p.light);
    u.uPoint.value.set(p.earTip);
    u.uEarInner.value.set(p.earInner);
    u.uEarOuter.value.set(p.earOuter);
    u.uEarOuterAmt.value = 0.85;
    u.uEarTip.value.set(p.earTip);
    u.uEarTipAmt.value = 0.80;
    u.uPawColor.value.set(p.paw);
    u.uCalico.value = 0.0;
    u.uPoints.value = 0.0;
    u.uMuzzle.value = 1.0;
    u.uBib.value = 1.0;
    u.uTuxedo.value = 0.0;
    u.uStripes.value = 0.0;
    u.uIsDark.value = 0.0;
    u.uInnerAmt.value = 0.78;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = 0.35;
    u.uPlushGhost.value = 0.0;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.collarMat.color.set(p.collar);
    this.bowMat.color.set(p.bow);
    this.bowKnotMat.color.set(p.knot);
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
    this.bunnyRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, MOCHI_HEAD_CY + 0.55, 0.2);
    this.bunnyRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.095, 0.50);
    this.headMount.localToWorld(out);
    return out;
  }

  update(state, dt, now) {
    const {
      mode, level, typingBlend, listenBlend, mousing, mouseTopWorld,
      lookX, lookY, blink, happy, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld,
    } = state;

    const breath = Math.sin(now * 2.2);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 6.5)) * sig : 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.11) + (typingBlend * 0.06) + (mousing ? -0.14 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.07) + (curious * 0.15) + (mousing ? 0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) + sig * Math.sin(sigT * 5.5) * 0.14;
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sigHop * 0.07;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.22);

    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + sigHop * 0.03, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.085 - listenBlend * 0.03 + nod * 0.4,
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

    // Floppy ears swing gently with head tilt, music & signature ear-wiggle
    for (const ear of this.ears) {
      const targetFlap = sig * (0.28 + 0.24 * Math.sin(sigT * 9.5 + (ear.s > 0 ? Math.PI : 0)))
        + listenBlend * (0.08 + level * 0.14)
        + curious * (ear.s > 0 ? 0.14 : 0.04)
        + musicBeat * 0.09
        + clamp(-dragVx * 0.04, -0.2, 0.2) * ear.s;
      const swing = ear.spring.step(targetFlap, dt);
      const sway = Math.sin(now * 1.9 + ear.s * 0.6) * 0.022;
      ear.group.rotation.z = ear.s * (0.19 + swing + sway) - tilt * 0.35;
      ear.group.rotation.x = -0.08 + nod * 0.25 + sig * 0.08;
    }

    // Little nose twitch on signature / curious
    this.noseMesh.position.y = -0.048 + sig * Math.sin(sigT * 18) * 0.008;

    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || sig > 0.35) && dizzy < 0.2;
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
      eye.blush.material.opacity = clamp(0.45 + happy * 0.40 + sig * 0.30 + listenBlend * 0.16, 0.30, 0.88);
    }

    const mouthOpen = clamp(Math.max(level * 1.15 * listenBlend, state.mouthExtra || 0), 0, 1);
    if (mouthOpen > 0.10 && privacy < 0.5) {
      this.openMouthGroup.visible = true;
      const wide = Math.max(0, (state.mouthExtra || 0) - 0.5);
      this.openMouthGroup.scale.set(0.65 + mouthOpen * 0.55 + wide * 0.35, 0.35 + mouthOpen * 0.95 + wide * 0.9, 1);
      this.mouthTube.mesh.visible = false;
    } else {
      this.openMouthGroup.visible = false;
      this.mouthTube.mesh.visible = true;
    }

    const dragAmt = dragging ? 1.0 : 0.0;
    for (let i = 0; i < this.hindPaws.length; i++) {
      const hp = this.hindPaws[i];
      const swing = Math.sin(now * 9 + i) * 0.08 * dragAmt + clamp(-dragVx * 0.02, -0.18, 0.18) * dragAmt;
      hp.mesh.position.set(hp.bx + swing, hp.by - 0.12 * dragAmt, hp.bz);
      hp.mesh.rotation.z = swing * 1.8;
    }

    const tailWag = Math.sin(now * (4.0 + happy * 6.0 + sig * 8.0)) * (0.04 + happy * 0.05 + sig * 0.05);
    this.tailMesh.position.set(this.tailBase.x + tailWag, this.tailBase.y + Math.abs(tailWag) * 0.4, this.tailBase.z);

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;

    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const wantTuck = !useMouse && !useKey && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !(listenBlend > 0.35 && i === 1);
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, 0.08, this._surfaceZ(s * 0.24, 0.08) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.bunnyRoot.worldToLocal(sp.target);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.66, MOCHI_HEAD_CY + 0.08 + Math.sin(now * 12) * 0.12, 0.40);
      } else if (dragging) {
        sp.target.set(s * 0.32 + Math.sin(now * 10 + i) * 0.04, 0.52, 0.58);
      } else if (useMouse) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.085, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.085), tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        sp.target.set(s * 0.33, 0.35 - (isSleep ? 0.055 : 0) + breath * 0.009 + sigHop * 0.06, 0.59);
      }

      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.35 + lean * 0.22, 0.84 - squash * 0.08, 0.12);
      const flare = 1 - tuck * 0.85;
      const c1 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.36).add(
        new THREE.Vector3(s * (0.14 + 0.10 * flare), -0.05, 0.18),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.70).add(
        new THREE.Vector3(s * 0.06 * flare, -0.025, 0.08),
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
        (u) => mix(0.172, 0.088, smoothstep(0.16, 1, u)),
      );
      this.paws[i].position.copy(pawLocal);
      this.paws[i].scale.set(privacy ? 0.165 : 0.136, privacy ? 0.118 : 0.094, 0.132);
      this.paws[i].rotation.y = Math.atan2(pawLocal.x - c2.x, Math.max(0.1, pawLocal.z - c2.z)) * 0.42;
    }
  }
}
