/**
 * MilkFrog3D — Abstract & Refined 3D Milk-Frog ("抽象奶蛙") desktop companion:
 * - Sculpted asymmetric hunchbacked small-head + big protruding beer-belly silhouette
 * - Luminous golden-yellow -> warm-amber studio vinyl shader with butter-cream belly patch & brown webbed feet
 * - Articulated 4-finger cocoa-brown frog hands that clasp its belly in idle, clutch & shake on belly laugh,
 *   and leap onto real 65% mechanical keycaps & sliding 3D wireless mouse!
 * - Bulging pistachio-ivory eyes with extreme side-eye tracking & autonomous deadpan "偷瞄" (sneaky peek)
 * - Hilarious "捧腹大笑" mode: neck hunches forward, belly jiggles, eyes squeeze into thick black ^ ^ arcs,
 *   giant D-shaped open maw reveals crisp curved white teeth + pink tongue, hands clutch center of shaking belly!
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  Spring1D,
  Spring3D,
  TaperTube3D,
  approach,
  clamp,
  makeBlushTexture,
  makeSoftShadowTexture,
  mix,
  smoothstep,
} from './pet_props.js';

const BODY_H = 2.02;
const HEAD_CY = 1.72;

const FROG_PROFILE_PTS = [
  [0.0, 0.0],
  [0.36, 0.02],
  [0.54, 0.14],
  [0.65, 0.34],
  [0.70, 0.60], // wide beer-belly peak
  [0.64, 0.88],
  [0.52, 1.16],
  [0.41, 1.42],
  [0.34, 1.64],
  [0.31, 1.80],
  [0.21, 1.95],
  [0.0, BODY_H],
];

export const FROG_SKIN_PRESETS = {
  classic: {
    topCol: '#FAD62A',
    midCol: '#F7BD18',
    botCol: '#EA9010',
    bellyCol: '#FCEAA4',
    handCol: '#6B4128',
    padCol: '#D9A878',
    scleraTop: '#E5EFC9',
    scleraBot: '#C7D9A1',
    pupilCol: '#121512',
    isDark: 0.0,
  },
  pepe: {
    topCol: '#7AC44E',
    midCol: '#5BA534',
    botCol: '#3A7422',
    bellyCol: '#EFF6C6',
    handCol: '#3F5C27',
    padCol: '#B4D98E',
    scleraTop: '#F3F8E4',
    scleraBot: '#D5E4BE',
    pupilCol: '#10140E',
    isDark: 0.0,
  },
  pink: {
    topCol: '#FFA2B8',
    midCol: '#F47C98',
    botCol: '#D65578',
    bellyCol: '#FFEBF0',
    handCol: '#8C4A5E',
    padCol: '#F6C2D0',
    scleraTop: '#FFF4F7',
    scleraBot: '#F2CED8',
    pupilCol: '#1E1116',
    isDark: 0.0,
  },
  dark: {
    topCol: '#2A2F3A',
    midCol: '#1D212A',
    botCol: '#11141B',
    bellyCol: '#566074',
    handCol: '#1C2029',
    padCol: '#3E4658',
    scleraTop: '#DCF85A',
    scleraBot: '#A8D826',
    pupilCol: '#090B09',
    isDark: 1.0,
  },
};

function createFrogBodyMaterial(u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uTopCol: u.uTopCol,
      uMidCol: u.uMidCol,
      uBotCol: u.uBotCol,
      uBellyCol: u.uBellyCol,
      uFootCol: u.uHandCol,
      uIsDark: u.uIsDark,
    },
    vertexShader: `
      attribute vec3 rest;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vRest = rest;
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uTopCol, uMidCol, uBotCol, uBellyCol, uFootCol;
      uniform float uIsDark;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;

      void main() {
        vec3 p = vRest;
        float h = clamp(p.y / ${BODY_H.toFixed(2)}, 0.0, 1.0);

        // Luminous vertical frog skin gradient (lemon top -> warm amber bounce underneath)
        vec3 col = mix(uBotCol, uMidCol, smoothstep(0.04, 0.36, h));
        col = mix(col, uTopCol, smoothstep(0.45, 0.92, h));

        // Signature big soft oval cream-butter beer-belly patch
        float bDist = length(vec2(p.x / 0.50, (p.y - 0.72) / 0.48));
        float bellyMask = (1.0 - smoothstep(0.915, 0.965, bDist)) * smoothstep(0.05, 0.30, p.z);
        vec3 bellyTone = uBellyCol * mix(1.03, 0.93, smoothstep(0.2, 0.9, bDist));
        col = mix(col, bellyTone, bellyMask * 0.94);
        // faint seam where the belly patch meets the skin, like a painted vinyl toy
        float seam = smoothstep(0.84, 0.9, bDist) * (1.0 - smoothstep(0.9, 0.97, bDist)) * smoothstep(0.05, 0.30, p.z);
        col *= 1.0 - seam * 0.07;

        // Dark ankle dip near very bottom feet
        col = mix(col, uFootCol, (1.0 - smoothstep(0.0, 0.14, p.y)) * 0.45);

        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float fillLit = dot(n, vec3(0.7510, 0.3108, 0.5827));

        if (uIsDark > 0.5 && bellyMask < 0.35) {
          col += vec3(0.020, 0.024, 0.032) * (pow(max(0.0, keyLit), 1.55) + max(0.0, fillLit) * 0.18);
          col += vec3(0.034, 0.040, 0.050) * pow(1.0 - ndv, 2.4);
        } else {
          float wrap = keyLit * 0.5 + 0.5;
          float baseAO = mix(0.86, 1.0, smoothstep(0.0, 0.18, p.y));
          col *= mix(0.88, 1.07, smoothstep(0.08, 0.92, wrap)) * baseAO;
          // Warm subsurface bounce highlight on curved vinyl surface
          col += vec3(0.034, 0.028, 0.016) * max(0.0, keyLit) * 0.42;
          col += vec3(0.024, 0.020, 0.010) * pow(1.0 - ndv, 2.4) * 0.55;
        }
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function createFrogArmMaterial(u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uArmCol: u.uMidCol,
      uHandCol: u.uHandCol,
      uIsDark: u.uIsDark,
    },
    vertexShader: `
      attribute float along;
      varying float vAlong;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vAlong = along;
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uArmCol, uHandCol;
      uniform float uIsDark;
      varying float vAlong;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        // Signature dark cocoa wrist dip!
        float handGrad = smoothstep(0.62, 0.96, vAlong);
        vec3 col = mix(uArmCol, uHandCol, handGrad);

        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        if (uIsDark > 0.5) {
          col += vec3(0.022, 0.022, 0.028) * pow(max(0.0, keyLit), 1.6);
          col += vec3(0.036, 0.036, 0.044) * pow(1.0 - ndv, 2.4);
        } else {
          float wrap = keyLit * 0.5 + 0.5;
          col *= mix(0.88, 1.07, smoothstep(0.10, 0.92, wrap));
          col += vec3(0.030, 0.024, 0.014) * max(0.0, keyLit) * 0.40;
        }
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function createFrogLimbMaterial(u, colorKey = 'uHandCol') {
  return new THREE.ShaderMaterial({
    uniforms: {
      uHandCol: u[colorKey],
    },
    vertexShader: `
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uHandCol;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vec3 col = uHandCol;
        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        // Soft vinyl wrap light: rounded knuckles read as shapes, not a flat blot
        float wrap = keyLit * 0.5 + 0.5;
        col *= mix(0.72, 1.14, smoothstep(0.05, 0.95, wrap));
        vec3 h = normalize(v + vec3(-0.2785, 0.7361, 0.6167));
        col += vec3(0.10, 0.09, 0.08) * pow(max(0.0, dot(n, h)), 28.0);
        col += vec3(0.05, 0.045, 0.04) * pow(1.0 - ndv, 2.3);
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function createFrogEyeMaterial(side, u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uSide: { value: side },
      uScleraTop: u.uScleraTop,
      uScleraBot: u.uScleraBot,
      uPupilCol: u.uPupilCol,
      uLook: u.uLook,
      uSneak: u.uSneak,
      uAngry: u.uAngry,
      uSleepy: u.uSleepy,
      uCurious: u.uCurious,
      uDizzy: u.uDizzy,
      uDizzyPhase: u.uDizzyPhase,
      uCrossEye: u.uCrossEye,
    },
    vertexShader: `
      varying vec3 vNormal;
      varying vec3 vLocal;
      varying vec3 vViewDir;
      void main() {
        vLocal = normalize(position);
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform float uSide;
      uniform vec3 uScleraTop, uScleraBot, uPupilCol;
      uniform vec2 uLook;
      uniform float uSneak, uAngry, uSleepy, uCurious, uDizzy, uDizzyPhase, uCrossEye;
      varying vec3 vNormal;
      varying vec3 vLocal;
      varying vec3 vViewDir;

      void main() {
        // Project front-facing sphere coordinates (x, y) into iris space!
        vec2 p = vLocal.xy;
        float frontFacing = smoothstep(-0.2, 0.25, vLocal.z);

        // Luminous pale-pistachio frog eyeball gradient
        vec3 sclera = mix(uScleraBot, uScleraTop, clamp(p.y * 0.5 + 0.5, 0.0, 1.0));
        vec3 col = sclera;

        // Subtle dark outer eyelid/socket rim around sphere edge
        float rEdge = length(p);
        col = mix(col, vec3(0.18, 0.16, 0.10), smoothstep(0.86, 0.99, rEdge) * 0.45);

        // Extreme side-eye pupil dart ("偷瞄")!
        vec2 gaze = uLook * vec2(0.46, 0.28);
        gaze.x -= uSide * uCrossEye * 0.36;
        vec2 dPupil = p - gaze;
        float pupRad = mix(0.36, 0.44, uCurious * 0.6);
        float pLen = length(dPupil * vec2(1.05, 0.96));
        float pupMask = (1.0 - smoothstep(pupRad - 0.035, pupRad + 0.025, pLen)) * frontFacing;
        col = mix(col, uPupilCol, pupMask);

        // Crisp glossy wet-eye specular catchlight!
        vec2 hl1 = p - (gaze * 0.55 + vec2(-0.14, 0.16));
        float h1 = (1.0 - smoothstep(0.08, 0.125, length(hl1))) * frontFacing;
        vec2 hl2 = p - (gaze * 0.45 + vec2(0.14, -0.14));
        float h2 = (1.0 - smoothstep(0.035, 0.06, length(hl2))) * frontFacing;
        col = mix(col, vec3(1.0), clamp(h1 + h2 * 0.75, 0.0, 1.0));

        // Subtle thin brow shadow during sneaky peek / angry / sleep
        float sneakTop = uSneak > 0.02 ? (0.58 - 0.12 * uSneak) : 1.2;
        float angTop = uAngry > 0.02 ? (0.46 - 0.38 * uAngry + uSide * p.x * 0.30 * uAngry) : 1.2;
        float sleepTop = uSleepy > 0.02 ? (0.50 - 0.52 * uSleepy) : 1.2;
        float lidCut = min(sneakTop, min(angTop, sleepTop));
        if (p.y > lidCut) {
          float lidShade = smoothstep(lidCut, lidCut + 0.06, p.y);
          col = mix(col, vec3(0.24, 0.20, 0.12), lidShade * 0.85);
        }

        // Dizzy spiral inside bulging eyes
        if (uDizzy > 0.02 && frontFacing > 0.1) {
          float ang = atan(p.y, p.x);
          float sc = rEdge * 2.5 + (uSide * ang - uDizzyPhase) / 6.2831853;
          float dArm = abs(fract(sc + 0.5) - 0.5);
          float armMask = 1.0 - smoothstep(0.18, 0.26, dArm);
          vec3 dizzyCol = mix(sclera, uPupilCol, armMask * (1.0 - smoothstep(0.75, 0.92, rEdge)));
          col = mix(col, dizzyCol, uDizzy);
        }

        // 3D glossy surface wrap lighting
        float keyLit = dot(normalize(vNormal), vec3(-0.2785, 0.7361, 0.6167));
        col *= mix(0.90, 1.08, smoothstep(0.0, 1.0, keyLit * 0.5 + 0.5));
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function buildFrogHand(side, limbMat, padMat) {
  const g = new THREE.Group();
  const palm = new THREE.Mesh(new THREE.SphereGeometry(0.115, 28, 20), limbMat);
  palm.scale.set(1.08, 0.62, 0.96);
  g.add(palm);

  // 4 articulated chubby cocoa-brown fingers clearly separated & hugging the belly/keys!
  const fingerSpecs = [
    [-side * 0.078, 0.028, 0.052, -side * 0.62, 0.080], // thumb
    [-side * 0.032, 0.008, 0.102, -side * 0.18, 0.095],
    [side * 0.028, 0.004, 0.106, side * 0.06, 0.098],
    [side * 0.080, -0.004, 0.084, side * 0.32, 0.082],
  ];
  const padGeo = new THREE.SphereGeometry(0.036, 18, 12);
  for (const [fx, fy, fz, rz, flen] of fingerSpecs) {
    const f = new THREE.Group();
    f.rotation.x = Math.PI * 0.46;
    f.rotation.z = rz;
    f.position.set(fx, fy, fz);
    f.add(new THREE.Mesh(new THREE.CapsuleGeometry(0.027, flen, 8, 16), limbMat));
    // Round sticky toe-pad at each fingertip (tree-frog style)
    const pad = new THREE.Mesh(padGeo, padMat);
    pad.position.y = flen * 0.5 + 0.016;
    pad.scale.set(1.0, 0.78, 0.9);
    f.add(pad);
    g.add(f);
  }
  return g;
}

function buildFrogFoot(side, limbMat, padMat) {
  const g = new THREE.Group();
  const heel = new THREE.Mesh(new THREE.SphereGeometry(0.125, 28, 18), limbMat);
  heel.scale.set(1.05, 0.42, 1.25);
  g.add(heel);
  for (const [ox, rz] of [[-side * 0.065, -side * 0.28], [0.0, 0.0], [side * 0.065, side * 0.28]]) {
    const toe = new THREE.Mesh(new THREE.CapsuleGeometry(0.030, 0.09, 8, 16), limbMat);
    toe.rotation.x = Math.PI * 0.5;
    toe.rotation.z = rz;
    toe.position.set(ox, -0.008, 0.12);
    const pad = new THREE.Mesh(new THREE.SphereGeometry(0.038, 16, 10), padMat);
    pad.scale.set(1.0, 0.62, 0.9);
    pad.position.set(ox + Math.sin(-rz) * 0.075, -0.006, 0.12 + Math.cos(rz) * 0.075);
    g.add(toe, pad);
  }
  return g;
}

export class MilkFrog3D {
  constructor() {
    this.id = 'frog';
    this.root = new THREE.Group();
    this.frogRoot = new THREE.Group();
    this.frogRoot.scale.setScalar(0.94);
    this.root.add(this.frogRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    const p0 = FROG_SKIN_PRESETS.classic;
    this.uniforms = {
      uTopCol: { value: new THREE.Color(p0.topCol) },
      uMidCol: { value: new THREE.Color(p0.midCol) },
      uBotCol: { value: new THREE.Color(p0.botCol) },
      uBellyCol: { value: new THREE.Color(p0.bellyCol) },
      uHandCol: { value: new THREE.Color(p0.handCol) },
      uPadCol: { value: new THREE.Color(p0.padCol) },
      uScleraTop: { value: new THREE.Color(p0.scleraTop) },
      uScleraBot: { value: new THREE.Color(p0.scleraBot) },
      uPupilCol: { value: new THREE.Color(p0.pupilCol) },
      uIsDark: { value: p0.isDark },
      uLook: { value: new THREE.Vector2(0, 0) },
      uSneak: { value: 0 },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
    };

    this.shadow = new THREE.Mesh(
      new THREE.PlaneGeometry(1.96, 1.56),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.72 }),
    );
    this.shadow.rotation.x = -Math.PI / 2;
    this.shadow.position.set(0, 0.004, 0.08);
    this.frogRoot.add(this.shadow);

    // 1) Asymmetric Sculpted Hunchbacked Beer-Belly Body Lathe
    const curve = new THREE.CatmullRomCurve3(
      FROG_PROFILE_PTS.map(([r, y]) => new THREE.Vector3(r, y, 0)),
      false,
      'centripetal',
    );
    const profile = curve.getSpacedPoints(52).map((q) => new THREE.Vector2(Math.max(0, q.x), q.y));
    profile[0].x = 0;
    profile[profile.length - 1].x = 0;

    this.bodyGeo = new THREE.LatheGeometry(profile, 56);
    const bPos = this.bodyGeo.attributes.position;
    for (let i = 0; i < bPos.count; i++) {
      const x = bPos.getX(i);
      const y = bPos.getY(i);
      let z = bPos.getZ(i) * 0.86;
      // Front beer-belly swell!
      const bellyW = Math.sin(clamp((y - 0.14) / 1.15, 0, 1) * Math.PI);
      if (z > 0) {
        z += bellyW * 0.25 * smoothstep(0.0, 0.24, z);
      }
      // Subtle neck hunch & protruding tiny frog snout shelf!
      z += smoothstep(1.24, 1.92, y) * 0.13;
      const snoutW = Math.sin(clamp((y - 1.57) / 0.17, 0, 1) * Math.PI);
      if (z > 0.05) {
        z += snoutW * 0.105 * smoothstep(0.05, 0.28, z);
      }
      bPos.setXYZ(i, x, y, z);
    }
    this.bodyGeo.computeVertexNormals();
    this.bodyRest = new Float32Array(bPos.array);
    this.bodyGeo.setAttribute('rest', new THREE.BufferAttribute(this.bodyRest, 3));

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, createFrogBodyMaterial(this.uniforms));
    this.frogRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    // Dedicated interactive belly hit sphere (clicking the belly triggers 捧腹大笑!)
    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const bellyHit = new THREE.Mesh(new THREE.SphereGeometry(0.48, 12, 10), invMat);
    bellyHit.position.set(0, 0.72, 0.44);
    this.frogRoot.add(bellyHit);
    this._regHit(bellyHit, 'belly');

    // 2) Webbed Dark-Brown Frog Feet at Base
    this.limbMat = createFrogLimbMaterial(this.uniforms);
    this.padMat = createFrogLimbMaterial(this.uniforms, 'uPadCol');
    this.feet = [];
    for (const s of [-1, 1]) {
      const foot = buildFrogFoot(s, this.limbMat, this.padMat);
      const bx = s * 0.38;
      const by = 0.045;
      const bz = 0.24;
      foot.position.set(bx, by, bz);
      foot.rotation.y = s * 0.28;
      this.frogRoot.add(foot);
      this.feet.push({ mesh: foot, bx, by, bz });
      this._regHit(foot, 'body');
    }

    // 3) Small Head Mount (Bulging Sneaky Eyes + Deadpan Slit + Laugh Maw + ^ ^ Laugh Eyes)
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, HEAD_CY, 0.12);
    this.frogRoot.add(this.headMount);

    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.38, 12, 10), invMat);
    headHit.position.set(0, 0.06, 0.12);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    // Bulging glossy frog eyes + thick ^ ^ crescent laugh arcs
    this.eyes = [];
    this.laughArcMat = new THREE.MeshBasicMaterial({ color: '#1B1410' });
    const eyeGeo = new THREE.SphereGeometry(0.136, 24, 18);
    for (const s of [-1, 1]) {
      const ex = s * 0.185;
      const ey = 0.075;
      const ez = 0.225;
      const eyeMesh = new THREE.Mesh(eyeGeo, createFrogEyeMaterial(s, this.uniforms));
      eyeMesh.position.set(ex, ey, ez);
      eyeMesh.scale.set(0.96, 1.0, 0.92);

      // Upturned thick ^ crescent squeezed-shut laugh eye (exact match to Image 2!)
      const laughArc = new TaperTube3D(18, 6, this.laughArcMat, 16);
      laughArc.update(
        (t, out) => {
          const lx = ex + mix(-0.125, 0.125, t);
          const ly = ey - 0.015 + 0.056 * Math.sin(t * Math.PI);
          out.set(lx, ly, ez + 0.145 - Math.abs(t - 0.5) * 0.04);
        },
        (t) => 0.020 + 0.008 * Math.sin(t * Math.PI),
      );
      laughArc.mesh.visible = false;

      // Closed sleepy arc (low battery / sleep / privacy)
      const closedArc = new TaperTube3D(18, 6, this.laughArcMat, 16);
      closedArc.update(
        (t, out) => {
          const lx = ex + mix(-0.120, 0.120, t);
          const ly = ey - 0.032 * Math.sin(t * Math.PI);
          out.set(lx, ly, ez + 0.145 - Math.abs(t - 0.5) * 0.04);
        },
        (t) => 0.016 + 0.006 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      this.headMount.add(eyeMesh, laughArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, laughArc: laughArc.mesh, closedArc: closedArc.mesh });
    }

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.11, 10, 8), invMat);
    noseHit.position.set(0, -0.02, 0.42);
    this.headMount.add(noseHit);
    this._regHit(noseHit, 'nose');

    // Deadpan flat frog mouth line cleanly flush on the protruding snout (Image 1!)
    const mouthLineMat = new THREE.MeshBasicMaterial({ color: '#281810' });
    this.flatMouth = new TaperTube3D(20, 4, mouthLineMat, 14);
    this.flatMouth.update(
      (t, out) => {
        const u = t * 2 - 1;
        const x = u * 0.145;
        const y = -0.092 + 0.004 * Math.cos(u * 1.4);
        const z = 0.425 - (u * u) * 0.075;
        out.set(x, y, z);
      },
      (t) => 0.010 * (0.75 + 0.25 * Math.sin(t * Math.PI)),
    );
    this.headMount.add(this.flatMouth.mesh);

    // Two tiny nostrils + soft cheek blush (cuteness details)
    const nostrilMat = new THREE.MeshBasicMaterial({ color: '#3A2618', transparent: true, opacity: 0.7 });
    for (const s of [-1, 1]) {
      const n = new THREE.Mesh(new THREE.SphereGeometry(0.012, 10, 8), nostrilMat);
      n.scale.set(1.25, 0.8, 0.6);
      n.position.set(s * 0.048, -0.03, 0.43);
      this.headMount.add(n);
    }
    this.blushMat = new THREE.MeshBasicMaterial({ map: makeBlushTexture(), transparent: true, depthWrite: false, opacity: 0.5 });
    this.blushes = [];
    for (const s of [-1, 1]) {
      const b = new THREE.Mesh(new THREE.PlaneGeometry(0.15, 0.085), this.blushMat);
      b.position.set(s * 0.255, -0.085, 0.385);
      b.rotation.y = s * 0.55;
      b.renderOrder = 9;
      this.headMount.add(b);
      this.blushes.push(b);
    }

    // Subtle open talking frog mouth (Voice mode)
    this.talkMouthGroup = new THREE.Group();
    const talkCavity = new THREE.Mesh(new THREE.CircleGeometry(0.072, 18), new THREE.MeshBasicMaterial({ color: '#3E151B' }));
    talkCavity.scale.set(1.4, 0.85, 1);
    const talkTongue = new THREE.Mesh(new THREE.CircleGeometry(0.040, 12), new THREE.MeshBasicMaterial({ color: '#F67C92' }));
    talkTongue.position.y = -0.026;
    this.talkMouthGroup.add(talkCavity, talkTongue);
    this.talkMouthGroup.position.set(0, -0.098, 0.425);
    this.talkMouthGroup.visible = false;
    this.headMount.add(this.talkMouthGroup);

    // Legendary Wide Tooth-Baring "捧腹大笑" Open Maw (Image 2!)
    this.laughMouthGroup = new THREE.Group();
    const mawShape = new THREE.Shape();
    mawShape.moveTo(-0.21, 0.065);
    mawShape.quadraticCurveTo(0.0, 0.10, 0.21, 0.065);
    mawShape.quadraticCurveTo(0.185, -0.175, 0.0, -0.215);
    mawShape.quadraticCurveTo(-0.185, -0.175, -0.21, 0.065);
    const mawMesh = new THREE.Mesh(
      new THREE.ShapeGeometry(mawShape, 18),
      new THREE.MeshBasicMaterial({ color: '#2B0D12', side: THREE.DoubleSide }),
    );
    // Curved crisp white upper teeth row!
    const teethShape = new THREE.Shape();
    teethShape.moveTo(-0.178, 0.052);
    teethShape.quadraticCurveTo(0.0, 0.084, 0.178, 0.052);
    teethShape.lineTo(0.158, 0.008);
    teethShape.quadraticCurveTo(0.0, 0.036, -0.158, 0.008);
    teethShape.closePath();
    const upperTeeth = new THREE.Mesh(
      new THREE.ShapeGeometry(teethShape, 16),
      new THREE.MeshBasicMaterial({ color: '#FFFDF8', side: THREE.DoubleSide }),
    );
    upperTeeth.position.z = 0.005;
    // Lower tiny white teeth + pink laughing tongue!
    const lowerTeeth = new THREE.Mesh(
      new THREE.PlaneGeometry(0.15, 0.028),
      new THREE.MeshBasicMaterial({ color: '#FFFDF8' }),
    );
    lowerTeeth.position.set(0, -0.162, 0.005);
    const laughTongue = new THREE.Mesh(
      new THREE.CircleGeometry(0.085, 16),
      new THREE.MeshBasicMaterial({ color: '#F06A82' }),
    );
    laughTongue.scale.set(1.15, 0.85, 1);
    laughTongue.position.set(0, -0.115, 0.004);
    this.laughMouthGroup.add(mawMesh, upperTeeth, lowerTeeth, laughTongue);
    this.laughMouthGroup.position.set(0, -0.110, 0.422);
    this.laughMouthGroup.visible = false;
    this.headMount.add(this.laughMouthGroup);

    // 4) Arms with Cocoa Wrist Gradient & 4-Finger Articulated Frog Hands!
    this.armMat = createFrogArmMaterial(this.uniforms);
    this.arms = [];
    this.hands = [];
    this.handSprings = [
      new Spring3D(-0.34, 0.72, 0.80, 7.2, 0.60),
      new Spring3D(0.34, 0.72, 0.80, 7.2, 0.60),
    ];
    this.pawPressAmt = [0, 0];
    this.handClasp = [1, 1];
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(16, 10, this.armMat, 18);
      const hand = buildFrogHand(s, this.limbMat, this.padMat);
      this.frogRoot.add(armTube.mesh, hand);
      this.arms.push(armTube);
      this.hands.push(hand);
      this._regHit(armTube.mesh, 'body');
      this._regHit(hand, 'body');
    }

    // Scaled accessory mount on small frog head (so media headphones & glasses fit!)
    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, -0.02, 0.0);
    this.accessoryMount.scale.set(0.68, 0.76, 0.78);
    this.headMount.add(this.accessoryMount);

    this.leanSpring = new Spring1D(0, 3.8, 0.66);
    this.tiltSpring = new Spring1D(0, 3.6, 0.64);
    this.nodSpring = new Spring1D(0, 5.0, 0.52);
    this.squashSpring = new Spring1D(0, 4.6, 0.50);

    // Autonomous "偷瞄" sneaky-eye state machine
    this.sneakDir = -1;
    this.sneakNextAt = 0.0;
    this.sneakUntil = 99.0; // start idle with sneaky peek vibe!
    this.sneakAmt = 0;
    this._skinId = 'classic';
  }

  setSkin(skinId) {
    const p = FROG_SKIN_PRESETS[skinId] || FROG_SKIN_PRESETS.classic;
    this._skinId = FROG_SKIN_PRESETS[skinId] ? skinId : 'classic';
    this.uniforms.uTopCol.value.set(p.topCol);
    this.uniforms.uMidCol.value.set(p.midCol);
    this.uniforms.uBotCol.value.set(p.botCol);
    this.uniforms.uBellyCol.value.set(p.bellyCol);
    this.uniforms.uHandCol.value.set(p.handCol);
    this.uniforms.uPadCol.value.set(p.padCol);
    this.uniforms.uScleraTop.value.set(p.scleraTop);
    this.uniforms.uScleraBot.value.set(p.scleraBot);
    this.uniforms.uPupilCol.value.set(p.pupilCol);
    this.uniforms.uIsDark.value = p.isDark;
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
    const sp = this.handSprings[pawIdx];
    this.frogRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.5;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.48, HEAD_CY + 0.34, 0.25);
    this.frogRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.10, 0.38);
    this.headMount.localToWorld(out);
    return out;
  }

  update(state, dt, now) {
    const {
      mode, level, typingBlend, listenBlend, mousing, mouseTopWorld, lbtn, rbtn,
      lookX, lookY, blink, happy, laugh = 0, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld, demoScene,
    } = state;

    const laughBlend = clamp(Math.max(laugh, state.eating ? 0 : happy * 0.9), 0, 1); // hold the snack, don't belly-laugh
    const breath = Math.sin(now * 2.4);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;

    // Autonomous "偷瞄" (sneaky side-eye glance) during calm/typing/mousing!
    if (!demoScene && now >= this.sneakNextAt) {
      this.sneakDir = Math.random() < 0.5 ? -1 : 1;
      this.sneakUntil = now + 1.4 + Math.random() * 1.4;
      this.sneakNextAt = this.sneakUntil + 1.4 + Math.random() * 2.2;
    }
    const isSneakWindow = (demoScene === 'idle') || (mode === 'idle' && now < this.sneakUntil);
    const wantSneak = (isSneakWindow && laughBlend < 0.2 && angry < 0.2 && dizzy < 0.2 && mode !== 'sleep') ? 1 : 0;
    this.sneakAmt = approach(this.sneakAmt, wantSneak, 8, dt);

    const bellyJiggle = laughBlend * Math.sin(now * 28.0) * 0.055;
    const hunch = laughBlend * 0.24;
    const targetLean = (listenBlend * 0.10) + (typingBlend * 0.05) + (mousing ? -0.14 : 0)
      + (this.sneakAmt * this.sneakDir * 0.09) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.06) + (curious * 0.14) + (mousing ? 0.05 : 0) + (musicBeat * 0.06)
      + (this.sneakAmt * -this.sneakDir * 0.08) + (laughBlend * Math.sin(now * 14.0) * 0.08)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12);
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (laughBlend * 0.14) + (puff * -0.05) + (breath * 0.015);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025 + laughBlend * Math.abs(Math.sin(now * 16)) * 0.08, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.26);

    // Deform entire frog silhouette cleanly (including laugh belly jiggle & neck hunch!)
    const pos = this.bodyGeo.attributes.position;
    const rest = this.bodyRest;
    const xWiden = 1 + squash * 0.32 + puff * 0.08 + breath * 0.012 + bellyJiggle * 0.6;
    const zWiden = 1 + squash * 0.24 + breath * 0.012 + bellyJiggle * 1.1;
    for (let i = 0; i < pos.count; i++) {
      const rx = rest[i * 3];
      const ry = rest[i * 3 + 1];
      const rz = rest[i * 3 + 2];
      const u = clamp(ry / BODY_H, 0, 1);
      const sw = u * u * (3 - 2 * u);
      const bellyBand = smoothstep(0.08, 0.42, u) * (1 - 0.65 * smoothstep(0.55, 0.88, u));
      const xScale = mix(1.0, xWiden, bellyBand);
      const zScale = mix(1.0, zWiden, bellyBand);
      const neckBend = smoothstep(0.45, 0.92, u);
      const x = rx * xScale + lean * sw * 0.40;
      const y = ry * (1 - squash * 0.20 * smoothstep(0.15, 0.95, u)) - hunch * 0.55 * neckBend - Math.abs(nod) * 0.06 * neckBend;
      const z = rz * zScale + typingBlend * 0.06 * sw + hunch * 0.52 * neckBend;
      pos.setXYZ(i, x, y, z);
    }
    pos.needsUpdate = true;

    // Follow upper head transform identically for bulging eyes & mouths!
    const headBend = smoothstep(0.45, 0.92, HEAD_CY / BODY_H);
    this.headMount.position.set(
      lean * 0.36,
      HEAD_CY * (1 - squash * 0.16) - hunch * 0.42 * headBend - Math.abs(nod) * 0.05,
      0.12 + typingBlend * 0.05 + hunch * 0.46 * headBend,
    );
    const sneakYaw = this.sneakAmt * -this.sneakDir * 0.14;
    this.headMount.rotation.set(
      typingBlend * 0.06 + hunch * 0.45 + nod * 0.38,
      lookX * 0.14 + sneakYaw,
      tilt,
    );

    // Eyes: side-eye sneak look vs squeezed black ^ ^ arcs during belly laugh!
    const isSleep = mode === 'sleep';
    const showLaughEyes = laughBlend > 0.35 && dizzy < 0.2;
    const showClosedEyes = (isSleep || privacy > 0.5 || blink > 0.72) && !showLaughEyes && dizzy < 0.2;

    const effLookX = this.sneakAmt > 0.2 ? mix(lookX, this.sneakDir * 0.92, this.sneakAmt) : lookX;
    const effLookY = this.sneakAmt > 0.2 ? mix(lookY, 0.12, this.sneakAmt) : lookY;
    this.uniforms.uLook.value.set(clamp(effLookX, -1, 1), clamp(effLookY, -1, 1));
    this.uniforms.uSneak.value = this.sneakAmt;
    this.uniforms.uAngry.value = angry;
    this.uniforms.uSleepy.value = isSleep ? 0.72 : hwMode === 'low_battery' ? 0.45 : 0;
    this.uniforms.uCurious.value = curious;
    this.uniforms.uDizzy.value = dizzy;
    this.uniforms.uDizzyPhase.value = dizzyPhase;
    this.uniforms.uCrossEye.value = boop;

    for (const eye of this.eyes) {
      eye.mesh.visible = !showLaughEyes && !showClosedEyes;
      eye.laughArc.visible = showLaughEyes;
      eye.closedArc.visible = showClosedEyes;
    }

    // Mouth: wide tooth-baring 捧腹大笑 maw vs talking oval vs deadpan straight frog line!
    const mouthOpen = clamp(Math.max(level * 1.15 * listenBlend, state.mouthExtra || 0), 0, 1);
    if (showLaughEyes) {
      this.laughMouthGroup.visible = true;
      const laughPulse = demoScene === 'laugh' ? 1.05 : 0.85 + 0.28 * Math.abs(Math.sin(now * 16.0));
      this.laughMouthGroup.scale.set(1.0 + 0.08 * laughPulse, laughPulse, 1);
      this.talkMouthGroup.visible = false;
      this.flatMouth.mesh.visible = false;
    } else if (mouthOpen > 0.10 && privacy < 0.5) {
      this.laughMouthGroup.visible = false;
      this.talkMouthGroup.visible = true;
      this.talkMouthGroup.scale.set(0.75 + mouthOpen * 0.45, 0.35 + mouthOpen * 0.95, 1);
      this.flatMouth.mesh.visible = false;
    } else {
      this.laughMouthGroup.visible = false;
      this.talkMouthGroup.visible = false;
      this.flatMouth.mesh.visible = true;
    }

    // Webbed feet
    const dragAmt = dragging ? 1.0 : 0.0;
    for (let i = 0; i < this.feet.length; i++) {
      const f = this.feet[i];
      const sw = Math.sin(now * 9 + i) * 0.08 * dragAmt + clamp(-dragVx * 0.02, -0.16, 0.16) * dragAmt;
      f.mesh.position.set(f.bx + sw, f.by - 0.10 * dragAmt, f.bz);
      f.mesh.rotation.z = sw * 1.5;
    }

    // Articulated 4-Finger Brown Frog Hands:
    // - Clutching & shaking center of beer belly in laugh mode (Image 2)!
    // - Clasping sides of protruding belly in sneaky idle mode (Image 1)!
    // - Striking real mechanical keys / sliding wireless mouse / holding mic!
    const tmpTarget = new THREE.Vector3();
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.handSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = (i === 0) && mousing && mouseTopWorld && privacy < 0.5 && !dragging && laughBlend < 0.35;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse && laughBlend < 0.35;
      const wantClasp = !useMouse && !useKey && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !(listenBlend > 0.35 && i === 1);
      this.handClasp[i] = approach(this.handClasp[i], wantClasp ? 1 : 0, wantClasp ? 10 : 18, dt);

      if (privacy > 0.5) {
        sp.target.set(s * 0.22, HEAD_CY - 0.04, 0.54);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.72, HEAD_CY - 0.06 + Math.sin(now * 12) * 0.12, 0.38);
      } else if (dragging) {
        sp.target.set(s * 0.62 + Math.sin(now * 10 + i) * 0.05, 0.76, 0.44);
      } else if (laughBlend > 0.35) {
        // Clutching squarely ON TOP of the center of the shaking beer belly (Image 2)!
        const pump = demoScene === 'laugh' ? 0.0 : Math.sin(now * 18 + i * 0.4) * 0.045;
        sp.target.set(s * 0.16, 0.64 + pump, 0.88 + bellyJiggle);
      } else if (useMouse) {
        this.frogRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        const clickDrop = (lbtn || rbtn) ? -0.025 : 0.0;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.035 + clickDrop, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.frogRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        const hop = Math.sin(this.pawPressAmt[i] * Math.PI) * 0.16;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.035 + hop, tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.frogRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        // Classic Image-1 resting belly clasp cleanly OUTSIDE the round belly!
        sp.target.set(s * 0.26, 0.72 + breath * 0.015, 0.84);
      }

      const handLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.40 + lean * 0.20, 1.04 - squash * 0.08 - hunch * 0.12, 0.14 + hunch * 0.18);
      const clasp = this.handClasp[i];
      const flareOut = s * mix(0.14, 0.38, clasp); // smooth round elbows bowing cleanly outside the wide belly!
      const c1 = new THREE.Vector3().lerpVectors(shoulder, handLocal, 0.36).add(
        useMouse
          ? new THREE.Vector3(-0.10, -0.06, 0.16)
          : new THREE.Vector3(flareOut, -0.10, mix(0.14, 0.28, clasp)),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, handLocal, 0.72).add(
        useMouse
          ? new THREE.Vector3(-0.04, 0.05, 0.08)
          : new THREE.Vector3(flareOut * 0.62, -0.05, mix(0.10, 0.22, clasp)),
      );

      this.arms[i].update(
        (u, out) => {
          const m = 1 - u;
          const m2 = m * m;
          const u2 = u * u;
          out.set(
            m2 * m * shoulder.x + 3 * m2 * u * c1.x + 3 * m * u2 * c2.x + u2 * u * handLocal.x,
            m2 * m * shoulder.y + 3 * m2 * u * c1.y + 3 * m * u2 * c2.y + u2 * u * handLocal.y,
            m2 * m * shoulder.z + 3 * m2 * u * c1.z + 3 * m * u2 * c2.z + u2 * u * handLocal.z,
          );
        },
        (u) => mix(0.124, 0.076, smoothstep(0.0, 0.90, u)),
      );

      this.hands[i].position.copy(handLocal);
      if (clasp > 0.5) {
        // Point all 4 brown fingers inward across the belly!
        this.hands[i].rotation.set(0.22, -s * 1.15, s * 0.22);
      } else {
        this.hands[i].rotation.set(0.08, Math.atan2(handLocal.x - c2.x, Math.max(0.1, handLocal.z - c2.z)) * 0.5, 0);
      }
    }
  }
}
