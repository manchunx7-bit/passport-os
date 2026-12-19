/**
 * CallDuck3D — MoMeow-craft Chibi Call Duck ("啵啵"):
 * - Smooth pillowy snowman/baby-duckling silhouette (round dome head, tucked neck r=0.56, plump pear belly)
 * - Innocent round glossy bead-gem eyes + generous peach-pink oval blush + bright sunny smiling duck bill
 * - Matching 2-strand downy crown tuft + visible plump teardrop wings + cozy non-clipping neckwear
 * - 4 skins: 'snow' (奶油雪鸭), 'butter' (芝士小黄), 'peach' (蜜桃奶鸭), 'mallard' (薄荷绿头)
 * - 3 tricks: 'wag_butt' (扭扭小屁股), 'flap_hop' (扑腾起飞), 'quack_sing' (嘎嘎合唱)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  PlushFurSystem,
  addHangingLeg,
  buildCloudMane,
  buildDaintyBow,
  buildDaisyFlower,
  buildGoldBell,
  buildLotusLeafHat,
  buildMiniPeach,
  buildMochiPearBody,
  buildPearlDrop,
  buildSailorCap,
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
  poseFeet,
  posePlushWing,
} from './pet_plush.js';
import { Spring1D, Spring3D, TaperTube3D, approach, clamp, mix, smoothstep } from './pet_props.js';

const DUCK_BODY_H = 1.95;
const DUCK_HEAD_CY = 1.48;
const DUCK_Z_SCALE = 0.87;
const DUCK_NECK_Y = 1.12;

const DUCK_PEAR_PTS = [
  [0.0, 0.0],
  [0.50, 0.01],
  [0.68, 0.09],
  [0.80, 0.26],
  [0.83, 0.48],
  [0.77, 0.72],
  [0.66, 0.94],
  [0.56, 1.12],
  [0.64, 1.30],
  [0.68, 1.46],
  [0.62, 1.63],
  [0.48, 1.78],
  [0.28, 1.89],
  [0.0, DUCK_BODY_H],
];

export const DUCK_SKIN_PRESETS = {
  snow: {
    fur: '#FFFDF7',
    point: '#D5E6F0',
    light: '#FFFFFF',
    bill: '#FFA838',
    billLower: '#F49234',
    billEmissive: '#FF8A20',
    nostril: '#DD7424',
    foot: '#FF9838',
    tuft: '#FFFDF7',
    eyeTop: '#243456',
    eyeBottom: '#8ED8FF',
    collar: '#E56270',
    isDark: 0.0,
    pointsAmt: 0.0,
    plushAmt: 0.60,
    headProp: 'lotus',
    neckStyle: 'bow',
    charm: 'pearl',
    brow: '#C8B0A0',
  },
  butter: {
    fur: '#FFE98A',
    point: '#E5C356',
    light: '#FFF9D8',
    bill: '#FFA232',
    billLower: '#F28B2C',
    billEmissive: '#FF821C',
    nostril: '#DA6D1E',
    foot: '#FF8E34',
    tuft: '#FFE98A',
    eyeTop: '#3B2412',
    eyeBottom: '#FFD672',
    collar: '#5B8FD9',
    isDark: 0.0,
    pointsAmt: 0.0,
    plushAmt: 0.62,
    headProp: 'sailor',
    neckStyle: 'scarf',
    charm: 'bell',
    brow: '#A6783C',
  },
  peach: {
    fur: '#FFE5EB',
    point: '#EBA5B6',
    light: '#FFF8FA',
    bill: '#FF9E7A',
    billLower: '#F08362',
    billEmissive: '#FF7D58',
    nostril: '#D86B4E',
    foot: '#FF9A78',
    tuft: '#FFE5EB',
    eyeTop: '#4E2334',
    eyeBottom: '#FFB8CE',
    collar: '#F07590',
    isDark: 0.0,
    pointsAmt: 0.0,
    plushAmt: 0.64,
    headProp: 'peach',
    neckStyle: 'cloud',
    charm: 'pearl',
    brow: '#C88D9B',
  },
  mallard: {
    fur: '#FBF8F0',
    point: '#529D8C',
    light: '#FFFFFF',
    bill: '#F7BE4B',
    billLower: '#E3A434',
    billEmissive: '#E59A22',
    nostril: '#BE8424',
    foot: '#F09D46',
    tuft: '#529D8C',
    eyeTop: '#1E3D36',
    eyeBottom: '#8CECD0',
    collar: '#DF5D55',
    isDark: 0.0,
    pointsAmt: 0.94,
    plushAmt: 0.58,
    headProp: 'daisy',
    neckStyle: 'bow',
    charm: 'star',
    brow: '#DFF5ED',
  },
};

export class CallDuck3D {
  constructor() {
    this.id = 'duck';
    this.root = new THREE.Group();
    this.duckRoot = new THREE.Group();
    this.duckRoot.scale.setScalar(0.92);
    this.root.add(this.duckRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = DUCK_SKIN_PRESETS.snow;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 0 },
      uPupilCol: { value: new THREE.Color('#131822') },
      uLashCol: { value: new THREE.Color('#282E3A') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.50, 0.56) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.06 },
      uCatchlightStyle: { value: 3.0 },
      uLimbalAmt: { value: 0.15 },
      uEyeliner: { value: 0.0 },
    };

    this.shadow = createContactShadow(2.14, 1.74, 0.70);
    this.root.add(this.shadow);

    // 1) Smooth pillowy snowman / baby-duckling body
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(DUCK_PEAR_PTS, DUCK_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, DUCK_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.duckRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const bellyHit = new THREE.Mesh(new THREE.SphereGeometry(0.45, 10, 8), invMat);
    bellyHit.position.set(0, 0.54, 0.44);
    this.duckRoot.add(bellyHit);
    this._regHit(bellyHit, 'belly');

    // 2) Plump sunny-orange webbed duck feet
    this.footMat = new THREE.MeshStandardMaterial({ color: p0.foot, roughness: 0.46 });
    const footGeo = createPlushPawGeo();
    this.feet = [];
    for (const s of [-1, 1]) {
      const f = new THREE.Mesh(footGeo, this.footMat);
      f.scale.set(0.220, 0.086, 0.240);
      const bx = s * 0.43;
      const by = 0.060;
      const bz = 0.42;
      f.position.set(bx, by, bz);
      f.rotation.y = s * 0.34;
      this.duckRoot.add(f);
      this.feet.push({ mesh: f, bx, by, bz });
      addHangingLeg(this.duckRoot, this.furSystem.createMaterial('PAW'), this.feet[this.feet.length - 1]);
      this._regHit(f, 'body');
    }

    // 3) Visible side-peeking upturned fluffy 2-feather duck tail tuft
    this.tailPivot = new THREE.Group();
    this.tailPivot.position.set(0.58, 0.34, -0.22);
    this.tailPivot.rotation.set(-0.22, -0.45, -0.68);
    this.tailMat = this.furSystem.createMaterial('PAW');
    const tailFeatherA = new THREE.Mesh(new THREE.SphereGeometry(0.16, 14, 12), this.tailMat);
    tailFeatherA.scale.set(0.88, 1.35, 0.72);
    tailFeatherA.position.set(0.06, 0.14, 0);
    const tailFeatherB = new THREE.Mesh(new THREE.SphereGeometry(0.125, 12, 10), this.tailMat);
    tailFeatherB.scale.set(0.82, 1.25, 0.68);
    tailFeatherB.position.set(0.15, 0.08, -0.04);
    tailFeatherB.rotation.z = -0.38;
    this.tailPivot.add(tailFeatherA, tailFeatherB);
    const tailHit = new THREE.Mesh(new THREE.SphereGeometry(0.24, 8, 8), invMat);
    tailHit.position.set(0.10, 0.14, 0);
    this.tailPivot.add(tailHit);
    this.duckRoot.add(this.tailPivot);
    this._regHit(tailHit, 'tail');

    // 4) Cozy tucked neckwear at DUCK_NECK_Y = 1.12 (no chest clipping!)
    this.collarY = DUCK_NECK_Y;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;

    const { band, mat: collarMat } = buildSlimCollar(neckR, DUCK_Z_SCALE, p0.collar, 0.022);
    this.collarMat = collarMat;
    this.collarBandMesh = band.mesh;
    this.collarGroup.add(this.collarBandMesh);

    const { group: bowGroup } = buildDaintyBow('#E56270', '#FFA8B6');
    this.bowGroup = bowGroup;
    this.bowGroup.position.set(0, -0.015, (neckR + 0.044) * DUCK_Z_SCALE);
    this.bowGroup.scale.setScalar(1.06);
    this.collarGroup.add(this.bowGroup);

    this.scarfGroup = buildStripedScarf(neckR, DUCK_Z_SCALE, '#5B8FD9', '#FFFDF8');
    this.scarfGroup.position.y = -0.018;
    this.collarGroup.add(this.scarfGroup);

    this.cloudManeGroup = buildCloudMane(neckR, DUCK_Z_SCALE);
    this.cloudManeGroup.position.y = 0.022;
    this.collarGroup.add(this.cloudManeGroup);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.022, (neckR + 0.052) * DUCK_Z_SCALE);
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.pearlGroup = buildPearlDrop();
    this.pearlGroup.position.set(0, -0.014, 0.032);
    const { group: starGroup, starMat } = buildStarCharm('#FFE078', '#C6952E');
    starGroup.position.set(0, -0.045, 0.022);
    this.starGroup = starGroup;
    this.starMat = starMat;
    this.pendantPivot.add(this.bellGroup, this.pearlGroup, this.starGroup);
    this.collarGroup.add(this.pendantPivot);
    this.duckRoot.add(this.collarGroup);

    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    charmHit.position.set(0, -0.04, 0.03);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    // 5) Head Mount + matching 2-strand downy crown tuft + skin hats (auto-hidden under headphones)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, DUCK_HEAD_CY, 0);
    this.duckRoot.add(this.headMount);

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.04, 0.02);
    this.accessoryMount.scale.set(1.10, 1.04, 1.10);
    this.headMount.add(this.accessoryMount);

    // Cute 2-strand downy duckling crown tuft colored to match head plumage
    this.ahogeMat = new THREE.MeshStandardMaterial({ color: p0.tuft, roughness: 0.85 });
    const ahogeA = new TaperTube3D(10, 7, this.ahogeMat, 4);
    ahogeA.update(
      (t, out) => out.set(-0.02 + Math.sin(t * Math.PI * 0.9) * 0.065, 0.425 + Math.sin(t * Math.PI * 0.72) * 0.13, -t * 0.03),
      (t) => mix(0.032, 0.009, t),
    );
    const ahogeB = new TaperTube3D(9, 7, this.ahogeMat, 4);
    ahogeB.update(
      (t, out) => out.set(-0.045 - Math.sin(t * Math.PI * 0.8) * 0.048, 0.420 + Math.sin(t * Math.PI * 0.68) * 0.095, -t * 0.02),
      (t) => mix(0.024, 0.008, t),
    );
    this.headMount.add(ahogeA.mesh, ahogeB.mesh);

    this.lotusGroup = buildLotusLeafHat();
    this.lotusGroup.position.set(0.01, 0.455, 0.04);
    this.lotusGroup.rotation.set(0.14, 0.25, -0.14);
    this.lotusGroup.scale.setScalar(1.08);
    this.headMount.add(this.lotusGroup);
    const lotusHit = new THREE.Mesh(new THREE.SphereGeometry(0.24, 8, 8), invMat);
    lotusHit.position.set(0, 0.05, 0);
    this.lotusGroup.add(lotusHit);
    this._regHit(lotusHit, 'head_prop');

    this.sailorGroup = buildSailorCap();
    this.sailorGroup.position.set(0.03, 0.435, 0.02);
    this.sailorGroup.rotation.set(0.08, 0.08, -0.16);
    this.sailorGroup.scale.setScalar(1.06);
    this.sailorGroup.visible = false;
    this.headMount.add(this.sailorGroup);
    const sailorHit = new THREE.Mesh(new THREE.SphereGeometry(0.22, 8, 8), invMat);
    sailorHit.position.set(0, 0.08, 0);
    this.sailorGroup.add(sailorHit);
    this._regHit(sailorHit, 'head_prop');

    // Floating glossy iridescent spa bubbles for 'snow' (温泉奶油鸭)
    const bubbleMat = new THREE.MeshPhysicalMaterial({
      color: '#EAFBFF', roughness: 0.06, metalness: 0.0, clearcoat: 1.0, transparent: true, opacity: 0.72,
    });
    this.spaBubbles = [];
    for (const [bx, by, bz, br] of [[-0.56, 0.44, 0.24, 0.055], [-0.46, 0.56, 0.18, 0.036]]) {
      const bm = new THREE.Mesh(new THREE.SphereGeometry(br, 14, 12), bubbleMat);
      bm.position.set(bx, by, bz);
      this.headMount.add(bm);
      this.spaBubbles.push({ mesh: bm, bx, by, bz });
    }

    this.peachGroup = buildMiniPeach();
    this.peachGroup.position.set(0.04, 0.460, 0.04);
    this.peachGroup.rotation.set(0.06, 0.08, -0.14);
    this.peachGroup.scale.setScalar(1.05);
    this.peachGroup.visible = false;
    this.headMount.add(this.peachGroup);
    const peachHit = new THREE.Mesh(new THREE.SphereGeometry(0.17, 8, 8), invMat);
    this.peachGroup.add(peachHit);
    this._regHit(peachHit, 'head_prop');

    this.daisyGroup = buildDaisyFlower('#FFFDF8', '#FFD45E');
    this.daisyGroup.position.set(0.16, 0.425, 0.14);
    this.daisyGroup.rotation.set(0.26, 0.30, -0.34);
    this.daisyGroup.scale.setScalar(1.12);
    this.daisyGroup.visible = false;
    this.headMount.add(this.daisyGroup);
    const daisyHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.daisyGroup.add(daisyHit);
    this._regHit(daisyHit, 'head_prop');

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.58, 12, 10), invMat);
    headHit.position.set(0, 0.10, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.24, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 6) Innocent round glossy bead-gem eyes + generous peach-pink oval cheek blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2B313E' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('255, 134, 152'),
      transparent: true,
      depthWrite: false,
      opacity: 0.64,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.278;
      const ly = 0.045;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.128, 0.132, 0.018, 20, DUCK_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.88, 0.90], tilt: 0.0, refined: false, eyeliner: 0.0 });
      const eyeMesh = new THREE.Mesh(eyeGeo, eyeMat);
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.098, 0.098, t);
          const y = ly - 0.008 + 0.040 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.098, 0.098, t);
          const y = ly - 0.032 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.082, ly - 0.105, 0.136, 0.072, 0.014, 10, DUCK_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // Expressive tiny curved duckling eyebrow dots (softly skin-matched)
    this.browMat = new THREE.MeshBasicMaterial({ color: p0.brow });
    this.brows = [];
    for (const s of [-1, 1]) {
      const bx = s * 0.265;
      const by0 = 0.195;
      const brow = new THREE.Mesh(new THREE.SphereGeometry(1, 10, 8), this.browMat);
      brow.scale.set(0.036, 0.015, 0.016);
      brow.position.set(bx, by0, this._surfaceZ(bx, by0) + 0.026);
      brow.rotation.z = s * 0.16;
      brow.renderOrder = 11;
      this.headMount.add(brow);
      this.brows.push({ mesh: brow, s, by0 });
    }

    // 7) Bright, cute, smiling sculpted Call Duck bill (warm emissive avoids dark muddy underside!)
    const by = -0.045;
    const bz = this._surfaceZ(0, by) + 0.036;
    this.upperBillMat = new THREE.MeshPhysicalMaterial({
      color: p0.bill,
      roughness: 0.30,
      clearcoat: 0.32,
      clearcoatRoughness: 0.24,
      emissive: new THREE.Color(p0.billEmissive),
      emissiveIntensity: 0.16,
    });
    this.lowerBillMat = new THREE.MeshStandardMaterial({
      color: p0.billLower,
      roughness: 0.36,
      metalness: 0.0,
      emissive: new THREE.Color(p0.billEmissive),
      emissiveIntensity: 0.12,
    });
    const billSphere = new THREE.SphereGeometry(1, 24, 16);
    this.upperBill = new THREE.Mesh(billSphere, this.upperBillMat);
    this.upperBill.scale.set(0.172, 0.056, 0.132);
    this.upperBill.position.set(0, by, bz);
    this.upperBill.renderOrder = 13;

    const billGlint = new THREE.Mesh(
      new THREE.CircleGeometry(0.018, 12),
      new THREE.MeshBasicMaterial({ color: '#FFFDF2', transparent: true, opacity: 0.68 }),
    );
    billGlint.scale.set(1.55, 0.72, 1);
    billGlint.position.set(-0.038, by + 0.034, bz + 0.095);
    billGlint.rotation.set(-0.60, -0.22, 0.20);
    billGlint.renderOrder = 14;

    this.nostrilMat = new THREE.MeshBasicMaterial({ color: p0.nostril });
    for (const s of [-1, 1]) {
      const nos = new THREE.Mesh(new THREE.SphereGeometry(0.0085, 8, 6), this.nostrilMat);
      nos.scale.set(0.85, 0.65, 0.55);
      nos.position.set(s * 0.038, by + 0.028, bz + 0.086);
      nos.renderOrder = 14;
      this.headMount.add(nos);
    }

    this.lowerBill = new THREE.Mesh(billSphere, this.lowerBillMat);
    this.lowerBill.scale.set(0.142, 0.040, 0.112);
    this.lowerBill.position.set(0, by - 0.028, bz - 0.008);
    this.lowerBill.renderOrder = 12;

    this.headMount.add(this.lowerBill, this.upperBill, billGlint);
    this._regHit(this.upperBill, 'nose');

    // 8) Sculpted 3D plump plush paddle call-duck wings
    const wingGeo = createPlushWingGeo(0.52, 0.24, 0.16);
    this.wings = [];
    this.pawSprings = [
      new Spring3D(-0.74, 0.38, 0.24, 6.8, 0.66),
      new Spring3D(0.74, 0.38, 0.24, 6.8, 0.66),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    this.mouseShift = 0;
    this.deskShift = 0;
    for (const s of [-1, 1]) {
      const wingMesh = new THREE.Mesh(wingGeo, this.furSystem.createMaterial('ARM', s));
      this.duckRoot.add(wingMesh);
      this.wings.push(wingMesh);
      this._regHit(wingMesh, 'body');
    }

    this.leanSpring = new Spring1D(0, 3.8, 0.66);
    this.tiltSpring = new Spring1D(0, 3.4, 0.64);
    this.nodSpring = new Spring1D(0, 5.0, 0.52);
    this.squashSpring = new Spring1D(0, 4.4, 0.50);
    this.pendantSwing = new Spring1D(0, 3.8, 0.34);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.tmpVec = new THREE.Vector3();
    this._headProp = 'lotus';
    this._skinId = 'snow';
    this.setSkin('snow');
  }

  setSkin(skinId) {
    const p = DUCK_SKIN_PRESETS[skinId] || DUCK_SKIN_PRESETS.snow;
    this._skinId = DUCK_SKIN_PRESETS[skinId] ? skinId : 'snow';
    const u = this.uniforms;
    u.uSpecies.value = 5.0;
    u.uFur.value.set(p.fur);
    u.uPoint.value.set(p.point);
    u.uLight.value.set(p.light);
    u.uPawColor.value.set(p.fur);
    u.uCalico.value = 0.0;
    u.uPoints.value = p.pointsAmt;
    u.uMuzzle.value = 0.0;
    u.uBib.value = 0.0;
    u.uTuxedo.value = 0.0;
    u.uStripes.value = 0.0;
    u.uIsDark.value = p.isDark;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = 0.30;
    u.uPlushGhost.value = 0.0;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    u.uEyeTopR.value.set(p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottom);

    this.ahogeMat.color.set(p.tuft);
    this.browMat.color.set(p.brow);
    this.upperBillMat.color.set(p.bill);
    this.upperBillMat.emissive.set(p.billEmissive);
    this.lowerBillMat.color.set(p.billLower);
    this.lowerBillMat.emissive.set(p.billEmissive);
    this.nostrilMat.color.set(p.nostril);
    this.footMat.color.set(p.foot);
    this.collarMat.color.set(p.collar);

    this.collarBandMesh.visible = p.neckStyle === 'bow';
    this.bowGroup.visible = p.neckStyle === 'bow';
    this.scarfGroup.visible = p.neckStyle === 'scarf';
    this.cloudManeGroup.visible = p.neckStyle === 'cloud';

    this.bellGroup.visible = p.charm === 'bell';
    this.pearlGroup.visible = p.charm === 'pearl';
    this.starGroup.visible = p.charm === 'star';

    this.pendantPivot.position.set(
      0,
      p.neckStyle === 'scarf' ? -0.028 : p.neckStyle === 'cloud' ? -0.044 : -0.052,
      (p.neckStyle === 'cloud' ? 0.62 : 0.56) * DUCK_Z_SCALE + 0.048,
    );

    this._headProp = p.headProp;
    this.lotusGroup.visible = p.headProp === 'lotus';
    this.sailorGroup.visible = p.headProp === 'sailor';
    this.peachGroup.visible = p.headProp === 'peach';
    this.daisyGroup.visible = p.headProp === 'daisy';
    for (const bb of this.spaBubbles) bb.mesh.visible = this._skinId === 'snow';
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
    this.duckRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.56, DUCK_HEAD_CY + 0.56, 0.2);
    this.duckRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.062, 0.56);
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

    const breath = Math.sin(now * 2.6);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.22, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isWag = (trick === 'wag_butt' && tu >= 0) || sig > 0.05;
    const isFlap = trick === 'flap_hop' && tu >= 0;
    const isQuack = trick === 'quack_sing' && tu >= 0;
    const isBubble = trick === 'bubble_blow' && tu >= 0;
    const isSplash = trick === 'splish_splash' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;

    const wagPhase = sig > 0.05 ? sigT : trickTime;
    const wagEnv = sig > 0.05 ? sig : tenv;
    const flapLift = isFlap ? (tu < 0.72 ? Math.sin((tu / 0.72) * Math.PI) * 0.22 : 0) : 0;
    const flapLandSquash = isFlap && tu >= 0.72 ? Math.sin(((tu - 0.72) / 0.28) * Math.PI) * 0.22 : 0;
    const quackBeat = isQuack ? Math.abs(Math.sin(trickTime * 7.8)) * tenv : 0;
    const blowPulse = isBubble ? Math.max(0, Math.sin(trickTime * 6.8)) * tenv : 0;
    const splashHop = isSplash ? Math.abs(Math.sin(trickTime * 15)) * 0.08 * tenv : 0;
    const totalLift = flapLift + splashHop;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07
      + (mousing ? 0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32)
      + (isWag ? Math.sin(wagPhase * 15) * 0.12 * wagEnv : 0);
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09
      + (listenBlend * -0.12 - listenPause * 0.12) + (curious * 0.16) + (mousing ? -0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12)
      + (isWag ? Math.sin(wagPhase * 15) * 0.18 * wagEnv : 0)
      + (isQuack ? Math.sin(trickTime * 4.2) * 0.09 * tenv : 0);
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.11
      + (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.016) - listenLoud * 0.06 - listenDone * 0.08
      + flapLandSquash - flapLift * 0.55 + quackBeat * 0.06;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(
      state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05
      + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0) + quackBeat * 0.16,
      dt,
    ), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.25);
    const hpS = this.headPropSpring.step(0, dt);

    // Subtle body turn during wag_butt to show off the cute tail tuft!
    this.duckRoot.position.y = totalLift + listenDone * 0.07;
    this.duckRoot.rotation.y = isWag ? Math.sin(wagPhase * 3.8) * 0.28 * wagEnv + Math.sin(wagPhase * 15) * 0.14 * wagEnv : 0;

    this.headMount.position.set(lean * 0.35, DUCK_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 - melt * 0.05, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.4 - quackBeat * 0.18 - (isBubble ? 0.16 * tenv : 0),
      lookX * 0.16,
      tilt,
    );
    const b = state.behavior;
    b.poseHead(this.headMount, this.duckRoot, lean, squash, typingBlend, nod);
    this.headMount.updateMatrix();
    this.headMount.updateMatrixWorld(true);

    deformMochiPearBody({
      bodyGeo: this.bodyGeo,
      bodyRest: this.bodyRest,
      bodyNormalRest: this.bodyNormalRest,
      bodyH: DUCK_BODY_H,
      headCy: DUCK_HEAD_CY,
      neckY: DUCK_NECK_Y,
      lift: state.lift,
      crouch: b.drop,
      swing: state.swing,
      lean,
      squash,
      puff: puff + (isBubble ? 0.55 * tenv : 0),
      breath,
      typingBlend,
      nod,
      headMatrix: this.headMount.matrix,
      headQuat: this.headMount.quaternion,
      tmpVec: this.tmpVec,
    });

    // Side-peeking tail tuft lively wiggle
    this.tailPivot.rotation.z = -0.68 + Math.sin(now * (isWag || isSplash ? 22 : listenBlend > 0.25 ? 8.5 : 4.2)) * (isWag ? 0.50 * wagEnv : isSplash ? 0.36 * tenv : listenBlend > 0.25 ? 0.18 + level * 0.14 : 0.12 + happy * 0.16);
    this.tailPivot.rotation.x = -0.22 + (isWag ? -0.14 * wagEnv : 0);

    // Head props & spa bubbles auto-hidden under headphones
    const showProp = hwMode !== 'media';
    this.lotusGroup.visible = this._headProp === 'lotus' && showProp;
    this.sailorGroup.visible = this._headProp === 'sailor' && showProp;
    this.peachGroup.visible = this._headProp === 'peach' && showProp;
    this.daisyGroup.visible = this._headProp === 'daisy' && showProp;
    if (this.lotusGroup.visible) {
      this.lotusGroup.rotation.z = -0.14 - tilt * 0.20 + hpS * 0.09;
      this.lotusGroup.position.y = 0.455 + Math.abs(hpS) * 0.012;
    }
    if (this.sailorGroup.visible) {
      this.sailorGroup.rotation.z = -0.16 - tilt * 0.22 + hpS * 0.09;
      this.sailorGroup.position.y = 0.435 + Math.abs(hpS) * 0.012;
    }
    if (this.peachGroup.visible) {
      this.peachGroup.rotation.z = -0.14 - tilt * 0.22 + hpS * 0.09;
      this.peachGroup.position.y = 0.460 + Math.abs(hpS) * 0.012;
    }
    if (this.daisyGroup.visible) {
      this.daisyGroup.rotation.z = -0.34 - tilt * 0.24 + hpS * 0.10;
    }
    for (let i = 0; i < this.spaBubbles.length; i++) {
      const bb = this.spaBubbles[i];
      bb.mesh.visible = this._skinId === 'snow' && showProp;
      if (bb.mesh.visible) {
        bb.mesh.position.y = bb.by + Math.sin(now * 2.4 + i * 1.9) * 0.035;
        bb.mesh.position.x = bb.bx + Math.cos(now * 1.8 + i) * 0.015;
      }
    }
    for (const br of this.brows) {
      const lift = happy * 0.026 + curious * 0.022 + listenBlend * 0.018 + listenPause * 0.016 + listenLoud * 0.020 + quackBeat * 0.024 - angry * 0.018;
      br.mesh.position.y = br.by0 + lift;
      br.mesh.rotation.z = br.s * (0.16 + curious * 0.16 - angry * 0.42);
    }

    // Innocent bead-gem eyes & sweet peach blush
    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || isWag || isQuack || isSplash || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;
    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, isFlap ? 0.45 : 0, listenLoud * 0.65);
    this.uniforms.uLook.value.set(clamp(lookX + b.gaze, -1, 1), clamp(lookY - b.loaf, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : b.doze;
    this.uniforms.uCurious.value = Math.max(curious, isBubble ? 0.75 * tenv : 0, listenPause * 0.9, listenLoud * 0.85);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showArcHappy && !showArcClosed;
      eye.happyArc.visible = showArcHappy;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.60 + happy * 0.26 + melt * 0.18 + (isQuack ? 0.16 : 0) + (isWag ? 0.16 : 0) + (isBubble ? 0.22 * tenv : 0), 0.48, 0.94);
    }

    // Smiling sunny Call Duck lower bill opens for speech, eating, and quack_sing!
    const mouthOpen = clamp(Math.max(level * 0.36 * listenBlend, state.mouthExtra || 0, quackBeat * 1.05, blowPulse * 0.58), 0, 1);
    this.lowerBill.position.y = -0.073 - mouthOpen * 0.040;
    this.lowerBill.rotation.x = mouthOpen * 0.28;

    const kick = (isFlap && flapLift > 0.02) ? Math.sin(trickTime * 28) * 0.05 : (isSplash ? Math.sin(trickTime * 28) * 0.075 * tenv : 0);
    poseFeet(this.feet, state, now, kick);

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    b.poseCollar(this.collarGroup);
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14 + (isWag ? Math.sin(wagPhase * 15) * 0.25 : 0), -0.55, 0.55), dt);

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.duckRoot.position.x = this.mouseShift * 0.22;
    this.duckRoot.position.z = this.deskShift * 0.15 + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.shadow.position.set(this.duckRoot.position.x, 0.004, this.duckRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, totalLift) * 0.65, 0.66, 1.12));
    this.duckRoot.updateMatrixWorld(true);

    // Sculpted 3D plump plush paddle wings
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isWag || isFlap || isQuack || isBubble || isSplash || (i === 1 && isWipe);
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);

      if (privacy > 0.5) {
        sp.target.set(s * 0.22, 0.16, this._surfaceZ(s * 0.22, 0.16) + 0.16);
        this.headMount.localToWorld(sp.target);
        this.duckRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.duckRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.62, 0.88, 0.42), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, DUCK_HEAD_CY + 0.24, 0.66);
      } else if (isFlap) {
        const f = Math.sin(trickTime * 28);
        sp.target.set(s * 0.96, 0.82 + f * 0.32 * tenv, 0.22);
      } else if (isWag) {
        const f = Math.sin(wagPhase * 18 + i * Math.PI);
        sp.target.set(s * 0.88, 0.66 + f * 0.18 * wagEnv, 0.24);
      } else if (isQuack) {
        sp.target.set(s * 0.86, 0.72 + quackBeat * 0.22, 0.30);
      } else if (isBubble) {
        sp.target.set(s * 0.84, 0.62 + Math.sin(trickTime * 14 + i * Math.PI) * 0.14 * tenv, 0.26);
      } else if (isSplash) {
        sp.target.set(s * 0.96, 0.78 + Math.sin(trickTime * 22 + i * Math.PI) * 0.30 * tenv, 0.24);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.86, 1.18 + Math.sin(now * 12) * 0.16, 0.32);
      } else if (dragging) {
        sp.target.set(s * 0.78 + state.swing * 0.42, 0.22 + Math.sin(now * 3 + i) * 0.016, 0.22);
      } else if (useMouse) {
        this.duckRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.06, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.duckRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.06), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.68, 0.34, 0.34);
      } else if (listening && i === 1) {
        if (listenDone > 0.25) sp.target.set(0.86, 0.92, 0.28);
        else sp.target.set(0.80, 1.14 + level * 0.08 + listenLoud * 0.05, 0.40);
      } else if (listening && i === 0) {
        if (listenDone > 0.25) sp.target.set(-0.86, 0.92, 0.28);
        else sp.target.set(-0.66, 0.52 + level * 0.06, 0.34);
      } else {
        sp.target.set(s * (0.74 + happy * 0.06), 0.38 + breath * 0.015 + Math.abs(happy * Math.sin(now * 10)) * 0.10, 0.24);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const priv = privacy > 0.5 ? 1 : 0;
      const frontReach = smoothstep(0.32, 0.58, pawLocal.z) * (1 - smoothstep(0.38, 0.74, Math.abs(pawLocal.x)));
      const highReach = smoothstep(1.05, 1.55, pawLocal.y);
      const lowReach = 1 - smoothstep(0.20, 0.55, pawLocal.y);
      const shoulder = new THREE.Vector3(
        s * (0.52 + 0.07 * frontReach) + lean * 0.18,
        0.76 - squash * 0.06 + (highReach * 0.34 - lowReach * 0.05) * frontReach,
        0.14 + 0.35 * frontReach + (useMouse ? 0.14 : 0),
      );
      shoulder.x += state.lift * (s * 0.08 + state.swing * 0.12);
      shoulder.y -= state.lift * 0.07 + b.drop * 0.65;
      posePlushWing(this.wings[i], shoulder, pawLocal, 0.52, 0.84, 1.38, s * (priv ? 0.22 : 0.30));
    }
  }
}
