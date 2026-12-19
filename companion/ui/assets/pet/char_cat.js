/**
 * RongrongCat3D — MoMeow-crafted 3D designer-vinyl & plush desktop kitten:
 * - Natural original silhouette with crown sheen, warm jaw bounce & chin AO depth
 * - 5-layer watery glass eyes (heterochromia on calico, sky reflection, multi-sparkle catchlights)
 * - Per-coat signature props:
 *   · calico  (三花): gold/mint heterochromia + ear sakura blossom + lucky gold Koban coin
 *   · ginger  (暖橘): glossy crown mini tangerine + mint collar & champagne-gold bell
 *   · blue    (蓝白): cozy navy-cream striped knit scarf
 *   · ragdoll (布偶): dreamy sapphire starlight eyes + cloud mane + sapphire pearl drop
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_Z_SCALE,
  PlushFurSystem,
  addHangingLeg,
  poseFeet,
  buildCheekTuftsGeo,
  buildCloudMane,
  buildEarLathe,
  buildGoldBell,
  buildHeadTangerine,
  buildKobanCharm,
  buildMochiPearBody,
  buildPearlDrop,
  buildSakuraFlower,
  buildSlimCollar,
  buildStripedScarf,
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
    fur: '#FCF6ED',
    light: '#FFFDFA',
    point: '#F2E5D5',
    earInner: '#F7B4C2',
    paw: '#FFFDF8',
    patchA: '#F09240',
    patchB: '#332E3A',
    calico: 1.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.42,
    plushSilver: 0.25,
    plushGhost: 0.0,
    eyeTop: '#944C20',
    eyeBottom: '#FFDE8C',
    eyeTopR: '#1E6E64',
    eyeBottomR: '#9AF5DD',
    heterochromia: true,
    lashFlick: true,
    pupil: '#160E08',
    nose: '#F596AA',
    mouth: '#6E4C40',
    whisker: '#9E8B7F',
    eyeliner: 0.0,
    catchlightStyle: 2.0,
    limbalAmt: 0.26,
    collarColor: '#DC4A5C',
    charm: 'koban',
    headProp: 'sakura',
    mane: false,
    tufts: false,
    plumeTail: false,
  },
  ginger: {
    fur: '#F5A450',
    light: '#FFF9EC',
    point: '#C4621E',
    earInner: '#F8BFB6',
    paw: '#FFF9EE',
    patchA: '#F5A450',
    patchB: '#F5A450',
    calico: 0.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 1.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.42,
    plushSilver: 0.25,
    plushGhost: 0.0,
    eyeTop: '#C97014',
    eyeBottom: '#FFE98E',
    heterochromia: false,
    lashFlick: false,
    pupil: '#1A0E06',
    nose: '#F08694',
    mouth: '#7A4224',
    whisker: '#FFF9EE',
    eyeliner: 0.0,
    catchlightStyle: 2.0,
    limbalAmt: 0.26,
    collarColor: '#38A688',
    charm: 'bell',
    headProp: 'tangerine',
    mane: false,
    tufts: false,
    plumeTail: false,
  },
  blue: {
    fur: '#8E9FB8',
    light: '#FAFBFD',
    point: '#72829A',
    earInner: '#F6BAC6',
    paw: '#FAFBFD',
    patchA: '#8E9FB8',
    patchB: '#8E9FB8',
    calico: 0.0,
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.56,
    plushSilver: 0.72,
    plushGhost: 0.30,
    eyeTop: '#C87818',
    eyeBottom: '#FFE682',
    heterochromia: false,
    lashFlick: false,
    pupil: '#18120C',
    nose: '#F499AC',
    mouth: '#5E566A',
    whisker: '#FFFFFF',
    eyeliner: 0.0,
    catchlightStyle: 2.0,
    limbalAmt: 0.26,
    collarColor: '#3D5A80',
    charm: 'scarf',
    headProp: 'none',
    mane: false,
    tufts: true,
    plumeTail: false,
  },
  ragdoll: {
    fur: '#FAF4EC',
    light: '#FFFDFA',
    point: '#7A5E50',
    earInner: '#F0C0C4',
    paw: '#FFFDF8',
    patchA: '#FAF4EC',
    patchB: '#FAF4EC',
    calico: 0.0,
    points: 1.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    plushAmt: 0.54,
    plushSilver: 0.40,
    plushGhost: 0.0,
    eyeTop: '#355EC0',
    eyeBottom: '#D2F7FF',
    heterochromia: false,
    lashFlick: true,
    pupil: '#0E1630',
    nose: '#F598AC',
    mouth: '#664E46',
    whisker: '#857064',
    eyeliner: 0.0,
    catchlightStyle: 3.0,
    limbalAmt: 0.26,
    collarColor: '#9C84D4',
    charm: 'pearl',
    headProp: 'none',
    mane: true,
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
      uEyeTopR: { value: new THREE.Color(p0.eyeTopR || p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottomR || p0.eyeBottom) },
      uHeterochromia: { value: p0.heterochromia ? 1.0 : 0.0 },
      uLashFlick: { value: p0.lashFlick ? 1.0 : 0.0 },
      uPupilCol: { value: new THREE.Color(p0.pupil) },
      uLashCol: { value: new THREE.Color('#34231C') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.58, 0.70) },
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
    this.root.add(this.shadow);

    // Keep the coat on the opaque surface so markings end at the silhouette.
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(CAT_CHIBI_PTS, MOCHI_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, CAT_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.catRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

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
      addHangingLeg(this.catRoot, this.furSystem.createMaterial('PAW'), this.hindPaws[this.hindPaws.length - 1]);
      this._regHit(hp, 'body');
    }

    // 3) Collar / striped scarf / cloud mane + charms (koban coin, bell, sapphire pearl drop)
    this.collarY = 1.11;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, MOCHI_Z_SCALE, p0.collarColor, 0.025);
    this.collarMat = collarMat;
    this.collarBandMesh = band.mesh;
    this.collarGroup.add(this.collarBandMesh);

    this.scarfGroup = buildStripedScarf(neckR, MOCHI_Z_SCALE);
    this.cloudManeGroup = buildCloudMane(neckR, MOCHI_Z_SCALE);
    this.collarGroup.add(this.scarfGroup, this.cloudManeGroup);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.014, (neckR + 0.048) * MOCHI_Z_SCALE);
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.kobanGroup = buildKobanCharm();
    this.pearlGroup = buildPearlDrop();
    this.pearlGroup.position.set(0, -0.014, 0.036);
    this.pendantPivot.add(this.bellGroup, this.kobanGroup, this.pearlGroup);
    this.collarGroup.add(this.pendantPivot);
    this.catRoot.add(this.collarGroup);

    // 4) Head Mount + cheek tufts + crown tangerine
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, CAT_HEAD_CY, 0);
    this.catRoot.add(this.headMount);

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.03, 0.02);
    this.accessoryMount.scale.set(1.10, 1.05, 1.08);
    this.headMount.add(this.accessoryMount);

    this.tangerineGroup = buildHeadTangerine();
    this.tangerineGroup.position.set(0, 0.505, 0.03);
    this.tangerineGroup.visible = false;
    this.headMount.add(this.tangerineGroup);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const tangHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    tangHit.position.set(0, 0.02, 0);
    this.tangerineGroup.add(tangHit);
    this._regHit(tangHit, 'head_prop');

    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.15, 8, 8), invMat);
    charmHit.position.set(0, -0.04, 0.02);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(CAT_HEAD_CY, 1.07, 0.82),
      this.furSystem.createMaterial('CAT_BODY'),
    );
    this.cheekTuftsMesh.visible = false;
    this.headMount.add(this.cheekTuftsMesh);

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.60, 12, 10), invMat);
    headHit.position.set(0, 0.14, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Crisp rounded KuroCat ears + ear-side sakura flower on right ear
    this.ears = [];
    const earGeo = buildEarLathe('cat');
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.385, 0.255, -0.015);
      g.rotation.set(-0.06, 0, -s * 0.27);
      const earMesh = new THREE.Mesh(earGeo, this.furSystem.createMaterial('EAR', s));
      earMesh.scale.set(1, 1, 0.56);
      g.add(earMesh);
      this.headMount.add(g);
      this.ears.push({ group: g, s });
      this._regHit(earMesh, 'head');
    }
    this.sakuraGroup = buildSakuraFlower();
    this.sakuraGroup.position.set(0.06, 0.14, 0.12);
    this.sakuraGroup.rotation.set(0.05, 0.25, -0.22);
    this.sakuraGroup.scale.setScalar(0.86);
    this.ears[1].group.add(this.sakuraGroup);

    const sakuraHit = new THREE.Mesh(new THREE.SphereGeometry(0.15, 8, 8), invMat);
    this.sakuraGroup.add(sakuraHit);
    this._regHit(sakuraHit, 'head_prop');

    // 6) MoMeow 5-layer watery glass eyes + curved eyelids + blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#34231C' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('252, 146, 168'),
      transparent: true,
      depthWrite: false,
      opacity: 0.52,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.258;
      const ly = 0.055;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.184, 0.168, 0.016, 20, CAT_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.88], tilt: -0.05, refined: true });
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

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.105, ly - 0.132, 0.122, 0.058, 0.012, 8, CAT_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 7) Satin pink nose, soft 'w' mouth, open talk/eat mouth & delicate whiskers
    const ny = -0.072;
    const noseGeo = new THREE.SphereGeometry(0.032, 16, 12);
    noseGeo.scale(1.22, 0.80, 0.60);
    this.noseMat = new THREE.MeshStandardMaterial({ color: p0.nose, roughness: 0.36, metalness: 0.02 });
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
      new THREE.MeshBasicMaterial({ color: '#682436', side: THREE.DoubleSide }),
    );
    const tongueShape = new THREE.Shape();
    tongueShape.moveTo(-0.028, -0.038);
    tongueShape.quadraticCurveTo(0, -0.022, 0.028, -0.038);
    tongueShape.bezierCurveTo(0.024, -0.062, -0.024, -0.062, -0.028, -0.038);
    const tongue = new THREE.Mesh(
      new THREE.ShapeGeometry(tongueShape, 12),
      new THREE.MeshBasicMaterial({ color: '#FF98B1', side: THREE.DoubleSide }),
    );
    tongue.position.z = 0.004;
    this.openMouthGroup.add(openCavity, tongue);
    this.openMouthGroup.position.set(0, ny - 0.042, this._surfaceZ(0, ny - 0.055) + 0.022);
    this.openMouthGroup.visible = false;
    this.headMount.add(this.openMouthGroup);
    this.startledMouth = new THREE.Mesh(new THREE.SphereGeometry(0.032, 16, 10), this.mouthMat);
    this.startledMouth.position.copy(this.openMouthGroup.position);
    this.startledMouth.position.y -= 0.025;
    this.startledMouth.scale.set(0.84, 1.08, 0.52);
    this.headMount.add(this.startledMouth);

    this.whiskerMat = new THREE.MeshBasicMaterial({ color: p0.whisker, transparent: true, opacity: 0.50 });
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
          (t) => 0.0038 * (1 - t * 0.45),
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
    this.mouseShift = 0;
    this.deskShift = 0;
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(22, 20, this.furSystem.createMaterial('ARM', s), 0);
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
    this.tailTube = new TaperTube3D(32, 16, this.furSystem.createMaterial('TAIL', 0), 2);
    this.catRoot.add(this.tailTube.mesh);
    this._regHit(this.tailTube.mesh, 'tail');

    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.earPerk = 0;
    this.earTwitch = 0;
    this.tailPhase = 0;
    this.tmpVec = new THREE.Vector3();
    this._plumeTail = false;
    this._headProp = 'none';
    this.setSkin('calico');
  }

  setSkin(skinId) {
    const p = CAT_SKIN_PRESETS[skinId] || CAT_SKIN_PRESETS.calico;
    this._skinId = CAT_SKIN_PRESETS[skinId] ? skinId : 'calico';
    this._plumeTail = Boolean(p.plumeTail);
    this._headProp = p.headProp || 'none';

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
    u.uEyeTopR.value.set(p.eyeTopR || p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottomR || p.eyeBottom);
    u.uHeterochromia.value = p.heterochromia ? 1.0 : 0.0;
    u.uLashFlick.value = p.lashFlick ? 1.0 : 0.0;
    u.uPupilCol.value.set(p.pupil);
    u.uLashCol.value.set('#34231C');
    u.uEyeliner.value = p.eyeliner;
    u.uCatchlightStyle.value = p.catchlightStyle;
    u.uLimbalAmt.value = p.limbalAmt;

    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.whiskerMat.color.set(p.whisker);
    this.lidArcMat.color.set('#34231C');

    this.collarMat.color.set(p.collarColor);
    const useScarf = p.charm === 'scarf';
    this.collarBandMesh.visible = !useScarf;
    this.scarfGroup.visible = useScarf;
    this.cloudManeGroup.visible = Boolean(p.mane);
    this.pendantPivot.visible = !useScarf;
    this.bellGroup.visible = p.charm === 'bell';
    this.kobanGroup.visible = p.charm === 'koban';
    this.pearlGroup.visible = p.charm === 'pearl';
    this.sakuraGroup.visible = this._headProp === 'sakura';
    this.tangerineGroup.visible = this._headProp === 'tangerine';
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

  pokeHeadProp() {
    this.headPropSpring.v = clamp(this.headPropSpring.v + (Math.random() > 0.5 ? 7.2 : -7.2), -9, 9);
    this.triggerNod(0.22);
  }

  pokeCharm() {
    this.pendantSwing.v = clamp(this.pendantSwing.v + (Math.random() > 0.5 ? 5.6 : -5.6), -7, 7);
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
      listenPause = 0,
      listenLoud = 0,
      listenDone = 0,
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
      trick = '',
      trickTime = -1,
      trickDur = 0,
      typingCombo = 0,
      melt = 0,
      chaseSwat = 0,
      chasePawTarget = null,
    } = state;

    const breath = Math.sin(now * 2.3);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;

    // Signature action ("招招手") & trick envelopes
    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.25, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;
    const wink = sig > 0.2 && sigT > 0.35 && sigT < 1.55;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isGroom = trick === 'groom' && tu >= 0;
    const isStretch = trick === 'stretch' && tu >= 0;
    const isKnead = trick === 'knead' && tu >= 0;
    const isPawClap = trick === 'paw_clap' && tu >= 0;
    const isPounce = trick === 'pounce_wiggle' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;
    const stretchDown = isStretch ? smoothstep(0, 0.16, tu) * (1 - smoothstep(0.50, 0.64, tu)) : 0;
    const stretchUp = isStretch && tu >= 0.52 ? smoothstep(0.52, 0.68, tu) * (1 - smoothstep(0.88, 1.0, tu)) : 0;
    const pounceCrouch = isPounce ? smoothstep(0, 0.16, tu) * (1 - smoothstep(0.52, 0.62, tu)) : 0;
    const pounceHop = isPounce && tu >= 0.56 ? Math.sin(clamp((tu - 0.56) / 0.34, 0, 1) * Math.PI) : 0;
    const pounceWiggle = isPounce && tu < 0.58 ? Math.sin(trickTime * 22) * pounceCrouch : 0;
    const clapWave = isPawClap ? Math.sin(trickTime * 11) * tenv : 0;

    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07 + (mousing ? 0.15 : 0)
      + clamp(-dragVx * 0.04, -0.32, 0.32) - stretchDown * 0.06 + pounceWiggle * 0.14;
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09 + (listenBlend * -0.14 - listenPause * 0.12)
      + (curious * 0.14) + (mousing ? -0.05 : 0) + (musicBeat * 0.06) + clamp(-dragVx * 0.03, -0.28, 0.28)
      + (dizzy * Math.sin(now * 8.5) * 0.12) - sig * 0.12 + (isGroom ? tenv * 0.15 : 0)
      + (isKnead ? Math.sin(trickTime * 3.8) * 0.07 * tenv : 0)
      + (isPawClap ? Math.sin(trickTime * 5.5) * 0.14 * tenv : 0)
      + pounceWiggle * 0.12;
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.10 + (mode === 'sleep' ? 0.10 : 0)
      + (boop * 0.10) + (puff * -0.05) + (breath * 0.015) - sig * 0.04 - listenLoud * 0.06 - listenDone * 0.08
      + stretchDown * 0.15 - stretchUp * 0.13 + (isKnead ? Math.sin(trickTime * 7.5) * 0.03 * tenv : 0)
      + (isPawClap ? Math.abs(clapWave) * 0.06 : 0)
      + pounceCrouch * 0.18 - pounceHop * 0.13;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05 + musicBeat * 0.025 + stretchDown * 0.14 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    this.headMount.position.set(lean * 0.35, CAT_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 - stretchDown * 0.09 - melt * 0.05, typingBlend * 0.06 + stretchDown * 0.10);
    this.headMount.rotation.set(
      typingBlend * 0.085 - listenBlend * 0.03 + nod * 0.4 + stretchDown * 0.16,
      lookX * 0.15 + sig * 0.08,
      tilt,
    );
    const b = state.behavior;
    b.poseHead(this.headMount);
    this.headMount.updateMatrix();

    // Auto-hide crown tangerine when headphones are worn so props never intersect
    this.tangerineGroup.visible = this._headProp === 'tangerine' && hwMode !== 'media';
    if (this.tangerineGroup.visible) {
      this.tangerineGroup.rotation.z = Math.sin(now * 2.5) * 0.03 - tilt * 0.22 + hpS * 0.09;
      this.tangerineGroup.position.y = 0.505 + breath * 0.004 + Math.abs(hpS) * 0.012;
    }
    if (this.sakuraGroup.visible) {
      this.sakuraGroup.rotation.z = -0.22 + hpS * 0.08;
    }

    deformMochiPearBody({
      lift: state.lift,
      crouch: b.drop,
      swing: state.swing,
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
    const targetPerk = clamp(-state.stroke * 0.5 - state.lift * 0.4 + listenBlend * (0.45 + 0.55 * level) - listenLoud * 0.35 + curious * 0.50 + sig * 0.35 - (hwMode === 'low_battery' ? 0.38 : 0), -0.45, 0.95);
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
    const showArcHappy = (happy > 0.45 || sig > 0.35 || isGroom || isKnead || isPawClap || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;

    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, pounceHop * 0.7, listenLoud * 0.65);
    this.uniforms.uLook.value.set(clamp(lookX + b.gaze, -1, 1), clamp(lookY - b.loaf, -1, 1));
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : b.doze;
    this.uniforms.uCurious.value = Math.max(curious, sig * 0.45, isPounce ? 1.0 : 0, listenPause * 0.9, listenLoud * 0.85);
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      const clapWink = isPawClap && eye.s < 0 && Math.sin(trickTime * 5.5) > 0.25 && dizzy < 0.2 && !showArcClosed;
      const eyeWink = ((eye.s < 0 && wink) || clapWink) && dizzy < 0.2 && !showArcClosed;
      const happyThis = (happy > 0.45 && dizzy < 0.2) || eyeWink || isGroom || isKnead || (isPawClap && !clapWink) || (b.request > 0.4 && eye.s < 0);
      eye.mesh.visible = !happyThis && !showArcClosed;
      eye.happyArc.visible = happyThis;
      eye.closedArc.visible = showArcClosed;
      eye.blush.material.opacity = clamp(0.42 + happy * 0.42 + melt * 0.25 + sig * 0.30 + listenBlend * 0.14 + (isKnead || isGroom || isPawClap ? 0.32 : 0), 0.32, 0.90);
    }

    // Mouth
    const mouthOpen = clamp(Math.max(level * 0.36 * listenBlend, state.mouthExtra || 0, stretchUp * 0.85), 0, 1);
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

    // Hind paws
    poseFeet(this.hindPaws, state, now);

    // Collar + charm / scarf / cloud mane
    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    b.poseCollar(this.collarGroup);
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.catRoot.position.x = this.mouseShift * 0.20;
    this.catRoot.position.y = pounceHop * 0.24 + listenDone * 0.08;
    this.catRoot.position.z = this.deskShift * 0.12 + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.shadow.position.set(this.catRoot.position.x, 0.004, this.catRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, this.catRoot.position.y) * 0.65, 0.66, 1.12));
    this.catRoot.updateMatrixWorld(true);

    // Arms & Paws
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const waving = (byeWave > 0.1 || sig > 0.1) && i === 1 && !useKey && !useMouse && privacy < 0.5 && !dragging;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isStretch || isKnead || isPawClap || isPounce || (i === 1 && (isGroom || isWipe));
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !waving && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.26, 0.05, this._surfaceZ(s * 0.26, 0.05) + 0.085);
        this.headMount.localToWorld(sp.target);
        this.catRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.catRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.42, 0.90, 0.52), tmpTarget, chaseSwat);
      } else if (isGroom && i === 1) {
        sp.target.set(
          0.24 + Math.sin(trickTime * 11) * 0.055 * tenv,
          CAT_HEAD_CY - 0.04 + Math.cos(trickTime * 11) * 0.05 * tenv,
          0.56,
        );
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, CAT_HEAD_CY + 0.24, 0.64);
      } else if (isStretch) {
        sp.target.set(s * 0.34, 0.40 + stretchUp * 0.28, 0.66 * stretchDown + 0.59 * (1 - stretchDown));
      } else if (isKnead) {
        const push = Math.sin(trickTime * 7.5 + i * Math.PI);
        sp.target.set(s * 0.24, 0.30 + push * 0.09 * tenv, 0.72 + Math.max(0, push) * 0.08 * tenv);
      } else if (isPawClap) {
        const lift = Math.max(0, Math.sin(trickTime * 11 + i * Math.PI)) * tenv;
        const clap = Math.sin(trickTime * 11) * tenv;
        sp.target.set(s * (0.28 + 0.08 * Math.abs(clap)), 0.86 + lift * 0.28, 0.56);
      } else if (isPounce) {
        if (tu < 0.58) {
          sp.target.set(s * 0.44 + pounceWiggle * 0.05, 0.24, 0.72);
        } else {
          sp.target.set(s * 0.42, 0.82 + pounceHop * 0.34, 0.66);
        }
      } else if (waving) {
        const waveOsc = sig > 0.1 ? Math.sin(sigT * 10.5) * 0.13 * sig : Math.sin(now * 12) * 0.12;
        sp.target.set(0.66, CAT_HEAD_CY + 0.06 + waveOsc, 0.42);
      } else if (dragging) {
        sp.target.set(s * 0.54 + state.swing * 0.48, 0.04 + Math.sin(now * 3 + i) * 0.016, 0.32);
      } else if (useMouse) {
        this.catRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.085, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.catRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.085), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.34, 0.28, 0.62);
      } else if (listening && i === 1) {
        if (listenDone > 0.25) sp.target.set(0.64, CAT_HEAD_CY + 0.10, 0.42);
        else sp.target.set(0.52, CAT_HEAD_CY + 0.08 + level * 0.07 + listenLoud * 0.05, 0.44);
      } else if (listening && i === 0) {
        sp.target.set(-0.26, 0.66 + level * 0.04, 0.56);
      } else {
        sp.target.set(s * 0.34, 0.34 - (isSleep ? 0.055 : 0) + breath * 0.009, 0.59);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && sig < 0.05 && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.34 + lean * 0.18, 0.64 - squash * 0.06, 0.22);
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

    // Tail
    const tailFreq = 2.6 + (listenBlend * level * 3.2) + (happy * 3.2) + (sig * 3.5) + (isPawClap ? 4.5 : 0) + typingCombo * 3.2 + (hwMode === 'media' ? 2.6 : 0);
    this.tailPhase += dt * tailFreq * (1 - b.loaf * 0.72);
    const sway = Math.sin(this.tailPhase) * (0.22 + happy * 0.22 + sig * 0.18 + level * 0.16 + typingCombo * 0.12 + (hwMode === 'media' ? 0.14 : 0))
      + pounceWiggle * 0.48;
    const curl = Math.cos(this.tailPhase * 0.65) * 0.14;
    const t0 = new THREE.Vector3(0.36, 0.22, -0.32);
    const t1 = new THREE.Vector3(0.72 + sway * 0.16, 0.24, -0.32);
    const t2 = new THREE.Vector3(1.02 + sway * 0.30 - stretchDown * 0.28, 0.88 + curl * 0.16 + stretchDown * 0.26, -0.24);
    const t3 = new THREE.Vector3(0.82 + sway * 0.38 - stretchDown * 0.38 + Math.sin(now * 28) * 0.03 * stretchDown, 1.18 + Math.abs(sway) * 0.08 + stretchDown * 0.34, -0.14 + curl * 0.18);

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
          return mix(0.088, 0.162, smoothstep(0.0, 0.62, t)) * Math.sqrt(1 - clamp((t - 0.82) / 0.18, 0, 1) ** 2);
        }
        return mix(0.135, 0.10, t) * Math.sqrt(1 - clamp((t - 0.88) / 0.12, 0, 1) ** 2);
      },
    );
  }
}
