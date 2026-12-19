/**
 * JellyGhost3D — MoMeow-craft Luminous Frosted-Jelly Ghost ("云团"):
 * - Smooth parametric dome-to-6-lobe-scalloped-skirt floating body (animated wavy hem, closed underside)
 * - Custom frosted-jelly translucent GLSL shader with dreamy Fresnel rim glow (crisp on light & dark desktops)
 * - Glowing pulsing pastel heart core inside torso (clearly visible during 'phase' trick!)
 * - 2 orbiting mini star-wisps + floating pastel ground shadow
 * - MoMeow 5-layer cabochon eyes + blush + cheeky little pink ghost tongue + stubby translucent jelly arms
 * - 4 skins: 'milk' (奶云白), 'taro' (香芋果冻), 'soda' (苏打薄荷), 'peach' (桃子布丁)
 * - 3 tricks: 'boo' (奶凶吓人), 'phase' (半透明隐身), 'orbit_spin' (漂浮转圈圈)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  buildBotHalo,
  buildCrescentMoon,
  buildDaintyBow,
  buildGoldBell,
  buildMiniAngelWings,
  buildMiniWitchHat,
  buildPearlDrop,
  buildStarCharm,
  createContactShadow,
  createExpressiveEyeMaterial,
  createPlushWingGeo,
  makeSoftBlushTexture,
  posePlushWing,
} from './pet_plush.js';
import { Spring1D, Spring3D, TaperTube3D, approach, clamp, mix, smoothstep } from './pet_props.js';

const GHOST_HEAD_CY = 1.44;

export const GHOST_SKIN_PRESETS = {
  milk: {
    body: '#F6F8FF',
    rim: '#8CB8FF',
    heart: '#FF9EB8',
    wisp: '#FFE38A',
    eyeTop: '#4A5CC4',
    eyeBottom: '#B2DCFF',
    headProp: 'witch_milk',
    charm: 'star',
    charmColor: '#FFE07A',
  },
  taro: {
    body: '#E7D4FF',
    rim: '#FFB6E8',
    heart: '#FF86C4',
    wisp: '#FFD6F4',
    eyeTop: '#7B3EA8',
    eyeBottom: '#EAB6FF',
    headProp: 'witch_taro',
    charm: 'pearl',
    charmColor: '#F3D2FF',
  },
  soda: {
    body: '#C9F6EE',
    rim: '#82EEFF',
    heart: '#FF9BB8',
    wisp: '#FFE985',
    eyeTop: '#1F7A8C',
    eyeBottom: '#A2F5FF',
    headProp: 'halo',
    charm: 'star',
    charmColor: '#FFE680',
  },
  peach: {
    body: '#FFD9E2',
    rim: '#FFE098',
    heart: '#FF6B8A',
    wisp: '#FFF0A8',
    eyeTop: '#A84852',
    eyeBottom: '#FFC8B4',
    headProp: 'bow',
    charm: 'bell',
    charmColor: '#FFD55E',
  },
};

function buildGhostBodyGeo(radialSegs = 56, heightSegs = 32) {
  const positions = [];
  const uvs = [];
  const indices = [];

  for (let iy = 0; iy <= heightSegs; iy++) {
    const v = iy / heightSegs; // 0 = bottom center, 1 = top apex
    for (let ix = 0; ix <= radialSegs; ix++) {
      const u = ix / radialSegs;
      const theta = u * Math.PI * 2;
      let r;
      let y;
      if (v < 0.06) {
        // Soft rounded inward lip curling cleanly at the scalloped hem (NO center-cap X-crease!)
        const t = v / 0.06;
        r = mix(0.68, 0.74, Math.sin(t * Math.PI * 0.5));
        y = mix(0.18, 0.16, t);
      } else if (v < 0.56) {
        // Slightly flared plump jelly skirt transitioning smoothly up to round head
        const t = (v - 0.06) / 0.50;
        const flare = Math.sin(t * Math.PI) * 0.08;
        r = mix(0.74, 0.62, Math.pow(t, 1.35)) + flare;
        y = mix(0.16, 1.24, t);
      } else {
        // Smooth round marshmallow dome crown
        const t = (v - 0.56) / 0.44;
        const ang = t * Math.PI * 0.5;
        r = 0.62 * Math.cos(ang);
        y = 1.24 + 0.56 * Math.sin(ang);
      }
      const x = Math.cos(theta) * r;
      const z = Math.sin(theta) * r * 0.86;
      positions.push(x, y, z);
      uvs.push(u, v);
    }
  }

  const row = radialSegs + 1;
  for (let iy = 0; iy < heightSegs; iy++) {
    for (let ix = 0; ix < radialSegs; ix++) {
      const a = iy * row + ix;
      const b = a + 1;
      const c = a + row;
      const d = c + 1;
      indices.push(a, c, b);
      indices.push(b, c, d);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  geo.setAttribute('rest', geo.attributes.position.clone());
  return geo;
}

function buildHeartGeo() {
  const s = new THREE.Shape();
  s.moveTo(0, -0.14);
  s.bezierCurveTo(0.20, -0.02, 0.20, 0.17, 0.0, 0.075);
  s.bezierCurveTo(-0.20, 0.17, -0.20, -0.02, 0, -0.14);
  const geo = new THREE.ExtrudeGeometry(s, { depth: 0.08, bevelEnabled: true, bevelThickness: 0.035, bevelSize: 0.025, bevelSegments: 3 });
  geo.center();
  return geo;
}

function createJellyMaterial(uniforms) {
  return new THREE.ShaderMaterial({
    transparent: true,
    depthWrite: false,
    side: THREE.FrontSide,
    uniforms: {
      uBody: uniforms.uBody,
      uRim: uniforms.uRim,
      uHeart: uniforms.uHeart,
      uGhostAlpha: uniforms.uGhostAlpha,
    },
    vertexShader: `
      varying vec3 vNormal;
      varying vec3 vViewDir;
      varying vec3 vLocal;
      void main() {
        vLocal = position;
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uBody, uRim, uHeart;
      uniform float uGhostAlpha;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      varying vec3 vLocal;
      void main() {
        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float fres = pow(1.0 - ndv, 2.35);

        float key = clamp(dot(n, normalize(vec3(-0.35, 0.72, 0.62))), 0.0, 1.0);
        float fill = clamp(dot(n, normalize(vec3(0.65, 0.25, 0.55))), 0.0, 1.0);
        float bottomFade = smoothstep(0.05, 0.65, vLocal.y);

        // Soft jelly shading: creamy center + bright rim glow + warm pastel bounce near heart
        vec3 col = uBody * (0.78 + 0.24 * key + 0.12 * fill);
        col = mix(mix(uRim, uBody, 0.32), col, bottomFade);
        col += uRim * fres * 0.62;
        // Subtle specular jelly shine on upper-left dome
        vec3 h = normalize(normalize(vec3(-0.38, 0.70, 0.68)) + v);
        float spec = pow(clamp(dot(n, h), 0.0, 1.0), 32.0);
        col += vec3(1.0) * spec * 0.36;

        // Always high enough alpha at rim & rest center so visible on white AND black desktops
        float centerAlpha = mix(0.84, 0.96, fres);
        float a = clamp(centerAlpha * uGhostAlpha, 0.16, 0.98);
        gl_FragColor = vec4(col, a);
      }
    `,
  });
}

export class JellyGhost3D {
  constructor() {
    this.id = 'ghost';
    this.root = new THREE.Group();
    this.ghostRoot = new THREE.Group();
    this.ghostRoot.scale.setScalar(0.92);
    this.root.add(this.ghostRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    const p0 = GHOST_SKIN_PRESETS.milk;
    this.uniforms = {
      uBody: { value: new THREE.Color(p0.body) },
      uRim: { value: new THREE.Color(p0.rim) },
      uHeart: { value: new THREE.Color(p0.heart) },
      uGhostAlpha: { value: 1.0 },
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uEyeTopR: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottomR: { value: new THREE.Color(p0.eyeBottom) },
      uHeterochromia: { value: 0 },
      uLashFlick: { value: 0 },
      uPupilCol: { value: new THREE.Color('#192038') },
      uLashCol: { value: new THREE.Color('#2B3252') },
      uLift: { value: 0 },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.48, 0.55) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.12 },
      uCatchlightStyle: { value: 3.0 },
      uLimbalAmt: { value: 0.16 },
      uEyeliner: { value: 0.0 },
    };

    // Soft floating glow shadow beneath hovering skirt
    this.shadow = createContactShadow(1.88, 1.48, 0.54);
    this.ghostRoot.add(this.shadow);

    // Floating bob wrapper (keeps ground shadow anchored while ghost floats!)
    this.floatGroup = new THREE.Group();
    this.ghostRoot.add(this.floatGroup);

    // 1) Glowing inner heart core tucked cleanly in lower jelly belly (renderOrder 1, shines vividly in 'phase'!)
    this.heartMat = new THREE.MeshStandardMaterial({
      color: p0.heart,
      emissive: p0.heart,
      emissiveIntensity: 0.72,
      roughness: 0.22,
      transparent: true,
      opacity: 0.48,
    });
    this.heartMesh = new THREE.Mesh(buildHeartGeo(), this.heartMat);
    this.heartMesh.position.set(0, 0.56, 0.14);
    this.heartMesh.renderOrder = 1;
    this.floatGroup.add(this.heartMesh);

    // 2) Frosted-jelly translucent scalloped-skirt ghost body (renderOrder 2)
    this.bodyGeo = buildGhostBodyGeo();
    this.bodyRest = new Float32Array(this.bodyGeo.attributes.position.array);
    this.jellyMat = createJellyMaterial(this.uniforms);
    this.bodyMesh = new THREE.Mesh(this.bodyGeo, this.jellyMat);
    this.bodyMesh.frustumCulled = false;
    this.bodyMesh.renderOrder = 2;
    this.floatGroup.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const bellyHit = new THREE.Mesh(new THREE.SphereGeometry(0.42, 10, 8), invMat);
    bellyHit.position.set(0, 0.78, 0.40);
    this.floatGroup.add(bellyHit);
    this._regHit(bellyHit, 'belly');

    const tailHit = new THREE.Mesh(new THREE.CylinderGeometry(0.76, 0.80, 0.34, 14), invMat);
    tailHit.position.set(0, 0.30, 0);
    this.floatGroup.add(tailHit);
    this._regHit(tailHit, 'tail');

    // 3) Sculpted 3D celestial orbiting charms: crescent moon (left) & 4-point star (right)
    const { group: moonGroup, mat: moonMat } = buildCrescentMoon(p0.wisp);
    this.moonMat = moonMat;
    moonGroup.scale.setScalar(1.05);
    const { group: orbitStarGroup, starMat: orbitStarMat } = buildStarCharm(p0.wisp, '#C89E38');
    this.orbitStarMat = orbitStarMat;
    orbitStarGroup.scale.setScalar(1.45);
    this.wisps = [moonGroup, orbitStarGroup];
    for (const wg of this.wisps) {
      wg.renderOrder = 4;
      this.floatGroup.add(wg);
      const wHit = new THREE.Mesh(new THREE.SphereGeometry(0.14, 8, 8), invMat);
      wg.add(wHit);
      this._regHit(wHit, 'tail');
    }

    // Fluttering mini angel wings for 'soda' angel-cloud ghost
    const { group: angelWingsGroup, wings: angelWings } = buildMiniAngelWings('#F0FEFF');
    this.angelWingsGroup = angelWingsGroup;
    this.angelWings = angelWings;
    this.angelWingsGroup.position.set(0, 1.05, 0);
    this.angelWingsGroup.visible = false;
    this.floatGroup.add(this.angelWingsGroup);

    // 4) Head Mount (face + dreamy accessories)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, GHOST_HEAD_CY, 0);
    this.floatGroup.add(this.headMount);

    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, -0.02, 0.02);
    this.accessoryMount.scale.set(1.06, 1.02, 1.04);
    this.headMount.add(this.accessoryMount);

    // Floating skin-specific charm positioned cleanly in upper chest band (well above lower belly heart)
    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0.0, -0.44, 0.58);
    const { group: starGroup, starMat } = buildStarCharm(p0.charmColor, '#C8A034');
    this.starGroup = starGroup;
    this.starMat = starMat;
    this.pearlGroup = buildPearlDrop();
    this.pearlGroup.position.set(0, -0.012, 0.02);
    const { group: bellGroup } = buildGoldBell('#FFD55E', { glossy: true });
    this.bellGroup = bellGroup;
    this.pendantPivot.add(this.starGroup, this.pearlGroup, this.bellGroup);
    this.headMount.add(this.pendantPivot);
    const charmHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.pendantPivot.add(charmHit);
    this._regHit(charmHit, 'charm');

    // Head props (auto-hidden when headphones are active)
    this.witchMilk = buildMiniWitchHat('#514884', '#F8D466');
    this.witchMilk.position.set(0.06, 0.35, 0.02);
    this.witchMilk.rotation.set(0.05, 0.12, -0.18);
    this.witchMilk.scale.setScalar(1.18);
    this.headMount.add(this.witchMilk);
    const wmHit = new THREE.Mesh(new THREE.SphereGeometry(0.24, 8, 8), invMat);
    wmHit.position.set(0, 0.14, 0);
    this.witchMilk.add(wmHit);
    this._regHit(wmHit, 'head_prop');

    this.witchTaro = buildMiniWitchHat('#7B4E8A', '#F9DA78');
    this.witchTaro.position.set(0.06, 0.35, 0.02);
    this.witchTaro.rotation.set(0.05, 0.12, -0.18);
    this.witchTaro.scale.setScalar(1.18);
    this.witchTaro.visible = false;
    this.headMount.add(this.witchTaro);
    const wtHit = new THREE.Mesh(new THREE.SphereGeometry(0.24, 8, 8), invMat);
    wtHit.position.set(0, 0.14, 0);
    this.witchTaro.add(wtHit);
    this._regHit(wtHit, 'head_prop');

    this.haloGroup = buildBotHalo('#FFE680');
    this.haloGroup.position.set(0, 0.48, 0.0);
    this.haloGroup.scale.setScalar(1.05);
    this.haloGroup.visible = false;
    this.headMount.add(this.haloGroup);
    const haloHit = new THREE.Mesh(new THREE.TorusGeometry(0.24, 0.06, 6, 16), invMat);
    haloHit.rotation.x = Math.PI / 2;
    this.haloGroup.add(haloHit);
    this._regHit(haloHit, 'head_prop');

    const { group: bowGroup } = buildDaintyBow('#F26D85', '#FFA9B9');
    this.bowGroup = bowGroup;
    this.bowGroup.position.set(0.14, 0.33, 0.16);
    this.bowGroup.rotation.set(-0.22, 0.25, -0.26);
    this.bowGroup.scale.setScalar(1.22);
    this.bowGroup.visible = false;
    this.headMount.add(this.bowGroup);
    const bowHit = new THREE.Mesh(new THREE.SphereGeometry(0.16, 8, 8), invMat);
    this.bowGroup.add(bowHit);
    this._regHit(bowHit, 'head_prop');

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.56, 12, 10), invMat);
    headHit.position.set(0, -0.02, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.26, 10, 8), invMat);
    chinHit.position.set(0, -0.34, 0.34);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Crisp MoMeow 5-layer glassy eyes (renderOrder 10 so NEVER washed out by translucent body)
    this._surfaceZ = (x, localY) => {
      const y = GHOST_HEAD_CY + localY;
      const r = y >= 1.24
        ? 0.62 * Math.sqrt(Math.max(0.05, 1 - Math.pow((y - 1.24) / 0.56, 2)))
        : 0.62 + (1.24 - y) * 0.10;
      return Math.sqrt(Math.max(0.04, r * r - x * x)) * 0.86;
    };
    const makePatch = (cx, cy, rx, ry, lift = 0.024) => {
      const segs = 18;
      const geo = new THREE.PlaneGeometry(1, 1, segs, segs);
      const pos = geo.attributes.position;
      for (let i = 0; i < pos.count; i++) {
        const px = cx + pos.getX(i) * rx * 2;
        const py = cy + pos.getY(i) * ry * 2;
        pos.setXYZ(i, px, py, this._surfaceZ(px, py) + lift);
      }
      geo.computeVertexNormals();
      return geo;
    };

    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2B3252' });
    const blushMat = new THREE.MeshBasicMaterial({
      map: makeSoftBlushTexture('255, 134, 174'),
      transparent: true,
      depthWrite: false,
      opacity: 0.56,
    });

    for (const s of [-1, 1]) {
      const lx = s * 0.228;
      const ly = -0.115;
      const eyeGeo = makePatch(lx, ly, 0.148, 0.146, 0.028);
      const eyeMat = createExpressiveEyeMaterial(s, this.uniforms, { scale: [0.90, 0.90], tilt: 0.0, refined: false, eyeliner: 0.0 });
      const eyeMesh = new THREE.Mesh(eyeGeo, eyeMat);
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.116, 0.116, t);
          const y = ly - 0.010 + 0.044 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.036);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;
      happyArc.mesh.renderOrder = 11;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.116, 0.116, t);
          const y = ly - 0.036 * Math.sin(t * Math.PI);
          out.set(x, y, this._surfaceZ(x, y) + 0.036);
        },
        (t) => 0.011 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;
      closedArc.mesh.renderOrder = 11;

      const blush = new THREE.Mesh(makePatch(lx + s * 0.088, ly - 0.130, 0.108, 0.050, 0.024), blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 6) Cute small 'o'/'w' mouth + cheeky little pink ghost tongue peeking out on boo/laugh/happy!
    const mouthMat = new THREE.MeshBasicMaterial({ color: '#392A4C' });
    this.mouthLines = [];
    for (const s of [-1, 1]) {
      const mLine = new TaperTube3D(10, 5, mouthMat, 12);
      mLine.update(
        (t, out) => {
          const x = s * t * 0.068;
          const y = -0.278 - Math.sin(t * Math.PI) * 0.026 + t * 0.012;
          out.set(x, y, this._surfaceZ(x, y) + 0.034);
        },
        (t) => mix(0.010, 0.008, t),
      );
      mLine.mesh.renderOrder = 11;
      this.headMount.add(mLine.mesh);
      this.mouthLines.push(mLine.mesh);
    }
    this.oMouth = new THREE.Mesh(new THREE.SphereGeometry(0.044, 14, 12), mouthMat);
    this.oMouth.scale.set(0.95, 1.05, 0.35);
    this.oMouth.position.set(0, -0.295, this._surfaceZ(0, -0.295) + 0.030);
    this.oMouth.renderOrder = 11;
    this.oMouth.visible = false;
    this.headMount.add(this.oMouth);

    this.tongue = new THREE.Mesh(
      new THREE.SphereGeometry(0.038, 12, 10),
      new THREE.MeshStandardMaterial({ color: '#FF7D9E', roughness: 0.35 }),
    );
    this.tongue.scale.set(0.92, 1.15, 0.40);
    this.tongue.position.set(0, -0.320, this._surfaceZ(0, -0.320) + 0.036);
    this.tongue.renderOrder = 12;
    this.tongue.visible = false;
    this.headMount.add(this.tongue);

    // 7) Attached plump frosted-jelly marshmallow stub arms (rooted seamlessly into ghost sides)
    const stubGeo = createPlushWingGeo(0.46, 0.22, 0.18);
    this.hands = [];
    this.pawSprings = [
      new Spring3D(-0.68, 0.52, 0.26, 7.2, 0.66),
      new Spring3D(0.68, 0.52, 0.26, 7.2, 0.66),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    this.mouseShift = 0;
    this.deskShift = 0;
    for (const s of [-1, 1]) {
      const hand = new THREE.Mesh(stubGeo, this.jellyMat);
      hand.renderOrder = 3;
      this.floatGroup.add(hand);
      this.hands.push(hand);
      this._regHit(hand, 'body');
    }

    this.leanSpring = new Spring1D(0, 3.6, 0.66);
    this.tiltSpring = new Spring1D(0, 3.2, 0.62);
    this.nodSpring = new Spring1D(0, 4.6, 0.56);
    this.squashSpring = new Spring1D(0, 4.2, 0.50);
    this.pendantSwing = new Spring1D(0, 3.6, 0.34);
    this.headPropSpring = new Spring1D(0, 6.0, 0.24);
    this.tmpVec = new THREE.Vector3();
    this._headProp = 'witch_milk';
    this._skinId = 'milk';
    this.setSkin('milk');
  }

  setSkin(skinId) {
    const p = GHOST_SKIN_PRESETS[skinId] || GHOST_SKIN_PRESETS.milk;
    this._skinId = GHOST_SKIN_PRESETS[skinId] ? skinId : 'milk';
    this.uniforms.uBody.value.set(p.body);
    this.uniforms.uRim.value.set(p.rim);
    this.uniforms.uHeart.value.set(p.heart);
    this.uniforms.uEyeTop.value.set(p.eyeTop);
    this.uniforms.uEyeBottom.value.set(p.eyeBottom);
    this.uniforms.uEyeTopR.value.set(p.eyeTop);
    this.uniforms.uEyeBottomR.value.set(p.eyeBottom);

    this.heartMat.color.set(p.heart);
    this.heartMat.emissive.set(p.heart);
    this.moonMat.color.set(p.wisp);
    this.moonMat.emissive.set(p.wisp);
    this.orbitStarMat.color.set(p.wisp);
    this.orbitStarMat.emissive.set(p.wisp);
    this.starMat.color.set(p.charmColor);
    this.starMat.emissive.set(p.charmColor);
    this.angelWingsGroup.visible = this._skinId === 'soda';

    this._headProp = p.headProp;
    this.witchMilk.visible = p.headProp === 'witch_milk';
    this.witchTaro.visible = p.headProp === 'witch_taro';
    this.haloGroup.visible = p.headProp === 'halo';
    this.bowGroup.visible = p.headProp === 'bow';

    this.starGroup.visible = p.charm === 'star';
    this.pearlGroup.visible = p.charm === 'pearl';
    this.bellGroup.visible = p.charm === 'bell';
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
    this.pendantSwing.v = clamp(this.pendantSwing.v + (Math.random() > 0.5 ? 5.8 : -5.8), -7, 7);
  }

  strikePaw(pawIdx, worldTarget) {
    const sp = this.pawSprings[pawIdx];
    this.floatGroup.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.56, GHOST_HEAD_CY + 0.58, 0.2);
    this.floatGroup.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.22, 0.56);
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

    const sigT = state.signatureTime ?? -1;
    const canSig = mode === 'idle' && privacy < 0.05 && !dragging && !state.eating && byeWave < 0.1
      && !mousing && !pawKeyActive?.some(Boolean) && listenBlend < 0.15;
    const sig = canSig && sigT >= 0 ? smoothstep(0, 0.22, sigT) * (1 - smoothstep(1.65, 2.15, sigT)) : 0;

    const tu = trick && trickTime >= 0 && trickDur > 0 ? clamp(trickTime / trickDur, 0, 1) : -1;
    const tenv = tu >= 0 ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.84, 1.0, tu)) : 0;
    const isBoo = (trick === 'boo' && tu >= 0) || sig > 0.05;
    const isPhase = trick === 'phase' && tu >= 0;
    const isOrbit = trick === 'orbit_spin' && tu >= 0;
    const isHatPeek = trick === 'hat_peek' && tu >= 0;
    const isJuggle = trick === 'star_juggle' && tu >= 0;
    const isWipe = trick === 'typing_wipe' && tu >= 0;
    const hatHideEnv = isHatPeek ? smoothstep(0, 0.14, tu) * (1 - smoothstep(0.42, 0.52, tu)) : 0;
    const hatPopEnv = isHatPeek && tu >= 0.46 ? Math.sin(clamp((tu - 0.46) / 0.42, 0, 1) * Math.PI) : 0;

    // Continuous dreamy hover height (glides gently closer/lower when using desk or mouse)
    const wantMouseShift = mousing && privacy < 0.5 && !dragging;
    const wantDeskShift = (wantMouseShift || Boolean(pawKeyActive && (pawKeyActive[0] || pawKeyActive[1]))) && privacy < 0.5 && !dragging;
    this.mouseShift = approach(this.mouseShift, wantMouseShift ? 1 : 0, 8, dt);
    this.deskShift = approach(this.deskShift, wantDeskShift ? 1 : 0, 8, dt);
    const booU = sig > 0.05 ? clamp(sigT / 2.0, 0, 1) : tu;
    const booPop = isBoo ? (booU < 0.28 ? -0.10 * Math.sin((booU / 0.28) * Math.PI * 0.5) : Math.sin(clamp((booU - 0.28) / 0.55, 0, 1) * Math.PI) * 0.20) : 0;
    const hoverBase = Math.max(0.02, 0.13 + Math.sin(now * 2.8) * 0.055 + (isOrbit ? 0.20 * tenv : 0) + booPop - hatHideEnv * 0.08 + hatPopEnv * 0.22 + listenBlend * 0.07 + listenLoud * 0.05 + listenDone * 0.09 - melt * 0.06 - this.deskShift * 0.09);
    const driftX = (isPhase ? Math.sin(trickTime * 3.8) * 0.24 * tenv : 0) + this.mouseShift * 0.32;
    const driftZ = this.deskShift * 0.20 + (privacy < 0.5 && !dragging ? listenBlend * 0.05 : 0);
    this.floatGroup.position.set(driftX, hoverBase, driftZ);
    this.floatGroup.rotation.y = isOrbit ? smoothstep(0.05, 0.95, tu) * Math.PI * 2 : 0;
    this.floatGroup.updateMatrixWorld(true);

    // Translucent phase fade keeps inner glowing heart vividly visible!
    const phaseAlpha = isPhase ? mix(1.0, 0.28, Math.sin(tu * Math.PI)) : (isHatPeek ? mix(1.0, 0.40, hatHideEnv) : 1.0);
    this.uniforms.uGhostAlpha.value = phaseAlpha;
    this.heartMat.opacity = clamp(0.48 + (isPhase ? 0.52 * tenv : 0) + (hatPopEnv * 0.36) + 0.22 * Math.max(happy, melt), 0.35, 1.0);
    this.heartMat.emissiveIntensity = (isPhase ? 1.55 : hatPopEnv > 0.2 ? 1.35 : 0.72) + Math.sin(now * 4.5) * 0.18 + happy * 0.28 + listenBlend * (0.28 + level * 0.75);
    this.heartMesh.scale.setScalar(0.68 + Math.sin(now * 4.5) * 0.05 + (isPhase ? 0.28 * tenv : 0));

    // Ground glow shadow scales softly with hover height
    this.shadow.position.set(driftX, 0.004, driftZ);
    this.shadow.scale.setScalar(clamp(1.02 - (hoverBase - 0.13) * 0.65, 0.68, 1.18));
    this.shadow.material.opacity = clamp(0.56 - (hoverBase - 0.13) * 0.60, 0.22, 0.64) * (isPhase ? mix(1.0, 0.45, tenv) : 1.0);

    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.05) + (typingBlend * 0.06) + typingCombo * 0.07 + (mousing ? 0.12 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = -state.nuzzle * 0.24 + state.stroke * Math.sin(now * 5) * 0.09 + (listenBlend * -0.11 - listenPause * 0.12)
      + (curious * 0.16) + (mousing ? -0.05 : 0) + (musicBeat * 0.06) + clamp(-dragVx * 0.03, -0.28, 0.28)
      + (dizzy * Math.sin(now * 8.5) * 0.12) + (isBoo && booU > 0.28 ? Math.sin(booU * 26) * 0.10 : 0);
    const targetSquash = state.landing * 0.16 + state.stroke * 0.06 + melt * 0.11 + (mode === 'sleep' ? 0.08 : 0)
      + (boop * 0.10) + (puff * -0.05) + (isBoo && booU < 0.28 ? 0.18 : 0) - (isBoo && booU >= 0.28 ? 0.10 : 0)
      + hatHideEnv * 0.22 - hatPopEnv * 0.14;

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(state.stroke * 0.11 - state.chinRub * 0.34 + listenBlend * level * 0.05 + musicBeat * 0.025 + (isWipe ? tenv * 0.08 : 0), dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.24);
    const hpS = this.headPropSpring.step(0, dt);

    // Animated wavy 6-lobe scalloped ghost skirt deformation
    const pos = this.bodyGeo.attributes.position;
    const rippleAmp = 0.075 + (isOrbit ? 0.045 * tenv : 0) + (isBoo ? 0.03 : 0);
    const rippleSpeed = isOrbit ? 7.2 : 3.6;
    for (let i = 0; i < pos.count; i++) {
      const rx = this.bodyRest[i * 3];
      const ry = this.bodyRest[i * 3 + 1];
      const rz = this.bodyRest[i * 3 + 2];
      const u = clamp(ry / 1.80, 0, 1);
      const skirtMask = 1 - smoothstep(0.16, 0.56, u);
      const theta = Math.atan2(rz, rx);
      const lobeWave = Math.sin(theta * 6.0 + now * rippleSpeed) * rippleAmp * skirtMask;
      const swayX = lean * u * u * 0.34 + Math.sin(now * 2.2) * 0.02 * skirtMask;
      const wScale = 1 + squash * 0.22 * (1 - 0.5 * u);
      const yScale = 1 - squash * 0.16;
      const bDrop = (state.behavior?.drop || 0) * Math.min(1, ry / 1.12);
      pos.setXYZ(i, rx * wScale + swayX, ry * yScale + lobeWave - bDrop, rz * wScale);
    }
    pos.needsUpdate = true;
    this.bodyGeo.computeVertexNormals();

    this.headMount.position.set(lean * 0.30, GHOST_HEAD_CY * (1 - squash * 0.14) + nod * 0.08, typingBlend * 0.05);
    this.headMount.rotation.set(typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.36 - (isJuggle ? 0.14 * tenv : 0), lookX * 0.15, tilt);
    const b = state.behavior;
    b.poseHead(this.headMount, this.floatGroup, lean, squash, typingBlend, nod);

    // Orbiting sculpted 3D crescent moon & star stay clear of the face
    const orbitRate = 1.6 + typingCombo * 2.8 + happy * 1.4 + listenBlend * (1.2 + level * 1.8) + (isOrbit ? 4.8 * tenv : 0);
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const a = now * orbitRate + i * Math.PI;
      if (isJuggle) {
        const jx = Math.sin(trickTime * 5.2 + i * Math.PI) * 0.68;
        const jy = 1.56 + Math.abs(Math.cos(trickTime * 5.2 + i * Math.PI)) * 0.48;
        const jz = 0.48;
        this.wisps[i].position.set(jx, jy, jz);
      } else if (isOrbit) {
        const rad = 1.16;
        this.wisps[i].position.set(Math.cos(a) * rad, 1.42 + Math.sin(a) * 0.24, Math.sin(a) * rad * 0.52);
      } else {
        const ox = s * (0.94 + Math.cos(a) * 0.14 + (isHatPeek ? 0.12 * tenv : 0));
        const oy = 1.18 + Math.sin(a * 1.4 + i) * 0.22;
        const oz = Math.sin(a) * 0.34 - 0.04;
        this.wisps[i].position.set(ox, oy, oz);
      }
      this.wisps[i].rotation.y = Math.sin(now * 2.2 + i) * 0.35;
      this.wisps[i].rotation.z = Math.sin(now * 2.6 + i) * 0.22 + (isJuggle ? trickTime * 3.5 * (i === 0 ? 1 : -1) * tenv : 0);
    }

    // Fluttering angel wings on 'soda' skin
    if (this.angelWingsGroup.visible) {
      const wingFlap = Math.sin(now * (isOrbit ? 16 : 4.2)) * (isOrbit ? 0.34 : 0.14);
      for (const w of this.angelWings) {
        w.group.rotation.z = w.s * wingFlap;
        w.group.rotation.y = -w.s * (0.16 + Math.abs(wingFlap) * 0.35);
      }
    }

    // Head props auto-hidden under headphones
    const showProp = hwMode !== 'media';
    this.witchMilk.visible = this._headProp === 'witch_milk' && showProp;
    this.witchTaro.visible = this._headProp === 'witch_taro' && showProp;
    this.haloGroup.visible = this._headProp === 'halo' && showProp;
    this.bowGroup.visible = this._headProp === 'bow' && showProp;
    for (const wh of [this.witchMilk, this.witchTaro]) {
      if (wh.visible) {
        wh.rotation.z = -0.18 - tilt * 0.22 + hpS * 0.10 + (hatHideEnv * Math.sin(trickTime * 16) * 0.16);
        wh.position.y = 0.35 + Math.abs(hpS) * 0.015 - hatHideEnv * 0.14;
      }
    }
    if (this.haloGroup.visible) {
      this.haloGroup.position.y = 0.48 + Math.sin(now * 3.5) * 0.025 + Math.abs(hpS) * 0.02;
      this.haloGroup.rotation.z = hpS * 0.12 - tilt * 0.25;
    }
    if (this.bowGroup.visible) {
      this.bowGroup.rotation.z = -0.26 - tilt * 0.22 + hpS * 0.10;
    }

    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);
    this.pendantPivot.position.y = -0.44 + Math.sin(now * 3.2) * 0.016;

    // Eyes & cheeky expression
    const isSleep = mode === 'sleep';
    const showArcHappy = (happy > 0.45 || isOrbit || isJuggle || hatPopEnv > 0.18 || listenDone > 0.25) && dizzy < 0.2 && !isBoo;
    const showArcClosed = (isSleep || b.doze > 0.56 || privacy > 0.5 || blink > 0.72) && !showArcHappy && dizzy < 0.2;
    this.uniforms.uLift.value = Math.max(state.lift, b.surprise, b.flinch * 0.72, isBoo && booU >= 0.28 ? 0.55 : 0, listenLoud * 0.65);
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
      eye.blush.material.opacity = clamp(0.42 + happy * 0.40 + melt * 0.24 + (isBoo ? 0.26 : 0), 0.28, 0.92);
    }

    const showOMouth = (listenBlend * level > 0.65) || (state.mouthExtra || 0) > 0.30 || (isBoo && booU >= 0.28);
    this.oMouth.visible = showOMouth;
    for (const mLine of this.mouthLines) mLine.visible = !showOMouth;
    this.tongue.visible = (isBoo && booU >= 0.28) || state.laugh > 0.25 || happy > 0.65;

    // Attached plump frosted-jelly marshmallow stub arms
    const tmpTarget = this.tmpVec;
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = i === 1 && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const swatting = i === 1 && chaseSwat > 0.02 && chasePawTarget && privacy < 0.5 && !dragging;
      const trickPawActive = isBoo || isOrbit || isHatPeek || isJuggle || (i === 1 && isWipe);
      const listening = (listenBlend > 0.25 || listenDone > 0.2) && privacy < 0.5 && !dragging;
      const restLeftForMouse = i === 0 && mousing && !useKey && privacy < 0.5 && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening;
      const wantTuck = !useMouse && !useKey && !restLeftForMouse && !swatting && !trickPawActive && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !listening;
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);

      if (privacy > 0.5) {
        sp.target.set(s * 0.21, 0.04, this._surfaceZ(s * 0.21, 0.04) + 0.18);
        this.headMount.localToWorld(sp.target);
        this.floatGroup.worldToLocal(sp.target);
      } else if (swatting) {
        this.floatGroup.worldToLocal(tmpTarget.copy(chasePawTarget));
        sp.target.lerpVectors(new THREE.Vector3(0.56, 0.90, 0.45), tmpTarget, chaseSwat);
      } else if (isWipe && i === 1) {
        sp.target.set(0.08 + Math.sin(tu * Math.PI * 2) * 0.18, GHOST_HEAD_CY + 0.14, 0.62);
      } else if (isBoo) {
        if (booU < 0.28) {
          sp.target.set(s * 0.44, 0.72, 0.56);
        } else {
          sp.target.set(s * 0.78, 1.18 + Math.sin(booU * 26 + i) * 0.06, 0.36);
        }
      } else if (isOrbit) {
        sp.target.set(s * 0.80, 0.88 + Math.sin(trickTime * 10 + i * Math.PI) * 0.09, 0.24);
      } else if (isHatPeek) {
        if (tu < 0.46) {
          sp.target.set(s * 0.44, 0.56, 0.42);
        } else {
          sp.target.set(s * 0.84, 1.14 + Math.sin(trickTime * 14 + i) * 0.05 * hatPopEnv, 0.30);
        }
      } else if (isJuggle) {
        const toss = Math.max(0, Math.sin(trickTime * 5.2 + i * Math.PI)) * tenv;
        sp.target.set(s * 0.66, 0.66 + toss * 0.32, 0.42);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.78, 1.16 + Math.sin(now * 12) * 0.14, 0.34);
      } else if (dragging) {
        sp.target.set(s * 0.68 + state.swing * 0.34, 0.42 + Math.sin(now * 3 + i) * 0.02, 0.26);
      } else if (useMouse) {
        this.floatGroup.worldToLocal(tmpTarget.copy(mouseTopWorld));
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.055, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.floatGroup.worldToLocal(tmpTarget.copy(pawTargets[i]));
        sp.target.set(tmpTarget.x, tmpTarget.y + (state.eating ? 0.03 : 0.055), tmpTarget.z);
      } else if (restLeftForMouse) {
        sp.target.set(-0.62, 0.44, 0.34);
      } else if (listening && i === 1) {
        if (listenDone > 0.25) sp.target.set(0.80, 1.08, 0.32);
        else sp.target.set(0.64, 1.06 + level * 0.08 + listenLoud * 0.05, 0.44);
      } else if (listening && i === 0) {
        if (listenDone > 0.25) sp.target.set(-0.80, 1.08, 0.32);
        else sp.target.set(-0.58, 0.62 + level * 0.04, 0.36);
      } else {
        sp.target.set(s * (0.68 + happy * 0.06), 0.52 + Math.sin(now * 2.8 + i) * 0.03, 0.26);
      }

      if (!useMouse && !useKey && !restLeftForMouse && !privacy && !dragging && !swatting && !trickPawActive && byeWave < 0.1 && !listening) {
        b.restPaw(sp.target, s, now);
      }
      const pawLocal = sp.step(dt);
      const frontReach = smoothstep(0.32, 0.58, pawLocal.z) * (1 - smoothstep(0.38, 0.74, Math.abs(pawLocal.x)));
      const highReach = smoothstep(1.00, 1.50, pawLocal.y);
      const lowReach = 1 - smoothstep(0.25, 0.60, pawLocal.y);
      const shoulder = new THREE.Vector3(
        s * (0.48 + 0.06 * frontReach) + lean * 0.18,
        0.80 - squash * 0.06 + (highReach * 0.26 - lowReach * 0.08) * frontReach,
        0.16 + 0.30 * frontReach + (useMouse ? 0.18 : 0),
      );
      shoulder.x += state.lift * (s * 0.06 + state.swing * 0.12);
      shoulder.y -= state.lift * 0.06 + b.drop * 0.55;
      posePlushWing(this.hands[i], shoulder, pawLocal, 0.46, 0.78, 1.38, s * 0.25);
    }
  }
}
