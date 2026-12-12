/**
 * RongrongCat3D — KuroCat-inspired 3D designer-vinyl & plush desktop kitten:
 * - Golden KuroCat mochi-pear one-piece silhouette + 3 volumetric plush shells
 * - Expressive cabochon eyes with winged upper eyeliner, jewel iris & starlight catchlights
 * - Minimalist designer collar charm (crimson satin bow for calico, gold bell for others)
 * - 4 high-contrast coats: 'calico' (三花), 'ginger' (暖橘), 'blue' (蓝白), 'ragdoll' (布偶)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_Z_SCALE,
  PlushFurSystem,
  buildCheekTuftsGeo,
  buildDaintyBow,
  buildEarLathe,
  buildGoldBell,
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

const CAT_HEAD_CY = 1.49;

const CAT_CHIBI_PTS = [
  [0.0,   0.0],
  [0.40,  0.008],
  [0.52,  0.065],
  [0.61,  0.22],
  [0.635, 0.46],
  [0.605, 0.70],
  [0.555, 0.90],
  [0.52,  1.06],
  [0.63,  1.22],
  [0.715, 1.40],
  [0.695, 1.57],
  [0.62,  1.73],
  [0.47,  1.87],
  [0.26,  1.95],
  [0.0,   MOCHI_BODY_H],
];

export const CAT_SKIN_PRESETS = {
  calico: {
    fur: '#F0E4D2',
    light: '#F8F0E3',
    point: '#E8D9C5',
    earInner: '#F2B2BC',
    paw: '#EEE1CD',
    patchA: '#E67E32',
    patchB: '#2E2623',
    calico: 1.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.48,
    plushSilver: 0.25,
    plushGhost: 0.0,
    eyeTop: '#4A8C38',
    eyeBottom: '#C8ED78',
    pupil: '#111610',
    nose: '#F38E9D',
    mouth: '#6B5248',
    whisker: '#9B897E',
    eyeliner: 0.65,
    catchlightStyle: 2.0,
    limbalAmt: 0.28,
    collarColor: '#D63D55',
    charm: 'bow',
    tufts: false,
    plumeTail: false,
  },
  ginger: {
    fur: '#F19E48',
    light: '#FFF6E6',
    point: '#B55515',
    earInner: '#F4B8AE',
    paw: '#FFF7E8',
    patchA: '#F19E48',
    patchB: '#F19E48',
    calico: 0.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 1.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.46,
    plushSilver: 0.25,
    plushGhost: 0.0,
    eyeTop: '#B56712',
    eyeBottom: '#FFD96B',
    pupil: '#15120E',
    nose: '#EE8C98',
    mouth: '#7D4B2B',
    whisker: '#FFF9EE',
    eyeliner: 0.55,
    catchlightStyle: 2.0,
    limbalAmt: 0.26,
    collarColor: '#2E9E84',
    charm: 'bell',
    tufts: false,
    plumeTail: false,
  },
  blue: {
    fur: '#8290A6',
    light: '#F6F2EA',
    point: '#6B798E',
    earInner: '#F2B8C2',
    paw: '#F4EFE6',
    patchA: '#8290A6',
    patchB: '#8290A6',
    calico: 0.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.90,
    plushAmt: 0.74,
    plushSilver: 0.85,
    plushGhost: 0.45,
    eyeTop: '#B97214',
    eyeBottom: '#FFD766',
    pupil: '#16110B',
    nose: '#F39EAC',
    mouth: '#5F5768',
    whisker: '#FFFFFF',
    eyeliner: 0.70,
    catchlightStyle: 2.0,
    limbalAmt: 0.28,
    collarColor: '#486694',
    charm: 'bell',
    tufts: true,
    plumeTail: false,
  },
  ragdoll: {
    fur: '#E6DACB',
    light: '#F5EDE1',
    point: '#6B5549',
    earInner: '#D6B3AC',
    paw: '#E8DDD0',
    patchA: '#E6DACB',
    patchB: '#E6DACB',
    calico: 0.0,
    points: 1.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.90,
    plushAmt: 0.68,
    plushSilver: 0.45,
    plushGhost: 0.0,
    eyeTop: '#244C94',
    eyeBottom: '#93D4FF',
    pupil: '#0F1522',
    nose: '#EE8F9F',
    mouth: '#5B504A',
    whisker: '#6D5D53',
    eyeliner: 1.0,
    catchlightStyle: 3.0,
    limbalAmt: 0.30,
    collarColor: '#E27494',
    charm: 'bell',
    tufts: true,
    plumeTail: true,
  },
};

export class RongrongCat3D {
  constructor() {
    this.id = 'rongrong';
    this.root = new THREE.Group();
    this.catRoot = new THREE.Group();
    this.catRoot.scale.setScalar(0.92);
    this.root.add(this.catRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = CAT_SKIN_PRESETS.calico;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uPupilCol: { value: new THREE.Color(p0.pupil) },
      uLashCol: { value: new THREE.Color('#221B17') },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.56, 0.72) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.0 },
      uCatchlightStyle: { value: p0.catchlightStyle },
      uLimbalAmt: { value: p0.limbalAmt },
      uEyeliner: { value: p0.eyeliner },
    };

    this.shadow = createContactShadow(2.10, 1.70, 0.74);
    this.catRoot.add(this.shadow);

    // 1) Cute big-headed chubby KuroCat silhouette + 3 volumetric plush shells
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(CAT_CHIBI_PTS, MOCHI_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, CAT_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.catRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    this.bodyShells = [0.33, 0.67, 1.0].map((frac, idx) => {
      const sh = new THREE.Mesh(this.bodyGeo, this.furSystem.createPlushShellMaterial('CAT_BODY', frac));
      sh.frustumCulled = false;
      sh.renderOrder = 2 + idx;
      this.catRoot.add(sh);
      return sh;
    });

    // 2) Tucked rounded hind paws
    const pawMat = this.furSystem.createMaterial('PAW');
    const hindGeo = createPlushPawGeo();
    this.hindPaws = [];
    for (const s of [-1, 1]) {
      const hp = new THREE.Mesh(hindGeo, pawMat);
      hp.scale.set(0.185, 0.11, 0.165);
      const bx = s * 0.48;
      const by = 0.068;
      const bz = 0.34;
      hp.position.set(bx, by, bz);
      hp.rotation.y = s * 0.24;
      this.catRoot.add(hp);
      this.hindPaws.push({ mesh: hp, bx, by, bz });
      this._regHit(hp, 'body');
    }

    // 3) Minimalist designer collar + bow / tiny gold bell
    this.collarY = 1.11;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, MOCHI_Z_SCALE, p0.collarColor, 0.022);
    this.collarMat = collarMat;
    this.collarGroup.add(band.mesh);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.012, (neckR + 0.042) * MOCHI_Z_SCALE);
    const { group: bellGroup } = buildGoldBell('#F0BE42');
    const { group: bowGroup, wingMat: bowMat, knotMat: bowKnotMat } = buildDaintyBow('#D94358', '#F28B9B');
    bowGroup.position.y = -0.028;
    this.bellGroup = bellGroup;
    this.bowGroup = bowGroup;
    this.bowMat = bowMat;
    this.bowKnotMat = bowKnotMat;
    this.pendantPivot.add(bellGroup, bowGroup);
    this.collarGroup.add(this.pendantPivot);
    this.catRoot.add(this.collarGroup);

    // 4) Head Mount + cheek tufts
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, CAT_HEAD_CY, 0);
    this.catRoot.add(this.headMount);

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.03, 0.02);
    this.accessoryMount.scale.set(1.10, 1.05, 1.08);
    this.headMount.add(this.accessoryMount);

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(CAT_HEAD_CY, 1.07, 0.82),
      this.furSystem.createMaterial('CAT_BODY'),
    );
    this.cheekTuftsMesh.visible = false;
    this.headMount.add(this.cheekTuftsMesh);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.60, 12, 10), invMat);
    headHit.position.set(0, 0.14, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Rounded KuroCat ears + ear plush shells
    this.ears = [];
    const earGeo = buildEarLathe('cat');
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.385, 0.255, -0.015);
      g.rotation.set(-0.06, 0, -s * 0.27);
      const earMesh = new THREE.Mesh(earGeo, this.furSystem.createMaterial('EAR', s));
      earMesh.scale.set(1, 1, 0.56);
      g.add(earMesh);
      for (const [idx, frac] of [0.45, 0.95].entries()) {
        const sh = new THREE.Mesh(earGeo, this.furSystem.createPlushShellMaterial('EAR', frac));
        sh.scale.set(1, 1, 0.56);
        sh.renderOrder = 2 + idx;
        g.add(sh);
      }
      this.headMount.add(g);
      this.ears.push({ group: g, s });
      this._regHit(earMesh, 'head');
    }

    // 6) Expressive KuroCat eyes + curved eyelids + blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#241B17' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('244, 146, 166'),
      transparent: true,
      depthWrite: false,
      opacity: 0.50,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.258;
      const ly = 0.055;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.184, 0.168, 0.016, 20, CAT_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.88], tilt: -0.08 });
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

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.105, ly - 0.135, 0.118, 0.056, 0.012, 8, CAT_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 7) Dainty pink nose, soft 'w' mouth, open talk/eat mouth & delicate whiskers
    const ny = -0.072;
    const noseGeo = new THREE.SphereGeometry(0.032, 14, 10);
    noseGeo.scale(1.22, 0.80, 0.60);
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
        const x = u * 0.070;
        const arch = Math.sin(Math.abs(u) * Math.PI);
        const y = ny - 0.038 - 0.022 * arch + 0.010 * u * u;
        out.set(x, y, this._surfaceZ(x, y) + 0.020);
      },
      (t) => 0.0052 + 0.0022 * Math.sin(t * Math.PI),
    );
    this.headMount.add(this.mouthTube.mesh);

    this.openMouthGroup = new THREE.Group();
    const openShape = new THREE.Shape();
    openShape.moveTo(-0.042, 0);
    openShape.bezierCurveTo(-0.048, -0.068, 0.048, -0.068, 0.042, 0);
    openShape.closePath();
    const openCavity = new THREE.Mesh(
      new THREE.ShapeGeometry(openShape, 14),
      new THREE.MeshBasicMaterial({ color: '#632234', side: THREE.DoubleSide }),
    );
    const tongueShape = new THREE.Shape();
    tongueShape.moveTo(-0.028, -0.038);
    tongueShape.quadraticCurveTo(0, -0.022, 0.028, -0.038);
    tongueShape.bezierCurveTo(0.024, -0.062, -0.024, -0.062, -0.028, -0.038);
    const tongue = new THREE.Mesh(
      new THREE.ShapeGeometry(tongueShape, 12),
      new THREE.MeshBasicMaterial({ color: '#FF95AE', side: THREE.DoubleSide }),
    );
    tongue.position.z = 0.004;
    this.openMouthGroup.add(openCavity, tongue);
    this.openMouthGroup.position.set(0, ny - 0.042, this._surfaceZ(0, ny - 0.055) + 0.022);
    this.openMouthGroup.visible = false;
    this.headMount.add(this.openMouthGroup);

    this.whiskerMat = new THREE.MeshBasicMaterial({ color: p0.whisker, transparent: true, opacity: 0.62 });
    this.whiskerGroup = new THREE.Group();
    for (const s of [-1, 1]) {
      for (const [y0, y1, len] of [[0.0, 0.024, 0.17], [-0.042, -0.048, 0.20], [-0.084, -0.118, 0.16]]) {
        const wt = new TaperTube3D(8, 4, this.whiskerMat, 11);
        wt.update(
          (t, out) => {
            const x = s * (0.295 + t * len);
            const y = mix(y0, y1, t) - 0.065;
            out.set(x, y, this._surfaceZ(s * 0.285, y) + 0.018 * (1 - t));
          },
          (t) => 0.0042 * (1 - t * 0.45),
        );
        this.whiskerGroup.add(wt.mesh);
      }
    }
    this.headMount.add(this.whiskerGroup);

    // 8) Seamless low-shoulder arms & paws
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
      this.catRoot.add(armTube.mesh, pawBall);
      this.arms.push(armTube);
      this.paws.push(pawBall);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pawBall, 'body');
    }

    // 9) Graceful tapered tail
    this.tailTube = new TaperTube3D(24, 10, this.furSystem.createMaterial('TAIL', 0), 2);
    this.catRoot.add(this.tailTube.mesh);
    this._regHit(this.tailTube.mesh, 'tail');

    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.earPerk = 0;
    this.earTwitch = 0;
    this.tailPhase = 0;
    this.tmpVec = new THREE.Vector3();
    this._plumeTail = false;
    this.setSkin('calico');
  }

  setSkin(skinId) {
    const p = CAT_SKIN_PRESETS[skinId] || CAT_SKIN_PRESETS.calico;
    this._skinId = CAT_SKIN_PRESETS[skinId] ? skinId : 'calico';
    this._plumeTail = Boolean(p.plumeTail);

    const u = this.uniforms;
    u.uSpecies.value = 0;
    u.uFur.value.set(p.fur);
    u.uLight.value.set(p.light);
    u.uPoint.value.set(p.point);
    u.uEarInner.value.set(p.earInner);
    u.uPawColor.value.set(p.paw);
    u.uPatchA.value.set(p.patchA);
    u.uPatchB.value.set(p.patchB);
    u.uTailTip.value.set(p.point);
    u.uTailTipAmt.value = p.points;
    u.uTailGradient.value = p.points;
    u.uTailStripes.value = p.stripes;
    u.uCalico.value = p.calico;
    u.uPoints.value = p.points;
    u.uMuzzle.value = p.muzzle;
    u.uBib.value = p.bib;
    u.uTuxedo.value = p.tuxedo;
    u.uStripes.value = p.stripes;
    u.uIsDark.value = p.isDark;
    u.uInnerAmt.value = p.innerAmt;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = p.plushSilver;
    u.uPlushGhost.value = p.plushGhost;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    u.uPupilCol.value.set(p.pupil);
    u.uLashCol.value.set('#221B17');
    u.uEyeliner.value = p.eyeliner;
    u.uCatchlightStyle.value = p.catchlightStyle;
    u.uLimbalAmt.value = p.limbalAmt;

    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.whiskerMat.color.set(p.whisker);
    this.lidArcMat.color.set('#241B17');

    this.collarMat.color.set(p.collarColor);
    this.bowGroup.visible = p.charm === 'bow';
    this.bellGroup.visible = p.charm !== 'bow';
    this.cheekTuftsMesh.visible = Boolean(p.tufts);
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
    this.catRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.60, CAT_HEAD_CY + 0.56, 0.2);
    this.catRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.09, 0.50);
    this.headMount.localToWorld(out);
    return out;
  }

  update(state, dt, now) {
    const {
      mode,
      level,
      typingBlend,
      listenBlend,
      mousing,
      mouseTopWorld,
      lookX,
      lookY,
      blink,
      happy,
      angry,
      curious,
      dizzy,
      dizzyPhase,
      boop,
      puff,
      privacy,
      dragging,
      dragVx,
      byeWave,
      hwMode,
      pawTargets,
      pawKeyActive,
      micHoldWorld,
    } = state;

    const breath = Math.sin(now * 2.3);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;

    // Signature action ("招招手"): playful maneki-neko wave + cute head tilt + wink
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const wink = sig > 0.2 && sigT > 0.35 && sigT < 1.55;

    const targetLean = (listenBlend * 0.11) + (typingBlend * 0.06) + (mousing ? -0.14 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.07) + (curious * 0.14) + (mousing ? 0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12) - sig * 0.12;
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sig * 0.04;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.22);

    this.headMount.position.set(lean * 0.35, CAT_HEAD_CY * (1 - squash * 0.16) + nod * 0.10, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.085 - listenBlend * 0.03 + nod * 0.4,
      lookX * 0.15 + sig * 0.08,
      tilt,
    );
    this.headMount.updateMatrix();

    deformMochiPearBody({
      bodyGeo: this.bodyGeo,
      bodyRest: this.bodyRest,
      bodyNormalRest: this.bodyNormalRest,
      bodyH: MOCHI_BODY_H,
      headCy: CAT_HEAD_CY,
      neckY: 1.04,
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

    // Ears
    const targetPerk = clamp(listenBlend * (0.35 + 0.65 * level) + curious * 0.50 + sig * 0.35 - (hwMode === 'low_battery' ? 0.38 : 0), -0.45, 0.95);
    this.earPerk = approach(this.earPerk, targetPerk, 10, dt);
    if (Math.random() < dt * 0.35 && mode !== 'sleep') this.earTwitch = 1.0;
    this.earTwitch = approach(this.earTwitch, 0, 12, dt);

    for (const ear of this.ears) {
      const airplane = angry * 0.55 + (mode === 'sleep' ? 0.32 : 0);
      const tw = ear.s < 0 ? this.earTwitch * 0.20 : 0;
      ear.group.rotation.z = -ear.s * (0.27 + airplane - this.earPerk * 0.05 + tw);
      ear.group.rotation.x = -0.06 - this.earPerk * 0.08 + airplane * 0.20;
    }

    // Eyes
    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || sig > 0.35) && dizzy < 0.2;
    const showArcClosed = (isSleep || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLook.value.set(clamp(lookX, -1, 1), clamp(lookY, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : 0;
    this.uniforms.uCurious.value = Math.max(curious, sig * 0.45);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      const eyeWink = eye.s < 0 && wink && dizzy < 0.2 && !showArcClosed;
      const happyThis = (happy > 0.45 && dizzy < 0.2) || eyeWink;
      eye.mesh.visible = !happyThis && !showArcClosed;
      eye.happyArc.visible = happyThis;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.32 + happy * 0.45 + sig * 0.32 + listenBlend * 0.16, 0.22, 0.85);
    }

    // Mouth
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

    // Hind paws
    const dragAmt = dragging ? 1.0 : 0.0;
    for (let i = 0; i < this.hindPaws.length; i++) {
      const hp = this.hindPaws[i];
      const swing = Math.sin(now * 9 + i) * 0.08 * dragAmt + clamp(-dragVx * 0.02, -0.18, 0.18) * dragAmt;
      hp.mesh.position.set(hp.bx + swing, hp.by - 0.12 * dragAmt, hp.bz);
      hp.mesh.rotation.z = swing * 1.8;
    }

    // Minimal collar + charm
    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);

    // Arms & Paws
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const waving = (byeWave > 0.1 || sig > 0.1) && i === 1 && !useKey && !useMouse && privacy < 0.5 && !dragging;
      const wantTuck = !useMouse && !useKey && !waving && privacy < 0.5 && !dragging && !(listenBlend > 0.35 && i === 1);
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.26, 0.05, this._surfaceZ(s * 0.26, 0.05) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.catRoot.worldToLocal(sp.target);
      } else if (waving) {
        const waveOsc = sig > 0.1 ? Math.sin(sigT * 10.5) * 0.13 * sig : Math.sin(now * 12) * 0.12;
        sp.target.set(0.66, CAT_HEAD_CY + 0.06 + waveOsc, 0.42);
      } else if (dragging) {
        sp.target.set(s * 0.32 + Math.sin(now * 10 + i) * 0.04, 0.52, 0.58);
      } else if (useMouse) {
        this.catRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.085, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.catRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.085), tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.catRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        sp.target.set(s * 0.34, 0.34 - (isSleep ? 0.055 : 0) + breath * 0.009, 0.59);
      }

      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.29 + lean * 0.20, 0.80 - squash * 0.08, 0.10);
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

    // Tail
    const tailFreq = 2.6 + (listenBlend * level * 3.2) + (happy * 3.2) + (sig * 3.5) + (hwMode === 'media' ? 2.6 : 0);
    this.tailPhase += dt * tailFreq;
    const sway = Math.sin(this.tailPhase) * (0.22 + happy * 0.22 + sig * 0.18 + level * 0.16 + (hwMode === 'media' ? 0.14 : 0));
    const curl = Math.cos(this.tailPhase * 0.65) * 0.14;
    const t0 = new THREE.Vector3(0.36, 0.22, -0.32);
    const t1 = new THREE.Vector3(0.72 + sway * 0.16, 0.24, -0.32);
    const t2 = new THREE.Vector3(1.02 + sway * 0.30, 0.88 + curl * 0.16, -0.24);
    const t3 = new THREE.Vector3(0.82 + sway * 0.38, 1.18 + Math.abs(sway) * 0.08, -0.14 + curl * 0.18);

    this.tailTube.update(
      (t, out) => {
        const u = 1 - t;
        out.set(
          u * u * u * t0.x + 3 * u * u * t * t1.x + 3 * u * t * t * t2.x + t * t * t * t3.x,
          u * u * u * t0.y + 3 * u * u * t * t1.y + 3 * u * t * t * t2.y + t * t * t * t3.y,
          u * u * u * t0.z + 3 * u * u * t * t1.z + 3 * u * t * t * t2.z + t * t * t * t3.z,
        );
      },
      (t) => {
        if (this._plumeTail) {
          return mix(0.088, 0.162, smoothstep(0.0, 0.62, t)) * (1 - 0.30 * smoothstep(0.72, 1.0, t));
        }
        return mix(0.135, 0.10, t) * Math.sqrt(1 - smoothstep(0.91, 1, t) ** 2);
      },
    );
  }
}
