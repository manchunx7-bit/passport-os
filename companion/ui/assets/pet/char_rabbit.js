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
  addHangingLeg,
  poseFeet,
  buildCheekTuftsGeo,
  buildDaisyFlower,
  buildEarLathe,
  buildMiniPeach,
  buildMiniStrawberry,
  buildMochiPearBody,
  buildRefinedBow,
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

export const RABBIT_SKIN_PRESETS = {
  cream: {
    fur: '#F6EFE6',
    light: '#FFFDFB',
    earOuter: '#8B685B',
    earTip: '#63463B',
    earInner: '#F6BDC4',
    paw: '#FFFDFB',
    eyeTop: '#6A2E1A',
    eyeBottom: '#EFA468',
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
    eyeTop: '#8A4C1E',
    eyeBottom: '#FFCE7A',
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
    eyeTop: '#4662B8',
    eyeBottom: '#B8DCFF',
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
    eyeTop: '#9E3E56',
    eyeBottom: '#FFA8BC',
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
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 1.0 },
      uPupilCol: { value: new THREE.Color('#201312') },
      uLashCol: { value: new THREE.Color('#48302E') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.46, 0.58) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uCatchlightStyle: { value: 3.0 }, // 4-point starlight sparkle
      uLimbalAmt: { value: 0.26 },
      uEyeliner: { value: 0.0 },
    };

    this.shadow = createContactShadow(2.05, 1.66, 0.72);
    this.root.add(this.shadow);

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
      addHangingLeg(this.bunnyRoot, this.furSystem.createMaterial('PAW'), this.hindPaws[this.hindPaws.length - 1]);
      this._regHit(hp, 'body');
    }

    this.tailMesh = new THREE.Mesh(new THREE.SphereGeometry(0.19, 20, 14), pawMat);
    this.tailMesh.scale.set(1.05, 1.0, 0.95);
    this.tailBase = new THREE.Vector3(0.56, 0.28, -0.35);
    this.tailMesh.position.copy(this.tailBase);
    this.bunnyRoot.add(this.tailMesh);
    this._regHit(this.tailMesh, 'tail');

    // 3) Minimalist pastel satin collar + double-tail refined bow + mist star charm
    this.collarY = 1.24;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, MOCHI_Z_SCALE, p0.collar, 0.017);
    this.collarMat = collarMat;
    this.collarGroup.add(band.mesh);

    const { group: bowGroup, wingMat: bowMat, knotMat: bowKnotMat } = buildRefinedBow(p0.bow, p0.knot);
    bowGroup.position.set(0, -0.028, (neckR + 0.044) * MOCHI_Z_SCALE);
    this.bowGroup = bowGroup;
    this.bowMat = bowMat;
    this.bowKnotMat = bowKnotMat;

    const { group: starGroup } = buildStarCharm('#FCE288', '#C89B32');
    starGroup.position.set(0, -0.022, 0.028);
    this.starGroup = starGroup;
    bowGroup.add(starGroup);

    this.collarGroup.add(bowGroup);
    this.bunnyRoot.add(this.collarGroup);

    // 4) Head Mount + soft plush cheek tufts + crown fruit props (auto-hidden under headphones)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.bunnyRoot.add(this.headMount);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const bowHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.bowGroup.add(bowHit);
    this._regHit(bowHit, 'charm');

    this.strawberryGroup = buildMiniStrawberry();
    this.strawberryGroup.position.set(0, 0.470, 0.03);
    this.strawberryGroup.visible = false;
    this.headMount.add(this.strawberryGroup);
    const strawHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.strawberryGroup.add(strawHit);
    this._regHit(strawHit, 'head_prop');

    this.peachGroup = buildMiniPeach();
    this.peachGroup.position.set(0, 0.470, 0.03);
    this.peachGroup.visible = false;
    this.headMount.add(this.peachGroup);
    const peachHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.peachGroup.add(peachHit);
    this._regHit(peachHit, 'head_prop');

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(MOCHI_HEAD_CY, 0.98, 0.78),
      this.furSystem.createMaterial('CAT_BODY'),
    );
    this.headMount.add(this.cheekTuftsMesh);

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
      this.headMount.add(g);
      this.ears.push({ group: g, s, spring: new Spring1D(0, 3.2, 0.48) });
      this._regHit(earMesh, 'head');
    }
    this.daisyGroup = buildDaisyFlower('#FFF8E6', '#F4B844');
    this.daisyGroup.position.set(0.065, 0.075, 0.155);
    this.daisyGroup.rotation.set(0.06, 0.24, -0.18);
    this.daisyGroup.scale.setScalar(0.95);
    this.ears[1].group.add(this.daisyGroup);

    const daisyHit = new THREE.Mesh(new THREE.SphereGeometry(0.14, 8, 8), invMat);
    this.daisyGroup.add(daisyHit);
    this._regHit(daisyHit, 'head_prop');

    // 6) MoMeow 5-layer watery starlight eyes + curved eyelids + peach blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#3E2A26' });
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
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.88], tilt: -0.04, refined: true });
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
    this.noseMat = new THREE.MeshStandardMaterial({ color: p0.nose, roughness: 0.34, metalness: 0.02 });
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
    this.startledMouth = new THREE.Mesh(new THREE.SphereGeometry(0.032, 16, 10), this.mouthMat);
    this.startledMouth.position.copy(this.openMouthGroup.position);
    this.startledMouth.position.y -= 0.025;
    this.startledMouth.scale.set(0.84, 1.08, 0.52);
    this.headMount.add(this.startledMouth);

    // 8) Seamless arms & paws
    this.arms = [];
    this.paws = [];
    this.pawSprings = [
      new Spring3D(-0.24, 0.16, 0.56, 6.8, 0.64),
      new Spring3D(0.24, 0.16, 0.56, 6.8, 0.64),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    this.mouseShift = 0;
    this.deskShift = 0;
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(22, 20, this.furSystem.createMaterial('ARM', s), 0);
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
    this.pendantSwing = new Spring1D(0, 4.2, 0.30);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.tmpVec = new THREE.Vector3();
    this._headProp = 'strawberry';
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
    u.uEyeTopR.value.set(p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottom);
    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.collarMat.color.set(p.collar);
    this.bowMat.color.set(p.bow);
    this.bowKnotMat.color.set(p.knot);

    this._headProp = this._skinId === 'cream' ? 'strawberry' : this._skinId === 'peach' ? 'peach' : 'none';
    this.strawberryGroup.visible = this._headProp === 'strawberry';
    this.peachGroup.visible = this._headProp === 'peach';
    this.daisyGroup.visible = this._skinId === 'cocoa';
    this.starGroup.visible = this._skinId === 'mist';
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

  pokeHeadProp() {
    this.headPropSpring.v = clamp(this.headPropSpring.v + (Math.random() > 0.5 ? 7.2 : -7.2), -9, 9);
    this.triggerNod(0.22);
  }

  pokeCharm() {
    this.pendantSwing.v = clamp(this.pendantSwing.v + (Math.random() > 0.5 ? 5.6 : -5.6), -7, 7);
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
      mode, level, typingBlend, listenBlend, listenPause = 0, listenLoud = 0, listenDone = 0, mousing, mouseTopWorld,
      lookX, lookY, blink, happy, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld,
      trick = '', trickTime = -1, trickDur = 0, typingCombo = 0, melt = 0,
      chaseSwat = 0, chasePawTarget = null,
    } = state;

    const breath = Math.sin(now * 2.2);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 6.5)) * sig : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isPeekaboo = trick === 'peekaboo' && tu >= 0;
    const peekClose = isPeekaboo ? smoothstep(0, 0.16, tu) * (1 - smoothstep(0.46, 0.58, tu)) : 0;
    const peekOpen = isPeekaboo && tu >= 0.48 ? smoothstep(0.48, 0.62, tu) * (1 - smoothstep(0.86, 1.0, tu)) : 0;
    const isEarGroom = trick === 'ear_groom' && tu >= 0;
    const isBinky = trick === 'binky' && tu >= 0;
    const binkyHop = isBinky ? Math.abs(Math.sin(tu * Math.PI * 2)) * tenv : 0;
    const isHeli = trick === 'ear_heli' && tu >= 0;
    const heliLift = isHeli ? Math.sin(tu * Math.PI) * 0.26 : 0;
    const isThump = trick === 'shy_thump' && tu >= 0;
    const thumpBeat = isThump && tu >= 0.36 && tu <= 0.76 ? Math.abs(Math.sin(((tu - 0.36) / 0.40) * Math.PI * 2)) : 0;
    const thumpHop = thumpBeat * 0.055;
    const thumpPout = isThump ? tenv : 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07 + (mousing ? 0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09 + (listenBlend * -0.10 - listenPause * 0.12) + (curious * 0.15) + (mousing ? -0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) + sig * Math.sin(sigT * 5.5) * 0.14
      + (isEarGroom ? 0.22 * tenv : 0)
      + (isHeli ? Math.sin(trickTime * 6) * 0.06 * tenv : 0)
      + (isThump ? -0.10 * thumpPout : 0);
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.10 + (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sigHop * 0.07 - binkyHop * 0.12 - heliLift * 0.22 + thumpBeat * 0.14 - listenLoud * 0.06 - listenDone * 0.09;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05 + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    this.bunnyRoot.position.y = binkyHop * 0.28 + heliLift + thumpHop + listenDone * 0.10;
    this.bunnyRoot.rotation.y = isBinky ? Math.sin(tu * Math.PI * 4) * 0.22 * tenv : (isThump ? -0.22 * thumpPout : 0);

    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + sigHop * 0.03 - melt * 0.05, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.085 - listenBlend * 0.03 + nod * 0.4,
      lookX * 0.15,
      tilt,
    );
    const b = state.behavior;
    b.poseHead(this.headMount);
    this.headMount.updateMatrix();

    deformMochiPearBody({
      lift: state.lift,
      crouch: b.drop,
      swing: state.swing,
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

    // Floppy ears swing gently with head tilt, music, peekaboo, ear_groom & binky
    for (const ear of this.ears) {
      const targetFlap = state.stroke * (0.18 + Math.sin(now * 6 + ear.s) * 0.1) + sig * (0.28 + 0.24 * Math.sin(sigT * 9.5 + (ear.s > 0 ? Math.PI : 0)))
        + listenBlend * (0.36 + level * 0.28) + listenLoud * 0.24 + (ear.s > 0 ? listenPause * 0.22 : 0)
        + curious * (ear.s > 0 ? 0.14 : 0.04)
        + musicBeat * 0.09
        + binkyHop * 0.52
        + clamp(-dragVx * 0.04, -0.2, 0.2) * ear.s;
      const swing = ear.spring.step(targetFlap, dt);
      const sway = Math.sin(now * 1.9 + ear.s * 0.6) * 0.022;
      const fold = b.flinch * 0.42 + b.loaf * 0.12;
      const baseZ = ear.s * (0.19 + swing + sway - fold + (ear.s > 0 ? b.request * 0.48 : 0)) - tilt * 0.35;
      const groomMix = isEarGroom && ear.s > 0 ? tenv : 0;
      let earZ = mix(baseZ, -ear.s * 0.16, Math.max(peekClose, groomMix));
      earZ = mix(earZ, ear.s * 0.62, peekOpen);
      if (isHeli) {
        earZ = mix(earZ, ear.s * (1.26 + Math.sin(trickTime * 26) * 0.24), tenv);
      }
      ear.group.rotation.z = earZ;
      ear.group.rotation.y = mix(ear.s * 0.10, ear.s * 0.56, Math.max(peekClose, groomMix * 0.5))
        + (isHeli ? Math.sin(trickTime * 26 + ear.s) * 0.32 * tenv : 0);
      ear.group.position.x = ear.s * (0.425 - peekClose * 0.085 - groomMix * 0.075);
      ear.group.position.z = 0.02 + fold * 0.82 + peekClose * 0.33 + groomMix * 0.30;
      ear.group.rotation.x = -0.08 + nod * 0.25 + sig * 0.08 - peekClose * 0.12 - groomMix * 0.10;
    }

    // Little nose twitch on signature / curious / listening
    this.noseMesh.position.y = -0.048 + sig * Math.sin(sigT * 18) * 0.008 + listenBlend * level * Math.sin(now * 16) * 0.006;

    const isSleep = mode === 'sleep';
    this.strawberryGroup.visible = this._headProp === 'strawberry' && hwMode !== 'media';
    this.peachGroup.visible = this._headProp === 'peach' && hwMode !== 'media';
    if (this.strawberryGroup.visible) {
      this.strawberryGroup.rotation.z = -tilt * 0.20 + hpS * 0.09;
      this.strawberryGroup.position.y = 0.470 + Math.abs(hpS) * 0.012;
    }
    if (this.peachGroup.visible) {
      this.peachGroup.rotation.z = -tilt * 0.20 + hpS * 0.09;
      this.peachGroup.position.y = 0.470 + Math.abs(hpS) * 0.012;
    }
    if (this.daisyGroup.visible) {
      this.daisyGroup.rotation.z = -0.18 + hpS * 0.08;
    }
    const showArcHappy = (happy > 0.45 || sig > 0.35 || peekOpen > 0.45 || isEarGroom || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, peekOpen * 0.7, isHeli ? 0.5 * tenv : 0, listenLoud * 0.65);
    this.uniforms.uLook.value.set(clamp(lookX + b.gaze, -1, 1), clamp(lookY - b.loaf, -1, 1));
    this.uniforms.uAngry.value = Math.max(angry, 0.75 * thumpPout);
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : b.doze;
    this.uniforms.uCurious.value = Math.max(curious, peekOpen, isBinky ? tenv : 0, isHeli ? 1.0 : 0, listenPause * 0.9, listenLoud * 0.85);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showArcHappy && !showArcClosed;
      eye.happyArc.visible = showArcHappy;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.45 + happy * 0.40 + melt * 0.25 + sig * 0.30 + listenBlend * 0.16 + (peekOpen + isEarGroom) * 0.28 + thumpPout * 0.22, 0.30, 0.90);
    }

    const mouthOpen = clamp(Math.max(level * 0.36 * listenBlend, state.mouthExtra || 0), 0, 1);
    this.startledMouth.visible = state.lift > 0.35 && privacy < 0.5;
    if (this.startledMouth.visible) {
      this.openMouthGroup.visible = false;
      this.mouthTube.mesh.visible = false;
    } else if (mouthOpen > 0.10 && privacy < 0.5) {
      this.openMouthGroup.visible = true;
      const wide = Math.max(0, (state.mouthExtra || 0) - 0.5);
      this.openMouthGroup.scale.set(0.65 + mouthOpen * 0.55 + wide * 0.35, 0.35 + mouthOpen * 0.95 + wide * 0.9, 1);
      this.mouthTube.mesh.visible = false;
    } else {
      this.openMouthGroup.visible = false;
      this.mouthTube.mesh.visible = true;
    }

    poseFeet(this.hindPaws, state, now, thumpBeat * 0.085);

    const tailWag = Math.sin(now * (4.0 + happy * 6.0 + sig * 8.0)) * (0.04 + happy * 0.05 + sig * 0.05);
    this.tailMesh.position.set(this.tailBase.x + tailWag, this.tailBase.y + Math.abs(tailWag) * 0.4, this.tailBase.z);

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    b.poseCollar(this.collarGroup);
    this.bowGroup.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.05 + musicBeat * 0.12, -0.45, 0.45), dt) * 0.65;

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.bunnyRoot.position.x = this.mouseShift * 0.20;
    this.bunnyRoot.position.z = this.deskShift * 0.12 + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.shadow.position.set(this.bunnyRoot.position.x, 0.004, this.bunnyRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, this.bunnyRoot.position.y) * 0.65, 0.66, 1.12));
    this.bunnyRoot.updateMatrixWorld(true);

    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isEarGroom || isBinky || isHeli || isThump || (i === 1 && isWipe);
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, 0.08, this._surfaceZ(s * 0.24, 0.08) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.bunnyRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.42, 0.90, 0.52), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, MOCHI_HEAD_CY + 0.24, 0.64);
      } else if (isEarGroom) {
        if (i === 0) {
          sp.target.set(-0.22, 0.72, 0.58);
        } else {
          const stroke = Math.sin(trickTime * 9) * 0.04 * tenv;
          sp.target.set(0.34, MOCHI_HEAD_CY - 0.16 + stroke, 0.62);
        }
      } else if (isBinky) {
        sp.target.set(s * (0.48 + binkyHop * 0.14), 0.58 + binkyHop * 0.28, 0.46);
      } else if (isHeli) {
        sp.target.set(s * 0.34, 0.72 + Math.sin(trickTime * 10 + i) * 0.04 * tenv, 0.56);
      } else if (isThump) {
        sp.target.set(s * 0.22, 0.64, 0.58);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.66, MOCHI_HEAD_CY + 0.08 + Math.sin(now * 12) * 0.12, 0.40);
      } else if (dragging) {
        sp.target.set(s * 0.64 + state.swing * 0.48, 0.04 + Math.sin(now * 3 + i) * 0.016, 0.32);
      } else if (useMouse) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.085, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.bunnyRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.085), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.34, 0.28, 0.62);
      } else if (listening) {
        if (listenDone > 0.25) sp.target.set(s * 0.46, 0.88, 0.48);
        else sp.target.set(s * 0.34, 0.78 + level * 0.05 + listenLoud * 0.08, 0.58);
      } else {
        sp.target.set(s * 0.33, 0.35 - (isSleep ? 0.055 : 0) + breath * 0.009 + sigHop * 0.06, 0.59);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.36 + lean * 0.18, 0.66 - squash * 0.06, 0.22);
      shoulder.x += state.lift * (s * 0.09 + state.swing * 0.14);
      shoulder.y -= state.lift * 0.08 + b.drop * 0.62;
      const flare = (1 - tuck * 0.85) * (1 - state.lift);
      const c1 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.40).add(
        new THREE.Vector3(s * (0.06 + 0.03 * flare), 0.02 * (1 - state.lift), 0.08),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.74).add(
        new THREE.Vector3(s * 0.025, -0.01, 0.04),
      );
      const armLen = shoulder.distanceTo(pawLocal);
      const lenSlim = clamp(0.60 / Math.max(0.46, armLen), 0.88, 1.0);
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
        (u) => mix(0.140, 0.110, smoothstep(0.10, 0.92, u)) * lenSlim,
      );
      this.paws[i].position.copy(pawLocal);
      const depthComp = clamp(1.0 - Math.max(0, pawLocal.z - 0.58) * 0.16, 0.88, 1.0);
      this.paws[i].scale.set((privacy ? 0.165 : 0.132) * depthComp, (privacy ? 0.118 : 0.094) * depthComp, 0.128 * depthComp);
      this.paws[i].rotation.y = Math.atan2(pawLocal.x - c2.x, Math.max(0.1, pawLocal.z - c2.z)) * 0.42;
    }
  }
}
