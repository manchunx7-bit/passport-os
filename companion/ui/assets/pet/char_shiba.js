/**
 * ShibaDog3D — Chibi Big-Head Collectible Shiba Inu companion:
 * - True 55% big-head / 45% plush seated torso vinyl-toy proportions
 * - Seamless GLSL Urajiro face coat + zero-muddy wrapped plush cream eyebrows & cheeks
 * - Wide-set expressive chestnut cabochon eyes + tiny nose + cheerful Shiba smile & bouncing pink tongue
 * - Thick canted rounded-triangle Shiba ears + 3D Japanese Karakusa / polka bandana scarf + donut tail
 * - 4 skins: 'red' (赤柴唐草), 'black' (黑柴红巾), 'cream' (奶白波点), 'sesame' (胡麻黄巾)
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  Spring1D,
  Spring3D,
  TaperTube3D,
  approach,
  buildMochiBodyLathe,
  clamp,
  createCabochonEyeMaterial,
  createSoftPlushMaterial,
  deformMochiBody,
  ellipsoidSurfaceZ,
  makeBandanaTexture,
  makeBlushTexture,
  makeEllipsoidPatchGeo,
  makeSoftShadowTexture,
  mix,
  radiusAtY,
  smoothstep,
} from './pet_props.js';

const TORSO_H = 0.98;
const HEAD_CY = 1.24;
const HEAD_RX = 0.73;
const HEAD_RY = 0.56;
const HEAD_RZ = 0.60;
const TORSO_Z = 0.86;

const SHIBA_TORSO_PTS = [
  [0.0, 0.0],
  [0.42, 0.008],
  [0.57, 0.08],
  [0.64, 0.26],
  [0.62, 0.48],
  [0.54, 0.72],
  [0.45, 0.90],
  [0.0, TORSO_H],
];

export const SHIBA_SKIN_PRESETS = {
  red: {
    fur: '#E69244',
    light: '#FFF6E6',
    tanPt: '#FFF6E6',
    earDark: '#C46822',
    earInner: '#F8C4BC',
    paw: '#FFF6E6',
    brow: '#FFF6E6',
    scarfBg: '#248A5A',
    scarfPat: '#F6F4E8',
    scarfStyle: 'karakusa',
    eyeTop: '#26170E',
    eyeBottom: '#6E4528',
    nose: '#1E1A18',
    mouth: '#4B3224',
    isDark: 0.0,
  },
  black: {
    fur: '#232630',
    light: '#FFF3DF',
    tanPt: '#E59B54',
    earDark: '#191C24',
    earInner: '#D49486',
    paw: '#E59B54',
    brow: '#EDAC68',
    scarfBg: '#D93B32',
    scarfPat: '#FFF6EA',
    scarfStyle: 'karakusa',
    eyeTop: '#2D1B10',
    eyeBottom: '#784D2E',
    nose: '#131418',
    mouth: '#5E4132',
    isDark: 1.0,
  },
  cream: {
    fur: '#F8F0E3',
    light: '#FFFCF7',
    tanPt: '#FFFCF7',
    earDark: '#E4CAA6',
    earInner: '#F8C8C2',
    paw: '#FFFCF7',
    brow: '#FFFCF7',
    scarfBg: '#3A8DE8',
    scarfPat: '#FFFFFF',
    scarfStyle: 'dots',
    eyeTop: '#2B1A10',
    eyeBottom: '#744C2E',
    nose: '#462F24',
    mouth: '#7D5E4C',
    isDark: 0.0,
  },
  sesame: {
    fur: '#A6784E',
    light: '#FFF4E2',
    tanPt: '#FFF4E2',
    earDark: '#6A4A2F',
    earInner: '#E4B8AC',
    paw: '#FFF0D8',
    brow: '#FFF4E2',
    scarfBg: '#E49F28',
    scarfPat: '#FFFDF5',
    scarfStyle: 'karakusa',
    eyeTop: '#24160E',
    eyeBottom: '#664126',
    nose: '#1D1816',
    mouth: '#4D3628',
    isDark: 0.0,
  },
};

function createShibaHeadMaterial(u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uFur: u.uFur,
      uLight: u.uLight,
      uTanPt: u.uTanPt,
      uIsDark: u.uIsDark,
    },
    vertexShader: `
      varying vec3 vLocal;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vLocal = position;
        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `,
    fragmentShader: `
      uniform vec3 uFur, uLight, uTanPt;
      uniform float uIsDark;
      varying vec3 vLocal;
      varying vec3 vNormal;
      varying vec3 vViewDir;

      void main() {
        vec3 col = uFur;
        vec3 p = vLocal;
        vec2 q = vec2(p.x / ${HEAD_RX.toFixed(2)}, p.y / ${HEAD_RY.toFixed(2)});
        float zFront = smoothstep(-0.08, 0.24, p.z / ${HEAD_RZ.toFixed(2)});

        // Iconic heart-dipped Shiba Urajiro cheek + lower face line!
        float archLimit = -0.06 - 0.14 * exp(-abs(q.x) * 3.8) + 0.24 * pow(clamp(abs(q.x), 0.0, 1.0), 1.6);
        float urajiro = (1.0 - smoothstep(archLimit - 0.12, archLimit + 0.06, q.y)) * zFront;
        // Center muzzle kiss
        float muz = 1.0 - smoothstep(0.24, 0.42, length((q - vec2(0.0, -0.20)) / vec2(0.42, 0.34)));
        float mask = max(urajiro, muz * zFront);

        if (uIsDark > 0.5) {
          float chinWhite = (1.0 - smoothstep(-0.48, -0.28, q.y)) * (1.0 - smoothstep(0.28, 0.52, abs(q.x))) * zFront;
          col = mix(col, uTanPt, mask * 0.92);
          col = mix(col, uLight, max(chinWhite, muz * zFront * 0.85));
        } else {
          col = mix(col, uLight, mask * 0.96);
        }

        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float fillLit = dot(n, vec3(0.7510, 0.3108, 0.5827));

        if (uIsDark > 0.5 && mask < 0.3) {
          col += vec3(0.018, 0.020, 0.026) * (pow(max(0.0, keyLit), 1.6) + max(0.0, fillLit) * 0.18);
          col += vec3(0.030, 0.033, 0.042) * pow(1.0 - ndv, 2.5);
        } else {
          float wrap = keyLit * 0.5 + 0.5;
          col *= mix(0.89, 1.06, smoothstep(0.08, 0.92, wrap));
          col += vec3(0.030, 0.026, 0.022) * max(0.0, keyLit) * 0.42;
          col += vec3(0.018, 0.018, 0.022) * pow(1.0 - ndv, 2.6) * 0.42;
        }
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function createShibaTorsoMaterial(u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uFur: u.uFur,
      uLight: u.uLight,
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
      uniform vec3 uFur, uLight;
      uniform float uIsDark;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      void main() {
        vec3 col = uFur;
        float ang = abs(atan(vRest.x, vRest.z));
        float bib = (1.0 - smoothstep(0.45, 0.72, ang));
        col = mix(col, uLight, bib * 0.96);

        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float wrap = keyLit * 0.5 + 0.5;
        float baseAO = mix(0.88, 1.0, smoothstep(0.0, 0.22, vRest.y));
        if (uIsDark > 0.5 && bib < 0.35) {
          col += vec3(0.018, 0.020, 0.026) * pow(max(0.0, keyLit), 1.6);
          col += vec3(0.028, 0.032, 0.042) * pow(1.0 - ndv, 2.5);
        } else {
          col *= mix(0.89, 1.06, smoothstep(0.08, 0.92, wrap)) * baseAO;
          col += vec3(0.028, 0.025, 0.021) * max(0.0, keyLit) * 0.38;
        }
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

function createShibaEarMaterial(u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uEarDark: u.uEarDark,
      uEarInner: u.uEarInner,
    },
    vertexShader: `
      varying vec3 vPos;
      varying vec3 vNormal;
      void main() {
        vPos = position;
        vNormal = normalize(normalMatrix * normal);
        gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
      }
    `,
    fragmentShader: `
      uniform vec3 uEarDark, uEarInner;
      varying vec3 vPos;
      varying vec3 vNormal;
      void main() {
        float rMax = mix(0.24, 0.0, clamp((vPos.y + 0.04) / 0.38, 0.0, 1.0));
        float inner = (1.0 - smoothstep(0.42, 0.56, abs(vPos.x) / max(rMax, 0.001)))
                    * smoothstep(0.02, 0.08, vPos.y)
                    * (1.0 - smoothstep(0.22, 0.28, vPos.y))
                    * smoothstep(-0.02, 0.05, vPos.z);
        vec3 col = mix(uEarDark, uEarInner, inner * 0.86);
        float keyLit = dot(normalize(vNormal), vec3(-0.2785, 0.7361, 0.6167));
        float wrap = keyLit * 0.5 + 0.5;
        col *= mix(0.90, 1.06, smoothstep(0.10, 0.92, wrap));
        gl_FragColor = vec4(col, 1.0);
        #include <colorspace_fragment>
      }
    `,
  });
}

export class ShibaDog3D {
  constructor() {
    this.id = 'shiba';
    this.root = new THREE.Group();
    this.chibiRoot = new THREE.Group();
    this.chibiRoot.scale.setScalar(0.94);
    this.root.add(this.chibiRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    const p0 = SHIBA_SKIN_PRESETS.red;
    this.uniforms = {
      uFur: { value: new THREE.Color(p0.fur) },
      uLight: { value: new THREE.Color(p0.light) },
      uTanPt: { value: new THREE.Color(p0.tanPt) },
      uEarDark: { value: new THREE.Color(p0.earDark) },
      uEarInner: { value: new THREE.Color(p0.earInner) },
      uIsDark: { value: p0.isDark },
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uPupilCol: { value: new THREE.Color('#0E0907') },
      uLashCol: { value: new THREE.Color('#241712') },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.50, 0.66) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: 1.05 },
      uLimbalAmt: { value: 0.24 },
    };

    this.shadow = new THREE.Mesh(
      new THREE.PlaneGeometry(1.88, 1.48),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.70 }),
    );
    this.shadow.rotation.x = -Math.PI / 2;
    this.shadow.position.set(0, 0.004, 0.02);
    this.chibiRoot.add(this.shadow);

    // 1) Short plump seated chibi torso
    const { bodyGeo, bodyRest, outlinePts } = buildMochiBodyLathe(SHIBA_TORSO_PTS, TORSO_Z, 36, 48);
    this.bodyGeo = bodyGeo;
    this.bodyRest = bodyRest;
    this.torsoMesh = new THREE.Mesh(this.bodyGeo, createShibaTorsoMaterial(this.uniforms));
    this.chibiRoot.add(this.torsoMesh);
    this._regHit(this.torsoMesh, 'body');

    // Tucked cute hind paws
    this.hindPawMat = createSoftPlushMaterial(p0.paw);
    const hindGeo = new THREE.SphereGeometry(1, 18, 14);
    this.hindPaws = [];
    for (const s of [-1, 1]) {
      const hp = new THREE.Mesh(hindGeo, this.hindPawMat);
      hp.scale.set(0.175, 0.10, 0.16);
      const bx = s * 0.46;
      const by = 0.065;
      const bz = 0.30;
      hp.position.set(bx, by, bz);
      hp.rotation.y = s * 0.25;
      this.chibiRoot.add(hp);
      this.hindPaws.push({ mesh: hp, bx, by, bz });
      this._regHit(hp, 'body');
    }

    // 2) Japanese Karakusa Bandana Scarf around neck + triangle chest bib + LED medal
    this.collarGroup = new THREE.Group();
    this.collarY = 0.84;
    const neckR = radiusAtY(outlinePts, this.collarY);
    this.scarfTex = makeBandanaTexture(p0.scarfBg, p0.scarfPat, p0.scarfStyle);
    this.scarfMat = new THREE.MeshStandardMaterial({ map: this.scarfTex, roughness: 0.68 });

    const scarfBand = new TaperTube3D(32, 8, this.scarfMat, 4);
    scarfBand.update(
      (t, out) => {
        const a = mix(-1.45, 1.45, t);
        out.set(
          Math.sin(a) * (neckR + 0.038),
          0.014 * (1 - Math.cos(a)),
          Math.cos(a) * (neckR + 0.038) * TORSO_Z,
        );
      },
      (t) => 0.044 * (0.6 + 0.4 * Math.sin(t * Math.PI)),
    );
    this.collarGroup.add(scarfBand.mesh);

    // Cute triangular bandana bib in front
    const bibShape = new THREE.Shape();
    bibShape.moveTo(-0.22, 0.02);
    bibShape.quadraticCurveTo(0, 0.05, 0.22, 0.02);
    bibShape.quadraticCurveTo(0.12, -0.18, 0.0, -0.25);
    bibShape.quadraticCurveTo(-0.12, -0.18, -0.22, 0.02);
    const bibGeo = new THREE.ExtrudeGeometry(bibShape, { depth: 0.035, bevelEnabled: true, bevelSegments: 2, bevelSize: 0.015, bevelThickness: 0.015 });
    bibGeo.center();
    const bibMesh = new THREE.Mesh(bibGeo, this.scarfMat);
    bibMesh.position.set(0, -0.09, (neckR + 0.068) * TORSO_Z);
    bibMesh.rotation.x = -0.18;
    this.collarGroup.add(bibMesh);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, 0.0, (neckR + 0.095) * TORSO_Z);
    const medalBody = new THREE.Mesh(
      new THREE.CylinderGeometry(0.062, 0.062, 0.022, 22),
      new THREE.MeshStandardMaterial({ color: '#F0C04E', roughness: 0.25, metalness: 0.65 }),
    );
    medalBody.rotation.x = Math.PI / 2;
    medalBody.position.y = -0.062;
    this.pendantLedMat = new THREE.MeshBasicMaterial({ color: '#34D399' });
    const medalLed = new THREE.Mesh(new THREE.CircleGeometry(0.036, 18), this.pendantLedMat);
    medalLed.position.set(0, -0.062, 0.013);
    this.pendantPivot.add(medalBody, medalLed);
    this.collarGroup.add(this.pendantPivot);
    this.collarGroup.position.y = this.collarY;
    this.chibiRoot.add(this.collarGroup);

    // 3) Big Squishy Chibi Head Mount
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, HEAD_CY, 0.02);
    this.chibiRoot.add(this.headMount);

    const headGeo = new THREE.SphereGeometry(1, 48, 36);
    const hp = headGeo.attributes.position;
    for (let i = 0; i < hp.count; i++) {
      let x = hp.getX(i);
      let y = hp.getY(i);
      let z = hp.getZ(i);
      // Plump chubby Shiba lower-cheek flare!
      const cheekFlare = 1.0 + 0.08 * smoothstep(-0.6, 0.05, -y) * (1.0 - smoothstep(0.45, 0.95, Math.abs(y)));
      hp.setXYZ(i, x * HEAD_RX * cheekFlare, y * HEAD_RY, z * HEAD_RZ);
    }
    headGeo.computeVertexNormals();
    this.headMesh = new THREE.Mesh(headGeo, createShibaHeadMaterial(this.uniforms));
    this.headMount.add(this.headMesh);
    this._regHit(this.headMesh, 'head');

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.28, 10, 8), invMat);
    chinHit.position.set(0, -0.30, 0.44);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 4) Thick rounded-triangle chibi Shiba ears
    this.ears = [];
    const earGeo = this._buildEarGeo();
    const earMat = createShibaEarMaterial(this.uniforms);
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.42, 0.42, -0.02);
      g.rotation.set(-0.08, s * 0.08, -s * 0.28);
      const earMesh = new THREE.Mesh(earGeo, earMat);
      earMesh.scale.set(1.02, 0.96, 0.56);
      g.add(earMesh);
      this.headMount.add(g);
      this.ears.push({ group: g, s });
      this._regHit(earMesh, 'head');
    }

    // 5) Wide baby-face sparkling cabochon eyes + zero-shadow cream bean eyebrows + rosy blush
    this.eyes = [];
    this.brows = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2B1C16' });
    this.browMat = createSoftPlushMaterial(p0.brow);
    const blushMat = new THREE.MeshBasicMaterial({ map: makeBlushTexture(), transparent: true, depthWrite: false, opacity: 0.62 });

    const eyeY = -0.01;
    for (const s of [-1, 1]) {
      const lx = s * 0.255;
      const eyeGeo = makeEllipsoidPatchGeo(HEAD_RX, HEAD_RY, HEAD_RZ, lx, eyeY, 0.135, 0.135, 0.026, 18);
      const eyeMesh = new THREE.Mesh(eyeGeo, createCabochonEyeMaterial(s, this.uniforms, [0.92, 0.90], -0.05));
      eyeMesh.renderOrder = 10;

      const happyArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      happyArc.update(
        (t, out) => {
          const x = lx + mix(-0.115, 0.115, t);
          const y = eyeY - 0.008 + 0.046 * Math.sin(t * Math.PI);
          out.set(x, y, ellipsoidSurfaceZ(HEAD_RX, HEAD_RY, HEAD_RZ, x, y) + 0.030);
        },
        (t) => 0.012 + 0.004 * Math.sin(t * Math.PI),
      );
      happyArc.mesh.visible = false;

      const closedArc = new TaperTube3D(18, 6, this.lidArcMat, 14);
      closedArc.update(
        (t, out) => {
          const x = lx + mix(-0.115, 0.115, t);
          const y = eyeY - 0.036 * Math.sin(t * Math.PI);
          out.set(x, y, ellipsoidSurfaceZ(HEAD_RX, HEAD_RY, HEAD_RZ, x, y) + 0.030);
        },
        (t) => 0.012 + 0.004 * Math.sin(t * Math.PI),
      );
      closedArc.mesh.visible = false;

      const blushGeo = makeEllipsoidPatchGeo(HEAD_RX, HEAD_RY, HEAD_RZ, lx + s * 0.14, eyeY - 0.145, 0.105, 0.056, 0.020, 8);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      // Clean glowing plush bean eyebrow (zero muddy dark underside!)
      const brow = new THREE.Mesh(new THREE.SphereGeometry(0.048, 14, 10), this.browMat);
      brow.scale.set(1.28, 0.72, 0.45);
      const bx = s * 0.215;
      const by = eyeY + 0.175;
      brow.position.set(bx, by, ellipsoidSurfaceZ(HEAD_RX, HEAD_RY, HEAD_RZ, bx, by) + 0.014);
      brow.renderOrder = 12;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh, brow);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
      this.brows.push({ mesh: brow, s, bx, by });
    }

    // 6) Seamless subtle soft-cream muzzle cushion + glossy button nose + thin Shiba smile + pink tongue
    const noseY = -0.068;
    const noseZ = ellipsoidSurfaceZ(HEAD_RX, HEAD_RY, HEAD_RZ, 0, noseY);
    this.muzzleMat = createSoftPlushMaterial(p0.light);
    const muzzleCushion = new THREE.Mesh(new THREE.SphereGeometry(0.145, 20, 16), this.muzzleMat);
    muzzleCushion.scale.set(1.26, 0.78, 0.48);
    muzzleCushion.position.set(0, noseY - 0.038, noseZ - 0.010);
    this.headMount.add(muzzleCushion);

    this.noseMat = new THREE.MeshStandardMaterial({ color: p0.nose, roughness: 0.20, metalness: 0.12 });
    const noseMesh = new THREE.Mesh(new THREE.SphereGeometry(0.036, 14, 12), this.noseMat);
    noseMesh.scale.set(1.22, 0.85, 0.72);
    noseMesh.position.set(0, noseY, noseZ + 0.056);
    noseMesh.renderOrder = 13;
    this.headMount.add(noseMesh);

    const noseHit = new THREE.Mesh(new THREE.SphereGeometry(0.12, 10, 8), invMat);
    noseHit.position.copy(noseMesh.position);
    this.headMount.add(noseHit);
    this._regHit(noseHit, 'nose');

    this.mouthMat = new THREE.MeshBasicMaterial({ color: p0.mouth });
    this.mouthTube = new TaperTube3D(24, 4, this.mouthMat, 14);
    this.mouthTube.update(
      (t, out) => {
        const u = t * 2 - 1;
        const x = u * 0.090;
        const arch = Math.sin(Math.abs(u) * Math.PI);
        const y = noseY - 0.052 - arch * 0.020 + (u * u) * 0.028;
        // ride on the front of the muzzle cushion (ellipsoid 0.183 x 0.113 x 0.070) so the ω mouth is visible
        const ex = x / 0.183;
        const ey = (y - (noseY - 0.038)) / 0.113;
        const zc = 0.0696 * Math.sqrt(Math.max(0.0, 1.0 - ex * ex - ey * ey));
        out.set(x, y, noseZ - 0.010 + zc + 0.006);
      },
      (t) => 0.0088 * (0.65 + 0.35 * Math.sin(t * Math.PI)),
    );
    this.headMount.add(this.mouthTube.mesh);

    this.openMouthGroup = new THREE.Group();
    const openCavity = new THREE.Mesh(
      new THREE.CircleGeometry(0.052, 18),
      new THREE.MeshBasicMaterial({ color: '#4B1F24' }),
    );
    openCavity.scale.set(1.12, 0.88, 1);
    this.openMouthGroup.add(openCavity);
    this.openMouthGroup.position.set(0, noseY - 0.072, noseZ + 0.050);
    this.openMouthGroup.visible = false;
    this.headMount.add(this.openMouthGroup);

    this.tongueGroup = new THREE.Group();
    const tongueMesh = new THREE.Mesh(
      new THREE.CapsuleGeometry(0.024, 0.030, 8, 12),
      new THREE.MeshStandardMaterial({ color: '#FF849C', roughness: 0.38 }),
    );
    tongueMesh.scale.set(1.15, 1.0, 0.45);
    tongueMesh.position.set(0, -0.020, 0.01);
    this.tongueGroup.add(tongueMesh);
    this.tongueGroup.position.set(0, noseY - 0.068, noseZ + 0.054);
    this.tongueGroup.rotation.x = -0.35;
    this.tongueGroup.visible = false;
    this.headMount.add(this.tongueGroup);

    // 7) Short plump chibi arms & paws (smoothly tucked behind keyboard, reaching out cleanly!)
    this.armMat = createSoftPlushMaterial(p0.fur);
    this.pawMat = createSoftPlushMaterial(p0.paw);
    this.arms = [];
    this.paws = [];
    this.pawSprings = [
      new Spring3D(-0.22, 0.22, 0.50, 6.8, 0.64),
      new Spring3D(0.22, 0.22, 0.50, 6.8, 0.64),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    for (let i = 0; i < 2; i++) {
      const armTube = new TaperTube3D(16, 10, this.armMat, 18);
      const pawBall = new THREE.Mesh(new THREE.SphereGeometry(1, 16, 12), this.pawMat);
      pawBall.scale.set(0.130, 0.082, 0.122);
      pawBall.renderOrder = 20;
      this.chibiRoot.add(armTube.mesh, pawBall);
      this.arms.push(armTube);
      this.paws.push(pawBall);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pawBall, 'body');
    }

    // 8) Big bouncy curled Shiba donut tail riding clearly beside the hip
    this.tailMat = createSoftPlushMaterial(p0.fur);
    this.tailTipMat = createSoftPlushMaterial(p0.light);
    this.tailTube = new TaperTube3D(26, 10, this.tailMat, 2);
    this.tailTip = new THREE.Mesh(new THREE.SphereGeometry(0.115, 14, 12), this.tailTipMat);
    this.chibiRoot.add(this.tailTube.mesh, this.tailTip);
    this._regHit(this.tailTube.mesh, 'tail');
    this._regHit(this.tailTip, 'tail');

    // Auto-scaled accessory mount (headphones & glasses match chibi head width/eyes!)
    this.accessoryMount = new THREE.Group();
    this.accessoryMount.position.set(0, -0.11, 0.06);
    this.accessoryMount.scale.set(1.16, 1.0, 1.05);
    this.headMount.add(this.accessoryMount);

    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.earPerk = 0;
    this.tailPhase = 0;
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this._skinId = 'red';
  }

  setSkin(skinId) {
    const p = SHIBA_SKIN_PRESETS[skinId] || SHIBA_SKIN_PRESETS.red;
    this._skinId = SHIBA_SKIN_PRESETS[skinId] ? skinId : 'red';
    this.uniforms.uFur.value.set(p.fur);
    this.uniforms.uLight.value.set(p.light);
    this.uniforms.uTanPt.value.set(p.tanPt);
    this.uniforms.uEarDark.value.set(p.earDark);
    this.uniforms.uEarInner.value.set(p.earInner);
    this.uniforms.uIsDark.value = p.isDark;
    this.uniforms.uEyeTop.value.set(p.eyeTop);
    this.uniforms.uEyeBottom.value.set(p.eyeBottom);
    this.browMat.uniforms.uColor.value.set(p.brow);
    this.muzzleMat.uniforms.uColor.value.set(p.light);
    this.hindPawMat.uniforms.uColor.value.set(p.paw);
    this.pawMat.uniforms.uColor.value.set(p.paw);
    this.armMat.uniforms.uColor.value.set(p.fur);
    this.armMat.uniforms.uIsDark.value = p.isDark;
    this.tailMat.uniforms.uColor.value.set(p.fur);
    this.tailMat.uniforms.uIsDark.value = p.isDark;
    this.tailTipMat.uniforms.uColor.value.set(p.isDark > 0.5 ? p.fur : p.light);
    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);

    const newTex = makeBandanaTexture(p.scarfBg, p.scarfPat, p.scarfStyle);
    if (this.scarfMat.map) this.scarfMat.map.dispose();
    this.scarfMat.map = newTex;
    this.scarfMat.needsUpdate = true;
  }

  _regHit(mesh, zone) {
    this.hitMeshes.push(mesh);
    this.zoneMap.set(mesh.uuid, zone);
  }

  _buildEarGeo() {
    const earPts = [
      [0.24, -0.04],
      [0.22, 0.04],
      [0.18, 0.14],
      [0.125, 0.24],
      [0.068, 0.31],
      [0.025, 0.345],
      [0.0, 0.355],
    ];
    const spline = new THREE.SplineCurve([
      new THREE.Vector2(0, earPts[0][1]),
      ...earPts.map(([r, y]) => new THREE.Vector2(r, y)),
    ]);
    return new THREE.LatheGeometry(spline.getSpacedPoints(20), 26);
  }

  triggerNod(impulse = 0.25) {
    this.nodSpring.v = clamp(this.nodSpring.v + impulse, -2.5, 2.5);
  }

  triggerSquash(impulse = -0.22) {
    this.squashSpring.v = clamp(this.squashSpring.v + impulse, -1.8, 1.8);
  }

  strikePaw(pawIdx, worldTarget) {
    const sp = this.pawSprings[pawIdx];
    this.chibiRoot.worldToLocal(sp.target.copy(worldTarget));
    sp.vel.y += 1.45;
    this.pawPressAmt[pawIdx] = 1.0;
  }

  getBubbleAnchorWorld(out = new THREE.Vector3()) {
    out.set(-0.55, HEAD_CY + 0.55, 0.2);
    this.chibiRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.14, 0.58);
    this.headMount.localToWorld(out);
    return out;
  }

  update(state, dt, now) {
    const {
      mode, level, typingBlend, listenBlend, mousing, mouseTopWorld, lbtn, rbtn,
      lookX, lookY, blink, happy, angry, curious, dizzy, dizzyPhase, boop, puff,
      privacy, dragging, dragVx, byeWave, hwMode, pawTargets, pawKeyActive, micHoldWorld,
    } = state;

    const breath = Math.sin(now * 2.5);
    const musicBeat = hwMode === 'media' ? Math.sin(now * 6.4) : 0;
    const targetLean = (listenBlend * 0.12) + (typingBlend * 0.06) + (mousing ? -0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.07) + (curious * 0.15) + (mousing ? 0.05 : 0) + (musicBeat * 0.06)
      + clamp(-dragVx * 0.03, -0.28, 0.28) + (dizzy * Math.sin(now * 8.5) * 0.12);
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.22);

    deformMochiBody(this.bodyGeo, this.bodyRest, TORSO_H, lean * 0.65, squash, puff, breath, typingBlend, nod);

    this.headMount.position.set(lean * 0.36, HEAD_CY * (1 - squash * 0.14) + nod * 0.08, 0.02 + typingBlend * 0.06);
    this.headMount.rotation.set(typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.40, lookX * 0.16, tilt);

    const targetPerk = clamp(listenBlend * (0.35 + 0.65 * level) + curious * 0.50 - (hwMode === 'low_battery' ? 0.40 : 0), -0.45, 0.95);
    this.earPerk = approach(this.earPerk, targetPerk, 10, dt);
    for (const ear of this.ears) {
      const droop = angry * 0.34 + (mode === 'sleep' ? 0.32 : 0);
      ear.group.rotation.z = -ear.s * (0.28 + droop - this.earPerk * 0.06);
      ear.group.rotation.x = -0.08 - this.earPerk * 0.08 + droop * 0.14;
    }

    const isSleep = mode === 'sleep';
    const showArcHappy = happy > 0.45 && dizzy < 0.2;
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
      eye.blush.material.opacity = clamp(0.42 + happy * 0.40 + listenBlend * 0.16, 0.28, 0.88);
    }
    for (const b of this.brows) {
      const lift = happy * 0.032 + curious * 0.030 - angry * 0.030 - (isSleep ? 0.02 : 0);
      b.mesh.position.y = b.by + lift;
      b.mesh.rotation.z = -b.s * (angry * 0.44 - happy * 0.18);
    }

    const mouthOpen = clamp(Math.max(level * 1.15 * listenBlend, state.mouthExtra || 0), 0, 1);
    const showTongue = (happy > 0.15 || typingBlend > 0.30 || mousing) && mouthOpen <= 0.10 && angry < 0.2 && !isSleep && privacy < 0.5;
    if (mouthOpen > 0.10 && privacy < 0.5) {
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

    const dragAmt = dragging ? 1.0 : 0.0;
    for (let i = 0; i < this.hindPaws.length; i++) {
      const hp = this.hindPaws[i];
      const swing = Math.sin(now * 9 + i) * 0.08 * dragAmt + clamp(-dragVx * 0.02, -0.18, 0.18) * dragAmt;
      hp.mesh.position.set(hp.bx + swing, hp.by - 0.10 * dragAmt, hp.bz);
      hp.mesh.rotation.z = swing * 1.8;
    }

    this.collarGroup.position.set(lean * 0.20, this.collarY * (1 - squash * 0.18), typingBlend * 0.04);
    this.collarGroup.rotation.z = tilt * 0.30;
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);
    if (hwMode === 'low_battery') this.pendantLedMat.color.set('#FF5C5C');
    else if (hwMode === 'media') this.pendantLedMat.color.set('#38BDF8');
    else if (hwMode === 'pomodoro') this.pendantLedMat.color.set('#FF6B35');
    else if (listenBlend > 0.2) this.pendantLedMat.color.set('#4EDCA0');
    else if (hwMode === 'offline') this.pendantLedMat.color.set('#64748B');
    else this.pendantLedMat.color.set('#34D399');

    // Cozy paws on keyboard, left wireless mouse, & right mic
    const tmpTarget = new THREE.Vector3();
    for (let i = 0; i < 2; i++) {
      const s = i === 0 ? -1 : 1;
      const sp = this.pawSprings[i];
      this.pawPressAmt[i] = approach(this.pawPressAmt[i], 0, 14, dt);

      const useMouse = (i === 0) && mousing && mouseTopWorld && privacy < 0.5 && !dragging;
      const useKey = Boolean(pawKeyActive && pawKeyActive[i]) && privacy < 0.5 && !dragging && !useMouse;
      const wantTuck = !useMouse && !useKey && privacy < 0.5 && !dragging && !(byeWave > 0.1 && i === 1) && !(listenBlend > 0.35 && i === 1);
      this.pawTuck[i] = approach(this.pawTuck[i], wantTuck ? 1 : 0, wantTuck ? 7 : 18, dt);
      const tuck = this.pawTuck[i];

      if (privacy > 0.5) {
        sp.target.set(s * 0.24, HEAD_CY - 0.02, 0.62);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.74, HEAD_CY + 0.06 + Math.sin(now * 12) * 0.12, 0.38);
      } else if (dragging) {
        sp.target.set(s * 0.32 + Math.sin(now * 10 + i) * 0.04, 0.45, 0.52);
      } else if (useMouse) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        const clickDrop = (lbtn || rbtn) ? -0.025 : 0.0;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.03 + clickDrop, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        const hop = Math.sin(this.pawPressAmt[i] * Math.PI) * 0.16;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.03 + hop, tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.chibiRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        sp.target.set(s * 0.22, 0.20 - (isSleep ? 0.04 : 0) + breath * 0.008, 0.48);
      }

      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.44 + lean * 0.18, 0.64 - squash * 0.06, 0.22);
      const flare = 1 - tuck * 0.85;
      const c1 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.38).add(
        useMouse
          ? new THREE.Vector3(-0.08, -0.08, 0.20)
          : new THREE.Vector3(s * 0.10 * flare, -0.04 + (1 - tuck) * 0.08, mix(0.15, 0.04, tuck)),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.72).add(
        useMouse
          ? new THREE.Vector3(-0.04, 0.07, 0.08)
          : new THREE.Vector3(s * 0.04 * flare, (1 - tuck) * 0.11, mix(0.10, 0.02, tuck)),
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
        (u) => mix(0.122, 0.090, smoothstep(0.0, 0.88, u)) * mix(1.0, 0.76, tuck * (1 - u * 0.4)),
      );
      this.paws[i].position.set(pawLocal.x, pawLocal.y - 0.008, pawLocal.z + 0.012);
      this.paws[i].scale.set(0.130 * mix(1.0, 0.92, tuck), 0.082 * mix(1.0, 0.92, tuck), 0.122 * mix(1.0, 0.92, tuck));
      this.paws[i].rotation.y = Math.atan2(pawLocal.x - c2.x, Math.max(0.1, pawLocal.z - c2.z)) * 0.42;
    }

    // Curled fluffy donut tail visibly waving on right side!
    const tailFreq = 4.2 + (happy * 5.2) + (typingBlend * 3.4) + (listenBlend * level * 3.8) + (hwMode === 'media' ? 3.2 : 0);
    this.tailPhase += dt * tailFreq;
    const wag = Math.sin(this.tailPhase) * (0.09 + happy * 0.10 + typingBlend * 0.05);
    let tipX = 0.70;
    let tipY = 0.62;
    let tipZ = -0.25;
    this.tailTube.update(
      (t, out) => {
        const ang = -0.4 + t * Math.PI * 1.45;
        const rad = mix(0.24, 0.16, t);
        const px = 0.60 + wag * t * 1.4 + Math.cos(ang) * rad * 0.45;
        const py = 0.46 + Math.sin(ang) * rad;
        const pz = -0.32 - Math.cos(ang) * rad * 0.78;
        out.set(px, py, pz);
        if (t > 0.95) {
          tipX = px;
          tipY = py;
          tipZ = pz;
        }
      },
      (t) => mix(0.132, 0.108, Math.abs(t - 0.5)),
    );
    this.tailTip.position.set(tipX, tipY, tipZ);
  }
}
