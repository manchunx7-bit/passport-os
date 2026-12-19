/**
 * RedPanda3D — MoMeow-craft Chibi Red Panda ("团团"):
 * - Seamless plump mochi-pear silhouette + sculpted cheek fluff + plush rounded ears
 * - Iconic GLSL markings: espresso lower belly, warm cinnamon coat, white eyebrow teardrops,
 *   plump white muzzle & cheek flares, curved dark-russet tear stripes
 * - Oversized sweeping ringed plush tail curling visibly around the right side (+X)
 * - 4 skins: 'maple' (枫糖红), 'cream' (焦糖奶), 'matcha' (竹影茶), 'berry' (莓果棕)
 * - 3 tricks: 'threat' (举爪卖萌), 'hug_tail' (抱大尾巴), 'munch_leaf' (啃小竹叶)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  MOCHI_BODY_H,
  MOCHI_HEAD_CY,
  PlushFurSystem,
  addHangingLeg,
  buildAcornCap,
  buildBambooSprout,
  buildCheekTuftsGeo,
  buildDaintyBow,
  buildEarLathe,
  buildGoldBell,
  buildMiniKerchief,
  buildMiniStrawberry,
  buildMochiPearBody,
  buildPearlDrop,
  buildSlimCollar,
  buildStarCharm,
  buildStripedScarf,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushPawGeo,
  deformMochiPearBody,
  makeCurvedFacePatchGeo,
  makeSoftBlushTexture,
  poseFeet,
} from './pet_plush.js';
import { Spring1D, Spring3D, TaperTube3D, approach, clamp, mix, smoothstep } from './pet_props.js';

const REDPANDA_Z_SCALE = 0.84;

const REDPANDA_PEAR_PTS = [
  [0.0, 0.0],
  [0.48, 0.008],
  [0.64, 0.07],
  [0.77, 0.21],
  [0.81, 0.45], // plump chubby tummy
  [0.76, 0.70],
  [0.67, 0.94],
  [0.60, 1.14],
  [0.58, 1.32],
  [0.69, 1.50], // fluffy round red-panda cheeks
  [0.64, 1.69],
  [0.53, 1.87],
  [0.35, 1.948],
  [0.0, MOCHI_BODY_H],
];

export const REDPANDA_SKIN_PRESETS = {
  maple: {
    fur: '#C85A32',
    point: '#3D231A',
    light: '#FFF8EC',
    earInner: '#8F584A',
    paw: '#3D231A',
    eyeTop: '#7B3C12',
    eyeBottom: '#F6B95E',
    collar: '#4E8F4E',
    isDark: 0.0,
    plushAmt: 0.68,
    headProp: 'bamboo',
    neckStyle: 'collar',
    charm: 'bell',
  },
  cream: {
    fur: '#DC965A',
    point: '#6A432B',
    light: '#FFFBF2',
    earInner: '#C48A78',
    paw: '#6A432B',
    eyeTop: '#8C5218',
    eyeBottom: '#FFD97E',
    collar: '#C96D5B',
    isDark: 0.0,
    plushAmt: 0.70,
    headProp: 'acorn',
    neckStyle: 'bow',
    charm: 'pearl',
  },
  matcha: {
    fur: '#88A97C',
    point: '#3B4D38',
    light: '#FBFDF8',
    earInner: '#7D8E78',
    paw: '#3B4D38',
    eyeTop: '#2E6E4E',
    eyeBottom: '#A6F0BE',
    collar: '#D9534F',
    isDark: 0.0,
    plushAmt: 0.68,
    headProp: 'bamboo',
    neckStyle: 'kerchief',
    charm: 'bell',
  },
  berry: {
    fur: '#9D5763',
    point: '#3E2028',
    light: '#FFF5F7',
    earInner: '#B47B86',
    paw: '#3E2028',
    eyeTop: '#823656',
    eyeBottom: '#FFAEC9',
    collar: '#D86A80',
    isDark: 0.0,
    plushAmt: 0.68,
    headProp: 'strawberry',
    neckStyle: 'bow',
    charm: 'star',
  },
};

export class RedPanda3D {
  constructor() {
    this.id = 'redpanda';
    this.root = new THREE.Group();
    this.pandaRoot = new THREE.Group();
    this.pandaRoot.scale.setScalar(0.92);
    this.root.add(this.pandaRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    this.furSystem = new PlushFurSystem();
    const p0 = REDPANDA_SKIN_PRESETS.maple;
    this.uniforms = {
      ...this.furSystem.uniforms,
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 0 },
      uPupilCol: { value: new THREE.Color('#1B110E') },
      uLashCol: { value: new THREE.Color('#2D1B14') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.48, 0.54) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uCatchlightStyle: { value: 2.0 },
      uLimbalAmt: { value: 0.18 },
      uEyeliner: { value: 0.0 },
    };

    this.shadow = createContactShadow(2.22, 1.72, 0.72);
    this.root.add(this.shadow);

    // 1) Plump mochi-pear body
    const { bodyGeo, bodyRest, bodyNormalRest, radiusAtY, surfaceZ } = buildMochiPearBody(REDPANDA_PEAR_PTS, REDPANDA_Z_SCALE);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.bodyNormalRest = bodyNormalRest;
    this._surfaceZ = (x, y) => surfaceZ(x, y, MOCHI_HEAD_CY);

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.furSystem.createMaterial('CAT_BODY'));
    this.bodyMesh.frustumCulled = false;
    this.pandaRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const bellyHit = new THREE.Mesh(new THREE.SphereGeometry(0.44, 10, 8), invMat);
    bellyHit.position.set(0, 0.56, 0.44);
    this.pandaRoot.add(bellyHit);
    this._regHit(bellyHit, 'belly');

    // 2) Plump dark-espresso hind paws
    const pawMat = this.furSystem.createMaterial('PAW');
    const footGeo = createPlushPawGeo();
    this.feet = [];
    for (const s of [-1, 1]) {
      const f = new THREE.Mesh(footGeo, pawMat);
      f.scale.set(0.195, 0.11, 0.18);
      const bx = s * 0.46;
      const by = 0.068;
      const bz = 0.36;
      f.position.set(bx, by, bz);
      f.rotation.y = s * 0.28;
      this.pandaRoot.add(f);
      this.feet.push({ mesh: f, bx, by, bz });
      addHangingLeg(this.pandaRoot, this.furSystem.createMaterial('PAW'), this.feet[this.feet.length - 1]);
      this._regHit(f, 'body');
    }

    // 3) Giant fluffy ringed tail curling visibly around the right side (+X), with closed rounded tip
    this.tailTube = new TaperTube3D(32, 18, this.furSystem.createMaterial('TAIL'), 0);
    this.tailTipCap = new THREE.Mesh(
      new THREE.SphereGeometry(1, 16, 12),
      this.furSystem.createMaterial('PAW'),
    );
    this.tailPivot = new THREE.Group();
    this.tailPivot.position.set(0.26, 0.34, -0.34);
    this.tailPivot.add(this.tailTube.mesh, this.tailTipCap);
    this.pandaRoot.add(this.tailPivot);
    this._regHit(this.tailTube.mesh, 'tail');
    this._regHit(this.tailTipCap, 'tail');

    // 4) Neckwear: collar / dainty bow / kerchief + charms (bell / pearl / star)
    this.collarY = 1.18;
    const neckR = radiusAtY(this.collarY);
    this.collarGroup = new THREE.Group();
    this.collarGroup.position.y = this.collarY;
    const { band, mat: collarMat } = buildSlimCollar(neckR, REDPANDA_Z_SCALE, p0.collar, 0.024);
    this.collarMat = collarMat;
    this.collarBandMesh = band.mesh;
    this.collarGroup.add(this.collarBandMesh);

    const { group: bowGroup } = buildDaintyBow('#D86A80', '#FFA8B8');
    this.bowGroup = bowGroup;
    this.bowGroup.position.set(0, -0.02, (neckR + 0.055) * REDPANDA_Z_SCALE);
    this.bowGroup.scale.setScalar(0.95);
    this.collarGroup.add(this.bowGroup);

    this.kerchiefGroup = buildMiniKerchief(neckR, REDPANDA_Z_SCALE, '#D9534F', '#FFF6E5');
    this.kerchiefGroup.position.y = -0.02;
    this.collarGroup.add(this.kerchiefGroup);

    this.scarfMaple = buildStripedScarf(neckR, REDPANDA_Z_SCALE, '#3F7E4C', '#FFF7E8');
    this.scarfMaple.position.y = -0.022;
    this.collarGroup.add(this.scarfMaple);

    this.scarfCream = buildStripedScarf(neckR, REDPANDA_Z_SCALE, '#B86B42', '#FFF8EC');
    this.scarfCream.position.y = -0.022;
    this.collarGroup.add(this.scarfCream);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.028, (neckR + 0.056) * REDPANDA_Z_SCALE);
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.pearlGroup = buildPearlDrop();
    this.pearlGroup.position.set(0, -0.014, 0.036);
    const { group: starGroup, starMat } = buildStarCharm('#FFE078', '#C6952E');
    this.starGroup = starGroup;
    this.starMat = starMat;
    this.pendantPivot.add(this.bellGroup, this.pearlGroup, this.starGroup);
    this.collarGroup.add(this.pendantPivot);
    this.pandaRoot.add(this.collarGroup);

    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    charmHit.position.set(0, -0.04, 0.03);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    // 5) Head mount + cheek tufts + rounded ears + crown accessories (hidden under headphones)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, MOCHI_HEAD_CY, 0);
    this.pandaRoot.add(this.headMount);

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, 0.03, 0.02);
    this.accessoryMount.scale.set(1.10, 1.04, 1.08);
    this.headMount.add(this.accessoryMount);

    this.cheekTuftsMesh = new THREE.Mesh(
      buildCheekTuftsGeo(MOCHI_HEAD_CY, 1.04, 0.70),
      this.furSystem.createMaterial('CAT_BODY'),
    );
    this.headMount.add(this.cheekTuftsMesh);

    this.bambooGroup = buildBambooSprout();
    this.bambooGroup.position.set(0.02, 0.422, 0.02);
    this.bambooGroup.rotation.set(0.05, 0.12, -0.10);
    this.bambooGroup.scale.setScalar(1.15);
    this.headMount.add(this.bambooGroup);
    const bambooHit = new THREE.Mesh(new THREE.SphereGeometry(0.18, 8, 8), invMat);
    bambooHit.position.set(0, 0.14, 0);
    this.bambooGroup.add(bambooHit);
    this._regHit(bambooHit, 'head_prop');

    this.acornGroup = buildAcornCap();
    this.acornGroup.position.set(0.04, 0.420, 0.02);
    this.acornGroup.rotation.set(0.06, 0, -0.18);
    this.acornGroup.scale.setScalar(1.12);
    this.acornGroup.visible = false;
    this.headMount.add(this.acornGroup);
    const acornHit = new THREE.Mesh(new THREE.SphereGeometry(0.18, 8, 8), invMat);
    acornHit.position.set(0, 0.06, 0);
    this.acornGroup.add(acornHit);
    this._regHit(acornHit, 'head_prop');

    this.strawberryGroup = buildMiniStrawberry();
    this.strawberryGroup.position.set(0.08, 0.435, 0.05);
    this.strawberryGroup.rotation.set(0.06, 0.10, -0.18);
    this.strawberryGroup.scale.setScalar(1.06);
    this.strawberryGroup.visible = false;
    this.headMount.add(this.strawberryGroup);
    const strawHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    strawHit.position.set(0, 0.05, 0);
    this.strawberryGroup.add(strawHit);
    this._regHit(strawHit, 'head_prop');

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.58, 12, 10), invMat);
    headHit.position.set(0, 0.14, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.30);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // Plush rounded semi-circle Red Panda ears
    this.ears = [];
    const earGeo = buildEarLathe('redpanda');
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.43, 0.27, -0.01);
      g.rotation.set(-0.04, 0, -s * 0.36);
      const earMesh = new THREE.Mesh(earGeo, this.furSystem.createMaterial('EAR', s));
      earMesh.scale.set(1.02, 1.0, 0.56);
      g.add(earMesh);
      this.headMount.add(g);
      this.ears.push({ group: g, s, spring: new Spring1D(0, 6.2, 0.42) });
      this._regHit(earMesh, 'head');
    }

    // 6) MoMeow 5-layer glassy cabochon eyes + blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2D1B14' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('250, 134, 152'),
      transparent: true,
      depthWrite: false,
      opacity: 0.48,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.242;
      const ly = 0.072;
      const eyeGeo = makeCurvedFacePatchGeo(surfaceZ, lx, ly, 0.148, 0.146, 0.018, 20, MOCHI_HEAD_CY);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.90], tilt: 0.0, refined: false, eyeliner: 0.0 });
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

      const blushGeo = makeCurvedFacePatchGeo(surfaceZ, lx + s * 0.112, ly - 0.130, 0.110, 0.052, 0.014, 8, MOCHI_HEAD_CY);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 7) Cute glossy obsidian rounded nose + sculpted 'w' mouth + pink tongue
    const noseMat = new THREE.MeshPhysicalMaterial({ color: '#261816', roughness: 0.16, clearcoat: 0.9, clearcoatRoughness: 0.12 });
    this.nose = new THREE.Mesh(new THREE.SphereGeometry(0.054, 16, 12), noseMat);
    this.nose.scale.set(1.18, 0.78, 0.85);
    const ny = -0.028;
    this.nose.position.set(0, ny, this._surfaceZ(0, ny) + 0.036);
    this.nose.renderOrder = 13;
    this.headMount.add(this.nose);
    this._regHit(this.nose, 'nose');

    const mouthMat = new THREE.MeshBasicMaterial({ color: '#3B211A' });
    this.mouthLines = [];
    for (const s of [-1, 1]) {
      const mLine = new TaperTube3D(10, 5, mouthMat, 12);
      mLine.update(
        (t, out) => {
          const x = s * t * 0.078;
          const y = -0.088 - Math.sin(t * Math.PI) * 0.030 + t * 0.014;
          out.set(x, y, this._surfaceZ(x, y) + 0.026);
        },
        (t) => mix(0.011, 0.008, t),
      );
      this.headMount.add(mLine.mesh);
      this.mouthLines.push(mLine.mesh);
    }
    this.tongue = new THREE.Mesh(
      new THREE.SphereGeometry(0.044, 12, 10),
      new THREE.MeshStandardMaterial({ color: '#F07F92', roughness: 0.40 }),
    );
    this.tongue.scale.set(0.95, 1.15, 0.45);
    this.tongue.position.set(0, -0.118, this._surfaceZ(0, -0.118) + 0.024);
    this.tongue.renderOrder = 11;
    this.tongue.visible = false;
    this.headMount.add(this.tongue);

    // 8) Plump dark-espresso arms + plush paws
    this.arms = [];
    this.pawPads = [];
    this.pawSprings = [
      new Spring3D(-0.62, 0.56, 0.30, 6.8, 0.66),
      new Spring3D(0.62, 0.56, 0.30, 6.8, 0.66),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    this.mouseShift = 0;
    this.deskShift = 0;
    const beanMat = new THREE.MeshStandardMaterial({ color: '#F6BAC4', roughness: 0.50 });
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(22, 14, this.furSystem.createMaterial('ARM', s), 0);
      const pad = new THREE.Mesh(footGeo, pawMat);
      pad.scale.set(0.125, 0.102, 0.118);
      // Soft pink inner paw-pad cushion & toe dots so dark paws read clearly against dark tummy
      const cushion = new THREE.Mesh(new THREE.SphereGeometry(0.32, 10, 8), beanMat);
      cushion.scale.set(1.05, 0.72, 0.40);
      cushion.position.set(0, -0.06, 0.86);
      pad.add(cushion);
      for (const [tx, ty] of [[-0.28, 0.24], [0, 0.34], [0.28, 0.24]]) {
        const toe = new THREE.Mesh(new THREE.SphereGeometry(0.14, 8, 6), beanMat);
        toe.scale.set(1.0, 1.0, 0.45);
        toe.position.set(tx, ty, 0.88);
        pad.add(toe);
      }
      this.pandaRoot.add(armTube.mesh, pad);
      this.arms.push(armTube);
      this.pawPads.push(pad);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pad, 'body');
    }

    // Small bamboo leaf snack prop held during 'munch_leaf' trick
    const leafShape = new THREE.Shape();
    leafShape.moveTo(0, 0);
    leafShape.quadraticCurveTo(0.16, 0.10, 0.36, 0.015);
    leafShape.quadraticCurveTo(0.16, -0.088, 0, 0);
    const leafGeo = new THREE.ExtrudeGeometry(leafShape, { depth: 0.014, bevelEnabled: true, bevelThickness: 0.004, bevelSize: 0.004, bevelSegments: 2 });
    this.snackLeaf = new THREE.Mesh(
      leafGeo,
      new THREE.MeshStandardMaterial({ color: '#6BCB56', roughness: 0.36, side: THREE.DoubleSide }),
    );
    this.snackLeaf.scale.setScalar(1.45);
    this.snackLeaf.visible = false;
    this.pandaRoot.add(this.snackLeaf);

    this.leanSpring = new Spring1D(0, 3.8, 0.68);
    this.tiltSpring = new Spring1D(0, 3.4, 0.64);
    this.nodSpring = new Spring1D(0, 4.8, 0.54);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.pendantSwing = new Spring1D(0, 3.8, 0.34);
    this.headPropSpring = new Spring1D(0, 6.2, 0.24);
    this.tmpVec = new THREE.Vector3();
    this._headProp = 'bamboo';
    this._skinId = 'maple';
    this.setSkin('maple');
  }

  setSkin(skinId) {
    const p = REDPANDA_SKIN_PRESETS[skinId] || REDPANDA_SKIN_PRESETS.maple;
    this._skinId = REDPANDA_SKIN_PRESETS[skinId] ? skinId : 'maple';
    const u = this.uniforms;
    u.uSpecies.value = 4.0;
    u.uFur.value.set(p.fur);
    u.uPoint.value.set(p.point);
    u.uLight.value.set(p.light);
    u.uEarInner.value.set(p.earInner);
    u.uEarOuter.value.set(p.point);
    u.uEarOuterAmt.value = 0.25;
    u.uEarTipAmt.value = 0.0;
    u.uPawColor.value.set(p.paw);
    u.uCalico.value = 0.0;
    u.uPoints.value = 0.0;
    u.uMuzzle.value = 0.0;
    u.uBib.value = 0.0;
    u.uTuxedo.value = 0.0;
    u.uStripes.value = 0.0;
    u.uTailStripes.value = 1.0;
    u.uTailTipAmt.value = 0.0;
    u.uIsDark.value = p.isDark;
    u.uInnerAmt.value = 0.72;
    u.uPlushAmt.value = p.plushAmt;
    u.uPlushSilver.value = 0.38;
    u.uPlushGhost.value = 0.0;

    u.uEyeTop.value.set(p.eyeTop);
    u.uEyeBottom.value.set(p.eyeBottom);
    u.uEyeTopR.value.set(p.eyeTop);
    u.uEyeBottomR.value.set(p.eyeBottom);

    this.collarMat.color.set(p.collar);
    this.collarBandMesh.visible = p.neckStyle === 'bow';
    this.bowGroup.visible = p.neckStyle === 'bow';
    this.kerchiefGroup.visible = p.neckStyle === 'kerchief';
    this.scarfMaple.visible = this._skinId === 'maple';
    this.scarfCream.visible = this._skinId === 'cream';
    this.bellGroup.visible = p.charm === 'bell';
    this.pearlGroup.visible = p.charm === 'pearl';
    this.starGroup.visible = p.charm === 'star';

    this._headProp = p.headProp;
    this.bambooGroup.visible = p.headProp === 'bamboo';
    this.acornGroup.visible = p.headProp === 'acorn';
    this.strawberryGroup.visible = p.headProp === 'strawberry';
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
    this.triggerNod(0.24);
  }

  pokeCharm() {
    this.pendantSwing.v = clamp(this.pendantSwing.v + (Math.random() > 0.5 ? 5.6 : -5.6), -7, 7);
  }

  strikePaw(pawIdx, worldTarget) {
    const sp = this.pawSprings[pawIdx];
    this.pandaRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.56, MOCHI_HEAD_CY + 0.58, 0.2);
    this.pandaRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.075, 0.56);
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
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.22, sigT) * (1 - smoothstep(1.7, 2.2, sigT)) : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isThreat = (trick === 'threat' && tu >= 0) || sig > 0.05;
    const isHugTail = trick === 'hug_tail' && tu >= 0;
    const isMunch = trick === 'munch_leaf' && tu >= 0;
    const isRollSway = trick === 'somersault_sway' && tu >= 0;
    const isPawCheer = trick === 'paw_drum_cheer' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const threatWiggle = isThreat ? Math.sin((sig > 0.05 ? sigT : trickTime) * 10.5) * (sig > 0.05 ? sig : tenv) : 0;
    const threatLift = isThreat ? (sig > 0.05 ? sig : tenv) * 0.10 : 0;
    const rollWave = isRollSway ? Math.sin(trickTime * 6.4) * tenv : 0;
    const cheerHop = isPawCheer ? Math.abs(Math.sin(trickTime * 10)) * 0.11 * tenv : 0;

    const targetLean = (listenBlend * 0.06) + (typingBlend * 0.06) + typingCombo * 0.07
      + (mousing ? 0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32) + threatWiggle * 0.05;
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09
      + (listenBlend * -0.11 - listenPause * 0.12) + (curious * 0.16) + (mousing ? -0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12)
      + threatWiggle * 0.14 + (isHugTail ? -0.10 * tenv : 0) + (isMunch ? Math.sin(trickTime * 11) * 0.04 * tenv : 0)
      + (isPawCheer ? Math.sin(trickTime * 5) * 0.10 * tenv : 0);
    const targetSquash = state.landing * 0.17 + state.stroke * 0.06 + melt * 0.11
      + (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.06) + (breath * 0.015) - listenLoud * 0.06 - listenDone * 0.08
      - threatLift * 0.8 + (isHugTail ? 0.05 * tenv : 0) + (isRollSway ? 0.14 * tenv : 0) - cheerHop * 0.45;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(
      state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05
      + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0) + (isMunch ? Math.sin(trickTime * 14) * 0.05 * tenv : 0),
      dt,
    ), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    this.headMount.position.set(lean * 0.35, MOCHI_HEAD_CY * (1 - squash * 0.16) + nod * 0.10 + threatLift * 0.55 - melt * 0.05, typingBlend * 0.06);
    this.headMount.rotation.set(
      typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.4 + (isHugTail ? 0.08 * tenv : 0),
      lookX * 0.15 + (isHugTail ? 0.06 * tenv : 0),
      tilt,
    );
    const b = state.behavior;
    b.poseHead(this.headMount, this.pandaRoot, lean, squash, typingBlend, nod);
    this.headMount.updateMatrix();
    this.headMount.updateMatrixWorld(true);

    deformMochiPearBody({
      bodyGeo: this.bodyGeo,
      bodyRest: this.bodyRest,
      bodyNormalRest: this.bodyNormalRest,
      headCy: MOCHI_HEAD_CY,
      neckY: 1.14,
      lift: state.lift,
      crouch: b.drop,
      swing: state.swing,
      lean,
      squash,
      puff: puff + (isThreat ? 0.16 * (sig > 0.05 ? sig : tenv) : 0),
      breath,
      typingBlend,
      nod,
      headMatrix: this.headMount.matrix,
      headQuat: this.headMount.quaternion,
      tmpVec: this.tmpVec,
    });

    // Ears
    for (const ear of this.ears) {
      const targetRot = -ear.s * 0.36 + ear.s * (state.stroke * 0.16 + angry * 0.18 + (isThreat ? -0.14 : 0) - curious * 0.06);
      ear.group.rotation.z = ear.spring.step(targetRot, dt);
    }

    // Head props auto-hidden under headphones
    const showProp = hwMode !== 'media';
    this.bambooGroup.visible = this._headProp === 'bamboo' && showProp;
    this.acornGroup.visible = this._headProp === 'acorn' && showProp;
    this.strawberryGroup.visible = this._headProp === 'strawberry' && showProp;
    if (this.bambooGroup.visible) {
      this.bambooGroup.rotation.z = -0.10 - tilt * 0.25 + hpS * 0.10;
      this.bambooGroup.position.y = 0.422 + Math.abs(hpS) * 0.012;
    }
    if (this.acornGroup.visible) {
      this.acornGroup.rotation.z = -0.18 - tilt * 0.22 + hpS * 0.09;
      this.acornGroup.position.y = 0.420 + Math.abs(hpS) * 0.010;
    }
    if (this.strawberryGroup.visible) {
      this.strawberryGroup.rotation.z = -0.18 - tilt * 0.22 + hpS * 0.09;
      this.strawberryGroup.position.y = 0.435 + Math.abs(hpS) * 0.010;
    }

    // Giant ringed tail curving warmly upward on the right side (+X), hugging forward during 'hug_tail'
    const hug = isHugTail ? tenv : (isRollSway ? 0.55 * tenv : 0);
    const wagRate = 3.2 + happy * 4.5 + typingCombo * 3.8 + (isThreat ? 3.5 : 0) + (isPawCheer ? 7.0 : 0) + listenBlend * (2.5 + level * 4.0);
    const wag = Math.sin(now * wagRate) * (0.08 + happy * 0.10 + typingCombo * 0.08);
    const tailPoint = (t, out) => {
      // Proud oversized sweeping S-upward striped tail framing the silhouette
      const bx = mix(0.16, 1.04, Math.pow(t, 0.76)) + Math.sin(t * Math.PI) * 0.07;
      const by = mix(-0.06, 0.80, t) - Math.sin(t * Math.PI) * 0.14;
      const bz = mix(-0.04, 0.44, t) + wag * t * 0.48;
      // Hug pose curls tail right across front lower belly (clears keyboard)
      const hx = mix(0.12, -0.36, t) + Math.sin(t * Math.PI) * 0.42;
      const hy = mix(0.08, 0.38, t) + Math.sin(t * Math.PI) * 0.10;
      const hz = mix(0.20, 0.86, Math.pow(t, 0.72));
      out.set(mix(bx, hx, hug), mix(by, hy, hug), mix(bz, hz, hug));
      return out;
    };
    const tailRadius = (t) => {
      const cap = Math.sqrt(Math.max(0.02, 1 - Math.pow(clamp((t - 0.80) / 0.20, 0, 1), 2)));
      const body = (0.110 + 0.156 * Math.sin(Math.pow(t, 0.78) * Math.PI * 0.86));
      return body * cap;
    };
    this.tailTube.update(tailPoint, tailRadius);
    const tipPos = tailPoint(0.95, this.tmpVec);
    this.tailTipCap.position.copy(tipPos);
    this.tailTipCap.scale.setScalar(0.125);

    // Eyes & expression
    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || isHugTail || isMunch || isRollSway || isPawCheer || listenDone > 0.25) && dizzy < 0.2;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;
    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, isThreat ? 0.35 : 0, listenLoud * 0.65);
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
      eye.blush.material.opacity = clamp(0.36 + happy * 0.40 + melt * 0.26 + (isThreat ? 0.24 : 0) + (isHugTail ? 0.28 : 0), 0.24, 0.90);
    }

    const mouthActive = (listenBlend * level > 0.48) || state.mouthExtra > 0.15 || happy > 0.45 || state.laugh > 0.2 || isMunch || isThreat || isRollSway || isPawCheer;
    this.tongue.visible = mouthActive;
    const chewBob = isMunch ? Math.abs(Math.sin(trickTime * 15)) * 0.025 : 0;
    this.tongue.position.y = -0.114 - chewBob - Math.min(0.022, (state.mouthExtra || 0) * 0.03);

    poseFeet(this.feet, state, now, threatLift * 0.35);

    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    b.poseCollar(this.collarGroup);
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14 + threatWiggle * 0.16, -0.55, 0.55), dt);

    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    this.pandaRoot.position.x = this.mouseShift * 0.20 - rollWave * 0.20;
    this.pandaRoot.position.y = cheerHop + listenDone * 0.08;
    this.pandaRoot.position.z = this.deskShift * 0.12 - (isRollSway ? 0.06 * tenv : 0) + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.pandaRoot.rotation.z = isRollSway ? rollWave * 0.28 : 0;
    this.shadow.position.set(this.pandaRoot.position.x, 0.004, this.pandaRoot.position.z);
    this.shadow.scale.setScalar(clamp(1.0 - Math.max(0, this.pandaRoot.position.y) * 0.65, 0.66, 1.12));
    this.pandaRoot.updateMatrixWorld(true);

    // Arms & paws
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isThreat || isHugTail || isRollSway || isPawCheer || (isMunch && i === 1) || (isWipe && i === 1);
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);

      if (privacy > 0.5) {
        sp.target.set(s * 0.18, 0.12, this._surfaceZ(s * 0.18, 0.12) + 0.10);
        this.headMount.localToWorld(sp.target);
        this.pandaRoot.worldToLocal(sp.target);
      } else if (swatting) {
        this.pandaRoot.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.56, 0.90, 0.45), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, MOCHI_HEAD_CY + 0.24, 0.64);
      } else if (isThreat) {
        const upAmt = sig > 0.05 ? sig : tenv;
        sp.target.set(s * (0.76 + threatWiggle * s * 0.06), 1.48 + upAmt * 0.40 + Math.sin((sig > 0.05 ? sigT : trickTime) * 14 + i) * 0.06, 0.42);
      } else if (isHugTail) {
        sp.target.set(s * 0.26, 0.62 + Math.sin(trickTime * 6) * 0.02, 0.76);
      } else if (isRollSway) {
        sp.target.set(s * 0.28, 0.56, 0.64);
      } else if (isPawCheer) {
        const pump = Math.max(0, Math.sin(trickTime * 10 + i * Math.PI)) * tenv;
        sp.target.set(s * 0.64, 1.12 + pump * 0.48, 0.46);
      } else if (isMunch && i === 1) {
        sp.target.set(0.18, 1.38 + Math.sin(trickTime * 15) * 0.04, 0.58);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.84, 1.30 + Math.sin(now * 12) * 0.16, 0.36);
      } else if (dragging) {
        sp.target.set(s * 0.70 + state.swing * 0.48, 0.14 + Math.sin(now * 3 + i) * 0.016, 0.28);
      } else if (useMouse) {
        this.pandaRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.068, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.pandaRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.068), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.40, 0.30, 0.58);
      } else if (listening) {
        if (listenDone > 0.25) sp.target.set(s * 0.58, 1.18, 0.46);
        else sp.target.set(s * 0.28, 0.76 + level * 0.07 + listenLoud * 0.24, 0.62);
      } else {
        sp.target.set(s * (0.58 + happy * 0.06), 0.56 + breath * 0.015 + Math.abs(happy * Math.sin(now * 10)) * 0.10, 0.38);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.40 + lean * 0.18, 0.68 - squash * 0.06, 0.22);
      shoulder.x += state.lift * (s * 0.09 + state.swing * 0.14);
      shoulder.y -= state.lift * 0.08 + b.drop * 0.62;
      const tip = this.tmpVec.subVectors(pawLocal, shoulder).normalize().multiplyScalar(0.04).add(pawLocal);
      const armLen = shoulder.distanceTo(pawLocal);
      const lenSlim = clamp(0.60 / Math.max(0.46, armLen), 0.88, 1.0);
      const c1 = new THREE.Vector3().lerpVectors(shoulder, tip, 0.40).add(new THREE.Vector3(s * 0.06, 0.02, 0.07));
      const c2 = new THREE.Vector3().lerpVectors(shoulder, tip, 0.75).add(new THREE.Vector3(s * 0.025, 0.0, 0.03));

      this.arms[i].update(
        (u, out) => {
          const m = 1 - u;
          const m2 = m * m;
          const u2 = u * u;
          out.set(
            m2 * m * shoulder.x + 3 * m2 * u * c1.x + 3 * m * u2 * c2.x + u2 * u * tip.x,
            m2 * m * shoulder.y + 3 * m2 * u * c1.y + 3 * m * u2 * c2.y + u2 * u * tip.y,
            m2 * m * shoulder.z + 3 * m2 * u * c1.z + 3 * m * u2 * c2.z + u2 * u * tip.z,
          );
        },
        (u) => mix(0.142, 0.110, u) * lenSlim,
      );
      this.pawPads[i].position.copy(pawLocal);
      const depthComp = clamp(1.0 - Math.max(0, pawLocal.z - 0.54) * 0.16, 0.88, 1.0);
      this.pawPads[i].scale.set(0.126 * depthComp, 0.102 * depthComp, 0.118 * depthComp);

      if (i === 1) {
        this.snackLeaf.visible = isMunch && tenv > 0.15;
        if (this.snackLeaf.visible) {
          this.snackLeaf.position.set(pawLocal.x - 0.15, pawLocal.y + 0.12, pawLocal.z + 0.12);
          this.snackLeaf.rotation.set(0.1, 0.18, 0.48 + Math.sin(trickTime * 15) * 0.14);
        }
      }
    }
  }
}
