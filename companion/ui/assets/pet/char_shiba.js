/**
 * ShibaDog3D — KuroCat-style 3D Chibi Shiba Inu companion:
 * - Seamless one-piece mochi-pear silhouette + 3 volumetric plush shells + cheek tufts
 * - Heart-dipped GLSL Urajiro face coat + clean cream eyebrows + rosy blush
 * - Warm chestnut cabochon eyes + button nose + sweet Shiba ω smile & bouncing pink tongue
 * - Minimalist Japanese rope collar + tiny gold bell (no hats, no bulky bandana)
 * - 4 coats: 'red' (赤柴), 'black' (黑柴), 'cream' (奶柴), 'sesame' (胡麻)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_HEAD_CY,
  MOCHI_Z_SCALE,
  PlushFurSystem,
  addHangingLeg,
  poseFeet,
  buildCheekTuftsGeo,
  buildDaisyFlower,
  buildEarLathe,
  buildGoldBell,
  buildBoneCharm,
  buildKobanCharm,
  buildMiniKerchief,
  buildMochiPearBody,
  buildSlimCollar,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushPawGeo,
  deformMochiPearBody,
  makeCurvedFacePatchGeo,
  makeSoftBlushTexture,
} from './pet_plush.js';
import {
  Spring1D,
  Spring3D,
  TaperTube3D,
  approach,
  clamp,
  createSoftPlushMaterial,
  mix,
  smoothstep,
} from './pet_props.js';

const SHIBA_PEAR_PTS = [
  [0.0, 0.0],
  [0.46, 0.006],
  [0.60, 0.06],
  [0.74, 0.19],
  [0.79, 0.43],
  [0.75, 0.67],
  [0.67, 0.91],
  [0.59, 1.12],
  [0.58, 1.32],
  [0.675, 1.49], // chubby Shiba cheeks
  [0.62, 1.69],
  [0.52, 1.87],
  [0.34, 1.948],
  [0.0, MOCHI_BODY_H],
];

export const SHIBA_SKIN_PRESETS = {
  red: {
    fur: '#E3954E',
    light: '#FFF7E8',
    tanPt: '#FFF7E8',
    earDark: '#BD753E',
    earInner: '#F6BFB6',
    paw: '#FFF7E8',
    brow: '#FFF8EA',
    collar: '#D9434E',
    eyeTop: '#7A4218',
    eyeBottom: '#F4B862',
    nose: '#211B19',
    mouth: '#563828',
    isDark: 0.0,
    plushAmt: 0.54,
  },
  black: {
    fur: '#21242E',
    light: '#FFF5E4',
    tanPt: '#E59B54',
    earDark: '#1A1C24',
    earInner: '#D69488',
    paw: '#E8A25C',
    brow: '#EDAC68',
    collar: '#D93B3B',
    eyeTop: '#844A1A',
    eyeBottom: '#FFCA70',
    nose: '#141519',
    mouth: '#5E4132',
    isDark: 1.0,
    plushAmt: 0.48,
  },
  cream: {
    fur: '#F8F0E3',
    light: '#FFFCF7',
    tanPt: '#FFFCF7',
    earDark: '#D2A87A',
    earInner: '#F6C0B8',
    paw: '#FFFCF7',
    brow: '#FFFCF7',
    collar: '#4594DF',
    eyeTop: '#7A441C',
    eyeBottom: '#F6BE6A',
    nose: '#462F24',
    mouth: '#7B5C4A',
    isDark: 0.0,
    plushAmt: 0.56,
  },
  sesame: {
    fur: '#A6784E',
    light: '#FFF5E5',
    tanPt: '#FFF5E5',
    earDark: '#734F33',
    earInner: '#E4B8AC',
    paw: '#FFF2DC',
    brow: '#FFF5E5',
    collar: '#469A6A',
    eyeTop: '#6E3E18',
    eyeBottom: '#E8AE5A',
    nose: '#1D1816',
    mouth: '#4D3628',
    isDark: 0.0,
    plushAmt: 0.54,
  },
};

export class ShibaDog3D {
  constructor() {
    this.id = 'shiba';
    this.root = new THREE.Group();
    this.chibiRoot = new THREE.Group();
    this.chibiRoot.scale.setScalar(0.92);
    this.root.add(this.chibiRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = SHIBA_SKIN_PRESETS.red;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 0 },
      uPupilCol: { value: new THREE.Color('#1C110A') },
      uLashCol: { value: new THREE.Color('#3E281E') },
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
      uCatchlightStyle: { value: 2.0 },
      uLimbalAmt: { value: 0.24 },
      uEyeliner: { value: 0.0 },
    };

    this.shadow = createContactShadow(2.05, 1.66, 0.72);
    this.root.add(this.shadow);

    // 1) Continuous one-piece Shiba mochi-pear body + 3 volumetric plush shells
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(SHIBA_PEAR_PTS, MOCHI_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, MOCHI_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.chibiRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    // 2) Tucked rounded hind paws
    const pawMat = this.furSystem.createMaterial('PAW');
    const hindGeo = createPlushPawGeo();
    this.hindPaws = [];
    for (const s of [-1, 1]) {
      const hp = new THREE.Mesh(hindGeo, pawMat);
      hp.scale.set(0.18, 0.105, 0.16);
      const bx = s * 0.54;
      const by = 0.065;
      const bz = 0.34;
      hp.position.set(bx, by, bz);
      hp.rotation.y = s * 0.24;
      this.chibiRoot.add(hp);
      this.hindPaws.push({ mesh: hp, bx, by, bz });
      addHangingLeg(this.chibiRoot, this.furSystem.createMaterial('PAW'), this.hindPaws[this.hindPaws.length - 1]);
      this._regHit(hp, 'body');
    }

    // 3) Collar / polka-dot kerchief + signature charms (gold bell, koban coin, bone)
    this.collarY = 1.24;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, MOCHI_Z_SCALE, p0.collar, 0.025);
    this.collarMat = collarMat;
    this.collarBandMesh = band.mesh;
    this.collarGroup.add(this.collarBandMesh);

    this.kerchiefGroup = buildMiniKerchief(neckR, MOCHI_Z_SCALE, '#D9434E', '#FFF4DF');
    this.collarGroup.add(this.kerchiefGroup);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.012, (neckR + 0.042) * MOCHI_Z_SCALE);
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.kobanGroup = buildKobanCharm();
    this.boneGroup = buildBoneCharm('#FFE07D');
    this.pendantPivot.add(this.bellGroup, this.kobanGroup, this.boneGroup);
    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.15, 8, 8), invMat);
    charmHit.position.set(0, -0.04, 0.02);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    const kerchiefHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    kerchiefHit.position.set(0, -0.10, (neckR + 0.03) * MOCHI_Z_SCALE);
    this.kerchiefGroup.add(kerchiefHit);
    this._regHit(kerchiefHit, 'head_prop');

    this.collarGroup.add(this.pendantPivot);
    this.chibiRoot.add(this.collarGroup);

    // 4) Head Mount + soft cheek tufts
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.chibiRoot.add(this.headMount);

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(MOCHI_HEAD_CY, 0.96, 0.70),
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

    // 5) Rounded-triangle Shiba ears + plush ear shells
    this.ears = [];
    const earGeo = buildEarLathe('shiba');
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.315, 0.255, -0.01);
      g.rotation.set(-0.07, s * 0.06, -s * 0.19);
      const earMesh = new THREE.Mesh(earGeo, this.furSystem.createMaterial('EAR', s));
      earMesh.scale.set(1, 1, 0.62);
      g.add(earMesh);
      this.headMount.add(g);
      this.ears.push({ group: g, s });
      this._regHit(earMesh, 'head');
    }
    this.daisyGroup = buildDaisyFlower('#FFFDF8', '#FFB838');
    this.daisyGroup.position.set(0.078, 0.155, 0.120);
    this.daisyGroup.rotation.set(0.05, 0.25, -0.22);
    this.daisyGroup.scale.setScalar(0.95);
    this.ears[1].group.add(this.daisyGroup);

    const daisyHit = new THREE.Mesh(new THREE.SphereGeometry(0.14, 8, 8), invMat);
    this.daisyGroup.add(daisyHit);
    this._regHit(daisyHit, 'head_prop');

    // 6) MoMeow 5-layer watery glass eyes + clean plush bean eyebrows + blush
    this.eyes = [];
    this.brows = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#34231C' });
    this.browMat = createSoftPlushMaterial(p0.brow);
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('244, 146, 166'),
      transparent: true,
      depthWrite: false,
      opacity: 0.56,
    });

    const eyeY = 0.088;
    for (const s of [-1, 1]) {
      const lx = s * 0.236;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, eyeY, 0.168, 0.156, 0.018, 20, MOCHI_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.88], tilt: -0.05, refined: true });
      const eyeMesh = new THREE.Mesh(eyeGeo, eyeMat);
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.120, 0.120, t);
          const y = eyeY - 0.010 + 0.048 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.120, 0.120, t);
          const y = eyeY - 0.038 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.028);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.10, eyeY - 0.145, 0.112, 0.054, 0.014, 8, MOCHI_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      const bx = s * 0.200;
      const by = eyeY + 0.165;
      const brow = new THREE.Mesh(new THREE.SphereGeometry(0.044, 14, 10), this.browMat);
      brow.scale.set(1.26, 0.82, 0.56);
      brow.position.set(bx, by, this._surfaceZ(bx, by) + 0.014);
      brow.renderOrder = 12;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh, brow);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
      this.brows.push({ mesh: brow, s, bx, by });
    }

    // 7) Subtle soft muzzle + glossy button nose + sweet Shiba smile + bouncing pink tongue
    const ny = -0.050;
    const nz = this._surfaceZ(0, ny);
    this.noseMat = new THREE.MeshStandardMaterial({ color: p0.nose, roughness: 0.18, metalness: 0.08 });
    const noseMesh = new THREE.Mesh(new THREE.SphereGeometry(0.034, 14, 12), this.noseMat);
    noseMesh.scale.set(1.38, 0.92, 0.72);
    noseMesh.position.set(0, ny, nz + 0.024);
    noseMesh.renderOrder = 13;
    this.headMount.add(noseMesh);

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.11, 10, 8), invMat);
    noseHit.position.copy(noseMesh.position);
    this.headMount.add(noseHit);
    this._regHit(noseHit, 'nose');

    this.mouthMat = new THREE.MeshBasicMaterial({ color: p0.mouth });
    this.mouthTube = new TaperTube3D(24, 4, this.mouthMat, 14);
    this.mouthTube.update(
      (t, out) => {
        const u = t * 2 - 1;
        const x = u * 0.088;
        const arch = Math.sin(Math.abs(u) * Math.PI);
        const y = ny - 0.044 - 0.022 * arch + 0.016 * u * u;
        out.set(x, y, this._surfaceZ(x, y) + 0.020);
      },
      (t) => 0.0068 * (0.72 + 0.28 * Math.sin(t * Math.PI)),
    );
    this.headMount.add(this.mouthTube.mesh);

    this.openMouthGroup = new THREE.Group();
    const openShape = new THREE.Shape();
    openShape.moveTo(-0.046, 0);
    openShape.bezierCurveTo(-0.052, -0.070, 0.052, -0.070, 0.046, 0);
    openShape.closePath();
    const openCavity = new THREE.Mesh(
      new THREE.ShapeGeometry(openShape, 14),
      new THREE.MeshBasicMaterial({ color: '#58202C', side: THREE.DoubleSide }),
    );
    this.openMouthGroup.add(openCavity);
    this.openMouthGroup.position.set(0, ny - 0.046, this._surfaceZ(0, ny - 0.06) + 0.022);
    this.openMouthGroup.visible = false;
    this.headMount.add(this.openMouthGroup);
    this.startledMouth = new THREE.Mesh(new THREE.SphereGeometry(0.032, 16, 10), this.mouthMat);
    this.startledMouth.position.copy(this.openMouthGroup.position);
    this.startledMouth.position.y -= 0.025;
    this.startledMouth.scale.set(0.84, 1.08, 0.52);
    this.headMount.add(this.startledMouth);

    this.tongueGroup = new THREE.Group();
    const tongueMesh = new THREE.Mesh(
      new THREE.CapsuleGeometry(0.024, 0.028, 8, 12),
      new THREE.MeshStandardMaterial({ color: '#FF849C', roughness: 0.36 }),
    );
    tongueMesh.scale.set(1.12, 1.0, 0.45);
    tongueMesh.position.set(0, -0.018, 0.008);
    this.tongueGroup.add(tongueMesh);
    this.tongueGroup.position.set(0, ny - 0.058, this._surfaceZ(0, ny - 0.065) + 0.024);
    this.tongueGroup.rotation.x = -0.28;
    this.tongueGroup.visible = false;
    this.headMount.add(this.tongueGroup);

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
      const armTube = new TaperTube3D(22, 20, this.furSystem.createMaterial('ARM', s), 0);
      const pawBall = new THREE.Mesh(hindGeo, pawMat);
      pawBall.scale.set(0.136, 0.094, 0.132);
      pawBall.renderOrder = 20;
      this.chibiRoot.add(armTube.mesh, pawBall);
      this.arms.push(armTube);
      this.paws.push(pawBall);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pawBall, 'body');
    }

    // 9) Fluffy curled Shiba donut tail with cream tip
    this.tailTube = new TaperTube3D(32, 16, this.furSystem.createMaterial('TAIL', 0), 2);
    this.chibiRoot.add(this.tailTube.mesh);
    this._regHit(this.tailTube.mesh, 'tail');

    this.accessoryMount = this.headMount;
    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.earPerk = 0;
    this.tailPhase = 0;
    this.mouseShift = 0;
    this.deskShift = 0;
    this.tmpVec = new THREE.Vector3();
    this.setSkin('red');
  }

  setSkin(skinId) {
    const p = SHIBA_SKIN_PRESETS[skinId] || SHIBA_SKIN_PRESETS.red;
    this._skinId = SHIBA_SKIN_PRESETS[skinId] ? skinId : 'red';
    const u = this.uniforms;
    u.uSpecies.value = 1;
    u.uFur.value.set(p.fur);
    u.uLight.value.set(p.light);
    u.uPoint.value.set(p.earDark);
    u.uPatchA.value.set(p.tanPt);
    u.uEarInner.value.set(p.earInner);
    u.uEarOuter.value.set(p.earDark);
    u.uEarOuterAmt.value = 0.72;
    u.uEarTip.value.set(p.earDark);
    u.uEarTipAmt.value = 0.35;
    u.uPawColor.value.set(p.paw);
    u.uTailTip.value.set(p.isDark > 0.5 ? p.fur : p.light);
    u.uTailTipAmt.value = p.isDark > 0.5 ? 0.0 : 1.0;
    u.uTailGradient.value = 0.2;
    u.uTailStripes.value = 0.0;
    u.uCalico.value = 0.0;
    u.uPoints.value = 0.0;
    u.uMuzzle.value = 1.0;
    u.uBib.value = 1.0;
    u.uTuxedo.value = 0.0;
    u.uStripes.value = 0.0;
    u.uIsDark.value = p.isDark;
    u.uInnerAmt.value = 0.88;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = p.isDark > 0.5 ? 0.75 : 0.30;
    u.uPlushGhost.value = 0.0;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    u.uEyeTopR.value.set(p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottom);
    this.browMat.uniforms.uColor.value.set(p.brow);
    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.collarMat.color.set(p.collar);

    const isRed = this._skinId === 'red';
    this.kerchiefGroup.visible = isRed;
    this.collarBandMesh.visible = !isRed;
    this.bellGroup.visible = isRed || this._skinId === 'cream';
    this.bellGroup.position.z = isRed ? 0.024 : 0;
    this.kobanGroup.visible = this._skinId === 'black';
    this.boneGroup.visible = this._skinId === 'sesame';
    this.daisyGroup.visible = this._skinId === 'cream';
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
    this.chibiRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, MOCHI_HEAD_CY + 0.55, 0.2);
    this.chibiRoot.localToWorld(out);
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

    const breath = Math.sin(now * 2.5);
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.28, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const sigBounce = sig > 0 ? Math.abs(Math.sin(sigT * 9.5)) * sig : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isShake = trick === 'shake' && tu >= 0;
    const isTrot = trick === 'trot' && tu >= 0;
    const isTilt = trick === 'tilt' && tu >= 0;
    const isDig = trick === 'dig_desk' && tu >= 0;
    const isHowl = trick === 'awoo_howl' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07 + (mousing ? 0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09 + (listenBlend * 0.15 + listenPause * 0.14) + (curious * 0.15) + (mousing ? -0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) + sig * Math.sin(sigT * 6.0) * 0.11
      + (isShake ? Math.sin(trickTime * 36) * 0.32 * tenv : 0)
      + (isTrot ? Math.sin(trickTime * 7.5) * 0.09 * tenv : 0)
      + (isTilt ? 0.34 * tenv : 0)
      + (isDig ? Math.sin(trickTime * 22) * 0.06 * tenv : 0);
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.10 + (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sigBounce * 0.08 - listenLoud * 0.06 - listenDone * 0.08
      + (isTrot ? Math.abs(Math.sin(trickTime * 15)) * 0.06 * tenv : 0)
      + (isDig ? 0.12 * tenv : 0)
      - (isHowl ? 0.10 * tenv : 0);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05 + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    this.chibiRoot.position.y = (isTrot ? Math.abs(Math.sin(trickTime * 15)) * 0.065 * tenv : 0) + listenDone * 0.08;
    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + sigBounce * 0.04 + (isHowl ? 0.06 * tenv : 0) - melt * 0.05, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.085 - listenBlend * 0.03 + nod * 0.4 + (isDig ? 0.20 * tenv : 0) - (isHowl ? 0.44 * tenv : 0),
      lookX * 0.16 + (isShake ? Math.sin(trickTime * 36) * 0.18 * tenv : 0),
      tilt,
    );
    const b = state.behavior;
    b.poseHead(this.headMount);
    this.headMount.updateMatrix();

    if (this.daisyGroup.visible) {
      this.daisyGroup.rotation.z = -0.22 + hpS * 0.09;
    }
    if (this.kerchiefGroup.visible) {
      this.kerchiefGroup.rotation.z = hpS * 0.06;
    }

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

    const targetPerk = clamp(-state.stroke * 0.5 - state.lift * 0.4 + listenBlend * (0.45 + 0.55 * level) - listenLoud * 0.30 + curious * 0.50 + sig * 0.40 - (hwMode === 'low_battery' ? 0.40 : 0), -0.45, 0.95);
    this.earPerk = approach(this.earPerk, targetPerk, 10, dt);
    for (const ear of this.ears) {
      const droop = angry * 0.34 + (mode === 'sleep' ? 0.32 : 0) + (isTilt && ear.s > 0 ? 0.22 * tenv : 0) + (isHowl ? 0.20 * tenv : 0);
      const wiggle = sig * Math.sin(sigT * 14 + ear.s) * 0.10 + (isShake ? Math.sin(trickTime * 36 + ear.s * 0.5) * 0.36 * tenv : 0);
      ear.group.rotation.z = -ear.s * (0.19 + droop - this.earPerk * 0.05) + wiggle;
      ear.group.rotation.x = -0.07 - this.earPerk * 0.08 + droop * 0.14;
    }

    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || sig > 0.30 || isTrot || isHowl || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72 || (isShake && tenv > 0.45)) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, listenLoud * 0.65);
    this.uniforms.uLook.value.set(clamp(lookX + b.gaze, -1, 1), clamp(lookY - b.loaf, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : b.doze;
    this.uniforms.uCurious.value = Math.max(curious, isTilt ? tenv : 0, listenPause * 0.9, listenLoud * 0.85);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showArcHappy && !showArcClosed;
      eye.happyArc.visible = showArcHappy;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.42 + happy * 0.40 + melt * 0.25 + sig * 0.35 + listenBlend * 0.16 + (isTilt || isTrot ? 0.28 : 0), 0.28, 0.90);
    }
    for (const br of this.brows) {
      const lift = happy * 0.028 + sig * 0.032 + curious * 0.028 + (isTilt ? 0.03 * tenv : 0) - angry * 0.028 - (isSleep ? 0.02 : 0);
      br.mesh.position.y = br.by + lift;
      br.mesh.rotation.z = -br.s * (angry * 0.44 - happy * 0.18 - sig * 0.18);
    }

    const mouthOpen = clamp(Math.max(level * 0.36 * listenBlend, state.mouthExtra || 0, isHowl ? 0.82 * tenv : 0), 0, 1);
    const showTongue = (happy > 0.15 || sig > 0.25 || listenBlend > 0.25 || typingBlend > 0.30 || mousing || isShake || isTrot || isTilt || isDig) && mouthOpen <= 0.10 && angry < 0.2 && !isSleep && privacy < 0.5;
    this.startledMouth.visible = state.lift > 0.35 && privacy < 0.5;
    if (this.startledMouth.visible) {
      this.openMouthGroup.visible = false;
      this.mouthTube.mesh.visible = false;
      this.tongueGroup.visible = false;
    } else if (mouthOpen > 0.10 && privacy < 0.5) {
      this.openMouthGroup.visible = true;
      this.openMouthGroup.scale.set(0.70 + mouthOpen * 0.50, 0.40 + mouthOpen * 0.85, 1);
      this.mouthTube.mesh.visible = false;
      this.tongueGroup.visible = true;
    } else {
      this.openMouthGroup.visible = false;
      this.mouthTube.mesh.visible = true;
      this.tongueGroup.visible = showTongue;
    }
    if (this.tongueGroup.visible) {
      this.tongueGroup.rotation.z = Math.sin(now * 10.5) * 0.14;
      this.tongueGroup.scale.y = 0.85 + 0.18 * Math.sin(now * 7.2);
    }

    poseFeet(this.hindPaws, state, now);

    this.collarGroup.position.set(lean * 0.24, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.32;
    b.poseCollar(this.collarGroup);
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14 + sig * 0.18 * Math.sin(sigT * 10), -0.55, 0.55), dt);

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.chibiRoot.position.x = this.mouseShift * 0.20;
    this.chibiRoot.position.z = this.deskShift * 0.12 + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.shadow.position.set(this.chibiRoot.position.x, 0.004, this.chibiRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, this.chibiRoot.position.y) * 0.65, 0.66, 1.12));
    this.chibiRoot.updateMatrixWorld(true);

    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse && !listening;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isTrot || isShake || isDig || isHowl || (i === 1 && isWipe);
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(i === 1 && (sig > 0.1 || byeWave > 0.1)) && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, 0.08, this._surfaceZ(s * 0.24, 0.08) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.chibiRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.42, 0.90, 0.52), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, MOCHI_HEAD_CY + 0.24, 0.64);
      } else if (isShake) {
        sp.target.set(s * 0.46, 0.46, 0.54);
      } else if (isTrot) {
        const tapUp = Math.max(0, Math.sin(trickTime * 15 + i * Math.PI));
        sp.target.set(s * 0.42, 0.42 + tapUp * 0.24 * tenv, 0.64);
      } else if (isDig) {
        const phase = trickTime * 22 + i * Math.PI;
        sp.target.set(s * 0.34, 0.38 + Math.max(0, Math.sin(phase)) * 0.26 * tenv, 0.68 + Math.cos(phase) * 0.14 * tenv);
      } else if (isHowl) {
        sp.target.set(s * 0.44, 0.72 + Math.sin(trickTime * 8) * 0.04 * tenv, 0.54);
      } else if (sig > 0.1 && i === 1) {
        sp.target.set(0.68, 1.24 + Math.sin(sigT * 11) * 0.10 * sig, 0.42);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.66, MOCHI_HEAD_CY + 0.06 + Math.sin(now * 12) * 0.12, 0.38);
      } else if (dragging) {
        sp.target.set(s * 0.645 + state.swing * 0.48, 0.04 + Math.sin(now * 3 + i) * 0.016, 0.32);
      } else if (useMouse) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.085, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.085), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.34, 0.28, 0.62);
      } else if (listening) {
        if (listenDone > 0.25 && i === 1) sp.target.set(0.66, 1.16, 0.44);
        else if (i === 1) sp.target.set(0.58, 0.88 + level * 0.10 + listenLoud * 0.08, 0.48);
        else sp.target.set(-0.38, 0.50 + level * 0.06 + listenLoud * 0.08, 0.58);
      } else {
        sp.target.set(s * 0.34, 0.34 - (isSleep ? 0.055 : 0) + breath * 0.009 + sigBounce * 0.06, 0.59);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && !(i === 1 && sig > 0.1) && byeWave < 0.1 && !listening) {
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

    // Curled fluffy donut tail wagging visibly on right hip
    const tailFreq = 4.2 + (happy * 5.2) + (sig * 12.0) + (isTrot ? 14.0 : 0) + (isDig ? 18.0 : 0) + (isHowl ? 8.0 : 0) + typingCombo * 4.5 + (typingBlend * 3.4) + (listenBlend * (3.5 + level * 6.5)) + (hwMode === 'media' ? 3.2 : 0);
    this.tailPhase += dt * (tailFreq + 9 * (b.seek + b.request + b.pleased));
    const wag = Math.sin(this.tailPhase) * (0.09 + happy * 0.10 + sig * 0.16 + (isTrot ? 0.16 : 0) + typingCombo * 0.06 + typingBlend * 0.05);
    this.tailTube.update(
      (t, out) => {
        const ang = -0.35 + t * Math.PI * 1.48;
        const rad = mix(0.25, 0.16, t);
        const px = 0.62 + wag * t * 1.45 + Math.cos(ang) * rad * 0.48;
        const py = 0.56 + Math.sin(ang) * rad;
        const pz = -0.34 - Math.cos(ang) * rad * 0.78;
        out.set(px, py, pz);
      },
      (t) => {
        const cap = clamp(1 - Math.min(t, 1 - t) / 0.18, 0, 1);
        return mix(0.135, 0.115, Math.abs(t - 0.5)) * Math.sqrt(1 - cap * cap);
      },
    );
  }
}
