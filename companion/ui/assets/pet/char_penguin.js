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
  addHangingLeg,
  poseFeet,
  buildCloudMane,
  buildGoldBell,
  buildMiniBeret,
  buildMiniCrown,
  buildMochiPearBody,
  buildPearlDrop,
  buildSlimCollar,
  buildStarCharm,
  buildStripedScarf,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushPawGeo,
  createPlushWingGeo,
  deformMochiPearBody,
  makeCurvedFacePatchGeo,
  makeSoftBlushTexture,
  posePlushWing,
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
    eyeTop: '#2B70B6',
    eyeBottom: '#9CEEFF',
    collar: '#D9535F',
    star: '#F7D874',
    isDark: 0.0,
    plushAmt: 0.62,
  },
  ice: {
    fur: '#7398B5',
    hood: '#4F718E',
    light: '#FCFDFD',
    foot: '#F0B678',
    eyeTop: '#347EC4',
    eyeBottom: '#B4F2FF',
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
    eyeTop: '#9C6424',
    eyeBottom: '#FFE28C',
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
    eyeTop: '#5264CE',
    eyeBottom: '#B2CEFF',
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
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 0 },
      uPupilCol: { value: new THREE.Color('#121824') },
      uLashCol: { value: new THREE.Color('#243044') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.44, 0.56) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uCatchlightStyle: { value: 3.0 },
      uLimbalAmt: { value: 0.24 },
      uEyeliner: { value: 0.0 },
    };

    this.shadow = createContactShadow(2.12, 1.72, 0.74);
    this.root.add(this.shadow);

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
      addHangingLeg(this.pengRoot, this.furSystem.createMaterial('PAW'), this.feet[this.feet.length - 1]);
      this._regHit(f, 'body');
    }

    // 3) Collar / striped scarf / cloud mane + charms (aurora star, bell, sapphire pearl)
    this.collarY = 1.23;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, 0.84, p0.collar, 0.018);
    this.collarMat = collarMat;
    this.collarBandMesh = band.mesh;
    this.collarGroup.add(this.collarBandMesh);

    this.scarfGroup = buildStripedScarf(neckR, 0.84, '#D9535F', '#FFF7EC');
    this.scarfGroup.position.y = -0.024;
    this.cloudManeGroup = buildCloudMane(neckR, 0.84);
    this.collarGroup.add(this.scarfGroup, this.cloudManeGroup);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.015, (neckR + 0.044) * 0.84);
    const { group: starGroup, starMat } = buildStarCharm(p0.star, '#C89B32');
    this.starMat = starMat;
    this.starGroup = starGroup;
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.pearlGroup = buildPearlDrop();
    this.pearlGroup.position.set(0, -0.014, 0.036);
    this.pendantPivot.add(this.starGroup, this.bellGroup, this.pearlGroup);
    this.collarGroup.add(this.pendantPivot);
    this.pengRoot.add(this.collarGroup);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    charmHit.position.set(0, -0.04, 0.03);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    // 4) Head Mount + crown beret / royal mini crown (auto-hidden under headphones)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.pengRoot.add(this.headMount);

    this.beretGroup = buildMiniBeret('#C87D74', '#FFF3E4');
    this.beretGroup.position.set(0.06, 0.422, 0.02);
    this.beretGroup.rotation.set(0.06, 0, -0.22);
    this.beretGroup.scale.setScalar(1.24);
    this.beretGroup.visible = false;
    this.headMount.add(this.beretGroup);
    const beretHit = new THREE.Mesh(new THREE.SphereGeometry(0.18, 8, 8), invMat);
    this.beretGroup.add(beretHit);
    this._regHit(beretHit, 'head_prop');

    this.crownGroup = buildMiniCrown();
    this.crownGroup.position.set(0.02, 0.436, 0.02);
    this.crownGroup.rotation.set(0.04, 0, -0.10);
    this.crownGroup.scale.setScalar(1.10);
    this.crownGroup.visible = false;
    this.headMount.add(this.crownGroup);
    const crownHit = new THREE.Mesh(new THREE.SphereGeometry(0.17, 8, 8), invMat);
    this.crownGroup.add(crownHit);
    this._regHit(crownHit, 'head_prop');

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.54, 12, 10), invMat);
    headHit.position.set(0, 0.14, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) MoMeow 5-layer watery starlight eyes + rosy cheek blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#243044' });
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
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.92, 0.92], tilt: -0.04, refined: true });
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
    const upperMat = new THREE.MeshStandardMaterial({
      color: '#F2B878',
      roughness: 0.30,
      metalness: 0.04,
      emissive: new THREE.Color('#9E5418'),
      emissiveIntensity: 0.06,
    });
    const lowerMat = new THREE.MeshStandardMaterial({ color: '#D38B58', roughness: 0.36, metalness: 0.04 });
    this.upperBeak = new THREE.Mesh(billGeo, upperMat);
    this.upperBeak.scale.set(0.094, 0.046, 0.100);
    this.upperBeak.position.set(0, by, bz);
    this.upperBeak.renderOrder = 13;

    const beakGlint = new THREE.Mesh(
      new THREE.CircleGeometry(0.013, 10),
      new THREE.MeshBasicMaterial({ color: '#FFF7E8', transparent: true, opacity: 0.72 }),
    );
    beakGlint.position.set(-0.020, by + 0.022, bz + 0.068);
    beakGlint.rotation.set(-0.42, -0.35, 0.3);
    beakGlint.renderOrder = 14;

    this.lowerBeak = new THREE.Mesh(billGeo, lowerMat);
    this.lowerBeak.scale.set(0.072, 0.030, 0.080);
    this.lowerBeak.position.set(0, by - 0.028, bz - 0.005);
    this.lowerBeak.renderOrder = 12;

    this.headMount.add(this.lowerBeak, this.upperBeak, beakGlint);
    this._regHit(this.upperBeak, 'nose');

    // 7) Sculpted 3D plump plush paddle penguin flippers (never thin noodles!)
    const wingGeo = createPlushWingGeo(0.54, 0.25, 0.15);
    this.wings = [];
    this.pawSprings = [
      new Spring3D(-0.70, 0.36, 0.24, 6.5, 0.68),
      new Spring3D(0.70, 0.36, 0.24, 6.5, 0.68),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    this.mouseShift = 0;
    this.deskShift = 0;
    for (const s of [-1, 1]) {
      const flipperMesh = new THREE.Mesh(wingGeo, this.furSystem.createMaterial('ARM', s));
      this.pengRoot.add(flipperMesh);
      this.wings.push(flipperMesh);
      this._regHit(flipperMesh, 'body');
    }

    this.accessoryMount = this.headMount;
    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.tmpVec = new THREE.Vector3();
    this._headProp = 'none';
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
    u.uEyeTopR.value.set(p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottom);
    this.footMat.color.set(p.foot);
    this.collarMat.color.set(p.collar);
    this.starMat.color.set(p.star);
    this.starMat.emissive.set(p.star);

    const isMid = this._skinId === 'midnight';
    const isIce = this._skinId === 'ice';
    const isPlum = this._skinId === 'plum';
    const isSilver = this._skinId === 'silver';
    this.scarfGroup.visible = isMid;
    this.cloudManeGroup.visible = isIce;
    this.collarBandMesh.visible = !isMid;
    this.starGroup.visible = isMid || isSilver;
    this.starGroup.position.set(0, isMid ? -0.028 : 0, isMid ? 0.052 : 0);
    this.bellGroup.visible = isPlum;
    this.pearlGroup.visible = isIce;
    this._headProp = isPlum ? 'beret' : isSilver ? 'crown' : 'none';
    this.beretGroup.visible = this._headProp === 'beret';
    this.crownGroup.visible = this._headProp === 'crown';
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
      mode, level, typingBlend, listenBlend, listenPause = 0, listenLoud = 0, listenDone = 0, mousing, mouseTopWorld,
      lookX, lookY, blink, happy, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld,
      trick = '', trickTime = -1, trickDur = 0, typingCombo = 0, melt = 0,
      chaseSwat = 0, chasePawTarget = null,
    } = state;

    const breath = Math.sin(now * 2.4);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigHop = sig > 0 ? Math.abs(Math.sin(sigT * 9.0)) * sig : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isWaddle = trick === 'waddle' && tu >= 0;
    const isShiver = trick === 'shiver' && tu >= 0;
    const isDrum = trick === 'belly_drum' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;
    const isSlide = trick === 'belly_slide' && tu >= 0;
    const isSnowCheer = trick === 'snow_cheer' && tu >= 0;
    const slideX = isSlide ? Math.sin(tu * Math.PI * 2) * 0.24 * tenv : 0;
    const scoopPhase = isSnowCheer && tu < 0.36;
    const cheerHop = isSnowCheer && tu >= 0.36 ? Math.sin(clamp((tu - 0.36) / 0.44, 0, 1) * Math.PI) * 0.18 : 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07 + (mousing ? 0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09 + (listenBlend * -0.12 - listenPause * 0.12) + (curious * 0.14) + (mousing ? -0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) + sig * Math.sin(sigT * 8.0) * 0.10
      + (isWaddle ? Math.sin(trickTime * 7.5) * 0.28 * tenv : 0)
      + (isShiver ? Math.sin(trickTime * 42) * 0.045 * tenv : 0)
      + (isDrum ? Math.sin(trickTime * 8.5) * 0.08 * tenv : 0)
      + (isSlide ? Math.cos(tu * Math.PI * 2) * 0.26 * tenv : 0);
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.10 + (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sigHop * 0.08 - listenLoud * 0.06 - listenDone * 0.08
      + (isShiver ? 0.08 * tenv : 0) + (isDrum ? Math.abs(Math.sin(trickTime * 8.5)) * 0.06 * tenv : 0)
      + (scoopPhase ? 0.14 * tenv : -cheerHop * 0.55);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05 + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + sigHop * 0.04 - melt * 0.05, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.4 - sig * 0.14,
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

    const isSleep = mode === 'sleep';
    this.beretGroup.visible = this._headProp === 'beret' && hwMode !== 'media';
    this.crownGroup.visible = this._headProp === 'crown' && hwMode !== 'media';
    if (this.beretGroup.visible) {
      this.beretGroup.rotation.z = -0.22 - tilt * 0.22 + hpS * 0.09;
      this.beretGroup.position.y = 0.422 + Math.abs(hpS) * 0.012;
    }
    if (this.crownGroup.visible) {
      this.crownGroup.rotation.z = -0.10 - tilt * 0.22 + hpS * 0.09;
      this.crownGroup.position.y = 0.436 + Math.abs(hpS) * 0.012;
    }
    const showArcHappy = (happy > 0.45 || sig > 0.30 || isDrum || isWaddle || isSlide || (isSnowCheer && !scoopPhase) || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72 || isShiver) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, listenLoud * 0.65);
    this.uniforms.uLook.value.set(clamp(lookX + b.gaze, -1, 1), clamp(lookY - b.loaf, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : b.doze;
    this.uniforms.uCurious.value = Math.max(curious, listenPause * 0.9, listenLoud * 0.85);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showArcHappy && !showArcClosed;
      eye.happyArc.visible = showArcHappy;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.38 + happy * 0.42 + melt * 0.25 + sig * 0.32 + listenBlend * 0.16 + (isDrum ? 0.25 : 0), 0.26, 0.90);
    }

    const shiverPuff = isShiver && tu > 0.45 ? Math.sin(clamp((tu - 0.45) / 0.45, 0, 1) * Math.PI) * 0.45 : 0;
    const mouthOpen = clamp(Math.max(level * 0.36 * listenBlend, state.mouthExtra || 0, shiverPuff), 0, 1);
    this.lowerBeak.position.y = -0.058 - mouthOpen * 0.034;

    poseFeet(this.feet, state, now, sigHop * 0.03 + (isWaddle ? Math.abs(Math.sin(trickTime * 7.5)) * 0.045 * tenv : 0) + (isSlide ? Math.abs(Math.sin(trickTime * 18)) * 0.06 * tenv : 0));

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    b.poseCollar(this.collarGroup);
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.pengRoot.position.x = this.mouseShift * 0.22 + slideX;
    this.pengRoot.position.y = (isSlide ? 0.04 * tenv : 0) + cheerHop + listenDone * 0.07;
    this.pengRoot.position.z = this.deskShift * 0.15 - (isSlide ? 0.14 * tenv : 0) + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.pengRoot.rotation.x = isSlide ? 0.16 * tenv : 0;
    this.pengRoot.rotation.z = isSlide ? -Math.cos(tu * Math.PI * 2) * 0.10 * tenv : 0;
    this.shadow.position.set(this.pengRoot.position.x, 0.004, this.pengRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, this.pengRoot.position.y) * 0.65, 0.66, 1.12));
    this.pengRoot.updateMatrixWorld(true);

    // Sculpted 3D plump plush paddle flippers
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isWaddle || isShiver || isDrum || isSlide || isSnowCheer || (i === 1 && isWipe);
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !listening && sig < 0.05;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);

      if (privacy > 0.5) {
        sp.target.set(s * 0.23, 0.15, this._surfaceZ(s * 0.23, 0.15) + 0.16);
        this.headMount.localToWorld(sp.target);
        this.pengRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.pengRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.56, 0.90, 0.45), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, MOCHI_HEAD_CY + 0.24, 0.66);
      } else if (isWaddle) {
        const flap = Math.sin(trickTime * 7.5 + i * Math.PI);
        sp.target.set(s * (0.94 + Math.abs(flap) * 0.06), 0.72 + flap * 0.24 * tenv, 0.22);
      } else if (isShiver) {
        sp.target.set(s * 0.24, 0.74 + Math.sin(trickTime * 42 + i) * 0.025 * tenv, 0.66);
      } else if (isDrum) {
        const beat = Math.sin(trickTime * 11 + i * Math.PI);
        sp.target.set(s * (0.36 - Math.max(0, beat) * 0.12 * tenv), 0.60 + Math.max(0, beat) * 0.10 * tenv, 0.66);
      } else if (isSlide) {
        sp.target.set(s * 0.94, 0.68 + Math.sin(trickTime * 12) * 0.08 * tenv, 0.02);
      } else if (isSnowCheer) {
        if (scoopPhase) {
          sp.target.set(s * 0.36, 0.66, 0.64);
        } else {
          sp.target.set(s * 0.84, 1.28 + Math.sin(trickTime * 16) * 0.08 * tenv, 0.28);
        }
      } else if (sig > 0.05) {
        // Joyful penguin wing flap ("拍拍翅")!
        const flap = Math.sin(sigT * 17 + i * 0.25);
        sp.target.set(s * (0.86 + flap * 0.06), 0.84 + flap * 0.30, 0.26);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.84, 1.18 + Math.sin(now * 12) * 0.16, 0.32);
      } else if (dragging) {
        sp.target.set(s * 0.7 + state.swing * 0.42, 0.22 + Math.sin(now * 3 + i) * 0.016, 0.24);
      } else if (useMouse) {
        this.pengRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.06, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.pengRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.06), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.64, 0.32, 0.34);
      } else if (listening && i === 1) {
        if (listenDone > 0.25) sp.target.set(0.84, 1.06, 0.30);
        else sp.target.set(0.78, 1.18 + level * 0.08 + listenLoud * 0.05, 0.42);
      } else if (listening && i === 0) {
        if (listenDone > 0.25) sp.target.set(-0.84, 1.06, 0.30);
        else sp.target.set(-0.36, 0.62 + level * 0.05, 0.58);
      } else {
        // Plump short chibi paddle flippers resting cozily beside hips
        sp.target.set(s * (0.70 + happy * 0.06), 0.36 + breath * 0.015 + Math.abs(happy * Math.sin(now * 10)) * 0.10, 0.24);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const priv = privacy > 0.5 ? 1 : 0;
      const frontReach = smoothstep(0.32, 0.58, pawLocal.z) * (1 - smoothstep(0.38, 0.74, Math.abs(pawLocal.x)));
      const highReach = smoothstep(1.05, 1.55, pawLocal.y);
      const lowReach = 1 - smoothstep(0.20, 0.55, pawLocal.y);
      const shoulder = new THREE.Vector3(
        s * (0.50 + 0.07 * frontReach) + lean * 0.18,
        0.76 - squash * 0.06 + (highReach * 0.36 - lowReach * 0.05) * frontReach,
        0.14 + 0.34 * frontReach + (useMouse ? 0.14 : 0),
      );
      shoulder.x += state.lift * (s * 0.08 + state.swing * 0.12);
      shoulder.y -= state.lift * 0.07 + b.drop * 0.65;
      posePlushWing(this.wings[i], shoulder, pawLocal, 0.54, 0.84, 1.38, s * (priv ? 0.22 : 0.30));
    }
  }
}
