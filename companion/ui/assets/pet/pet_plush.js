/**
 * pet_plush.js — Shared KuroCat-inspired 3D Designer-Vinyl & Plush Engine.
 *
 * Provides:
 * - Continuous mochi-pear LatheGeometry builder + head-coupled spine deformation
 * - Unified GLSL plush fur shader (cat markings, shiba urajiro, lop rabbit, baby penguin)
 * - Multi-shell volumetric plush fuzz layer (3 body shells, 2 ear shells)
 * - Seamless shoulder-root arm push & alpha feathering (zero tube-insertion seams)
 * - Expressive cabochon eye shader (curved winged eyeliner, iris crescent, starlight catchlights)
 * - Sculpted 3D cheek tufts, ears ('cat' | 'shiba' | 'floppy'), plush paws, and minimal collar charms
 */

import * as THREE from '../vendor/three.module.min.js';
import { TaperTube3D, clamp, makeSoftShadowTexture, mix, smoothstep } from './pet_props.js';

export const MOCHI_BODY_H = 1.98;
export const MOCHI_HEAD_CY = 1.56;
export const MOCHI_Z_SCALE = 0.82;

export const MOCHI_PEAR_PTS = [
  [0.0, 0.0],
  [0.46, 0.006],
  [0.60, 0.06],
  [0.74, 0.19],
  [0.79, 0.43],
  [0.75, 0.67],
  [0.67, 0.91],
  [0.59, 1.12],
  [0.57, 1.32],
  [0.65, 1.50],
  [0.61, 1.69],
  [0.52, 1.87],
  [0.34, 1.948],
  [0.0, MOCHI_BODY_H],
];

export function buildMochiPearBody(profilePts = MOCHI_PEAR_PTS, zScale = MOCHI_Z_SCALE, steps = 48, radialSegs = 56) {
  const curve = new THREE.CatmullRomCurve3(
    profilePts.map(([r, y]) => new THREE.Vector3(r, y, 0)),
    false,
    'centripetal',
  );
  const outlinePts = curve.getSpacedPoints(200);
  const profile = curve.getSpacedPoints(steps).map((q) => new THREE.Vector2(Math.max(0, q.x), q.y));
  profile[0].x = 0;
  profile[profile.length - 1].x = 0;

  const bodyGeo = new THREE.LatheGeometry(profile, radialSegs);
  const bPos = bodyGeo.attributes.position;
  for (let i = 0; i < bPos.count; i++) {
    bPos.setZ(i, bPos.getZ(i) * zScale);
  }
  bodyGeo.computeVertexNormals();
  const bodyRest = new Float32Array(bPos.array);
  const bodyNormalRest = new Float32Array(bodyGeo.attributes.normal.array);
  bodyGeo.setAttribute('rest', new THREE.BufferAttribute(bodyRest, 3));

  const radiusAtY = (y) => {
    for (let i = 1; i < outlinePts.length; i++) {
      if (outlinePts[i].y >= y) {
        const a = outlinePts[i - 1];
        const b = outlinePts[i];
        const t = (y - a.y) / Math.max(1e-5, b.y - a.y);
        return mix(a.x, b.x, t);
      }
    }
    return 0;
  };

  const bodyH = profilePts[profilePts.length - 1][1];
  const surfaceZ = (x, headLocalY, headCy = MOCHI_HEAD_CY) => {
    const r = radiusAtY(clamp(headCy + headLocalY, 0.05, bodyH - 0.02));
    const inside = Math.max(0.01, r * r - x * x);
    return Math.sqrt(inside) * zScale;
  };

  return { bodyGeo, bodyRest, bodyNormalRest, outlinePts, radiusAtY, surfaceZ, bodyH };
}

export function deformMochiPearBody({
  bodyGeo,
  bodyRest,
  bodyNormalRest,
  bodyH = MOCHI_BODY_H,
  headCy = MOCHI_HEAD_CY,
  neckY = 1.12,
  lift = 0,
  crouch = 0,
  swing = 0,
  lean = 0,
  squash = 0,
  puff = 0,
  breath = 0,
  typingBlend = 0,
  nod = 0,
  headMatrix,
  headQuat,
  tmpVec,
}) {
  const pos = bodyGeo.attributes.position;
  const normals = bodyGeo.attributes.normal;
  const xWiden = 1 + squash * 0.40 + puff * 0.08 + breath * 0.012;
  const zWiden = 1 + squash * 0.28 + breath * 0.012;

  for (let i = 0; i < pos.count; i++) {
    const rx = bodyRest[i * 3];
    const ry = bodyRest[i * 3 + 1];
    const rz = bodyRest[i * 3 + 2];
    const u = clamp(ry / bodyH, 0, 1);
    const sw = u * u * (3 - 2 * u);
    const band = smoothstep(0.05, 0.55, u) * (1 - 0.35 * smoothstep(0.7, 1.0, u));
    const xScale = mix(1.0, xWiden, band);
    const faceFrontMask = ry > neckY + 0.03 && rz > 0 ? 0.0 : 1.0;
    const zScale = mix(1.0, zWiden, band * faceFrontMask);
    const drop = lift * clamp(1 - ry / neckY, 0, 1);
    const x = rx * xScale * (1 - drop * 0.27) + lean * sw * 0.44 + drop * swing * 0.55;
    const y = -drop * 0.23 - crouch * Math.min(1, ry / neckY)
      + ry * (1 - squash * 0.24 * smoothstep(0.15, 0.95, u)) - Math.abs(nod) * 0.07 * smoothstep(0.5, 1.0, u);
    const z = rz * zScale * (1 - drop * 0.2) + typingBlend * 0.07 * sw;

    if (ry > neckY) {
      const headWeight = smoothstep(neckY, neckY + 0.28, ry);
      tmpVec.set(rx, ry - headCy, rz).applyMatrix4(headMatrix);
      pos.setXYZ(i, mix(x, tmpVec.x, headWeight), mix(y, tmpVec.y, headWeight), mix(z, tmpVec.z, headWeight));
      tmpVec.fromArray(bodyNormalRest, i * 3).applyQuaternion(headQuat);
      normals.setXYZ(
        i,
        mix(bodyNormalRest[i * 3], tmpVec.x, headWeight),
        mix(bodyNormalRest[i * 3 + 1], tmpVec.y, headWeight),
        mix(bodyNormalRest[i * 3 + 2], tmpVec.z, headWeight),
      );
    } else {
      pos.setXYZ(i, x, y, z);
      normals.setXYZ(i, bodyNormalRest[i * 3], bodyNormalRest[i * 3 + 1], bodyNormalRest[i * 3 + 2]);
    }
  }
  pos.needsUpdate = true;
  normals.needsUpdate = true;
}

// The upper end stays inside the haunch. The foot follows the lower end.
export function addHangingLeg(root, material, foot) {
  const leg = new TaperTube3D(12, 14, material, 0);
  root.add(leg.mesh);
  foot.leg = leg;
}

export function poseFeet(feet, state, now, hop = 0) {
  const { lift, swing } = state;
  for (let i = 0; i < feet.length; i++) {
    const foot = feet[i];
    const s = i ? 1 : -1;
    const dx = swing * 0.95 + Math.sin(now * 3.7 + s * 0.4) * 0.032;
    const x = mix(foot.bx, s * 0.265 + dx, lift);
    const y = mix(foot.by + hop, -0.48 + 0.026 * Math.sin(now * 3 + i), lift);
    const z = mix(foot.bz, 0.14, lift);
    foot.mesh.position.set(x, y, z);
    foot.mesh.rotation.z = lift * (dx * 0.6 - s * 0.09);
    foot.mesh.rotation.x = lift * 1.09;
    foot.leg.mesh.visible = lift > 0.015;
    if (foot.leg.mesh.visible) {
      foot.leg.update((u, out) => {
        out.set(mix(s * 0.25 + swing * lift * 0.34, x, u), mix(0.16, y, u), mix(0.03, z, u));
      }, u => mix(0.163, 0.104, u));
    }
  }
}

export function makeCurvedFacePatchGeo(surfaceZ, cx, cy, rx, ry, lift, segs = 18, headCy = MOCHI_HEAD_CY) {
  const geo = new THREE.PlaneGeometry(rx * 2, ry * 2, segs, segs);
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = cx + pos.getX(i);
    const y = cy + pos.getY(i);
    pos.setXYZ(i, x, y, surfaceZ(x, y, headCy) + lift);
  }
  geo.computeVertexNormals();
  return geo;
}

export function makeSoftBlushTexture(rgb = '244, 146, 166') {
  const c = document.createElement('canvas');
  c.width = 64;
  c.height = 64;
  const ctx = c.getContext('2d');
  const g = ctx.createRadialGradient(32, 32, 2, 32, 32, 30);
  g.addColorStop(0, `rgba(${rgb}, 0.80)`);
  g.addColorStop(0.55, `rgba(${rgb}, 0.28)`);
  g.addColorStop(1, `rgba(${rgb}, 0)`);
  ctx.fillStyle = g;
  ctx.fillRect(0, 0, 64, 64);
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

export function createPlushPawGeo() {
  const geo = new THREE.SphereGeometry(1, 20, 14);
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i);
    const y = pos.getY(i);
    const z = pos.getZ(i);
    // Softly flattened bottom sole & plump rounded toe dome
    const flatBottom = y < 0 ? y * 0.58 : y;
    const widenFront = 1.0 + 0.08 * smoothstep(0.0, 0.8, z);
    pos.setXYZ(i, x * widenFront, flatBottom, z);
  }
  geo.computeVertexNormals();
  return geo;
}

const _WING_DOWN = new THREE.Vector3(0, -1, 0);
const _WING_DIR = new THREE.Vector3();

/**
 * Closed plump sculpted paddle wing/stub geometry along local -Y (embedded root at y=+0.06, blunt rounded tip at y=-length).
 * Bakes both `along` (0..1) and `rest` attributes so it renders seamlessly with PlushFurSystem('ARM') or ShaderMaterial.
 */
export function createPlushWingGeo(length = 0.56, width = 0.25, thickness = 0.16, segsY = 20, radialSegs = 20) {
  const positions = [];
  const along = [];
  const indices = [];
  const cols = radialSegs + 1;

  for (let iy = 0; iy <= segsY; iy++) {
    const u = iy / segsY;
    const y = mix(0.06, -length, u);
    const capRoot = u < 0.14 ? Math.sqrt(Math.max(0.02, 1 - ((0.14 - u) / 0.14) ** 2)) : 1.0;
    const capTip = u > 0.70 ? Math.sqrt(Math.max(0.0, 1 - ((u - 0.70) / 0.30) ** 2)) : 1.0;
    const bell = 0.78 + 0.26 * Math.sin(u * Math.PI * 0.92);
    const rx = (thickness * 0.5) * bell * capRoot * capTip;
    const rz = (width * 0.5) * bell * capRoot * capTip;
    for (let ix = 0; ix <= radialSegs; ix++) {
      const a = (ix / radialSegs) * Math.PI * 2;
      positions.push(Math.cos(a) * rx, y, Math.sin(a) * rz);
      along.push(u);
    }
  }
  for (let iy = 0; iy < segsY; iy++) {
    for (let ix = 0; ix < radialSegs; ix++) {
      const a = iy * cols + ix;
      const b = a + 1;
      const c = (iy + 1) * cols + ix;
      const d = c + 1;
      indices.push(a, b, c, b, d, c);
    }
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('along', new THREE.Float32BufferAttribute(along, 1));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  geo.setAttribute('rest', geo.attributes.position.clone());
  return geo;
}

/** Orient and scale a sculpted plush wing/stub from `shoulder` toward `target` with volume preservation. */
export function posePlushWing(mesh, shoulder, target, baseLen, minStretch = 0.84, maxStretch = 1.24, roll = 0) {
  mesh.position.copy(shoulder);
  _WING_DIR.subVectors(target, shoulder);
  const dist = _WING_DIR.length();
  if (dist > 1e-4) _WING_DIR.divideScalar(dist);
  else _WING_DIR.copy(_WING_DOWN);
  mesh.quaternion.setFromUnitVectors(_WING_DOWN, _WING_DIR);
  if (roll) mesh.rotateY(roll);
  const sy = clamp(dist / Math.max(0.1, baseLen), minStretch, maxStretch);
  const sw = clamp(1 / Math.sqrt(sy), 0.92, 1.08);
  mesh.scale.set(sw, sy, sw);
}

export function createContactShadow(w = 2.08, h = 1.66, opacity = 0.72) {
  const shadow = new THREE.Mesh(
    new THREE.PlaneGeometry(w, h),
    new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity }),
  );
  shadow.rotation.x = -Math.PI / 2;
  shadow.position.set(0, 0.004, 0.02);
  return shadow;
}

/**
 * Build sculpted 3D cat / shiba / floppy-rabbit ears with baked `rest` attributes.
 * Keeps seamless crown lighting and supports plush shell extrusion.
 */
export function buildEarLathe(shape = 'cat') {
  let earPts;
  if (shape === 'shiba') {
    // Thick, softly rounded-triangle upright Shiba ears
    earPts = [
      [0.24, -0.05],
      [0.225, 0.03],
      [0.19, 0.13],
      [0.14, 0.23],
      [0.082, 0.305],
      [0.035, 0.345],
      [0.0, 0.356],
    ];
  } else if (shape === 'redpanda') {
    // Plush rounded semi-circle Red Panda ears (wider dome, softer base)
    earPts = [
      [0.24, -0.05],
      [0.255, 0.02],
      [0.255, 0.10],
      [0.225, 0.185],
      [0.165, 0.255],
      [0.088, 0.295],
      [0.0, 0.308],
    ];
  } else if (shape === 'floppy') {
    // Soft plush hanging Holland-Lop rabbit ears framing cheeks gracefully downward
    earPts = [
      [0.070, 0.095],
      [0.125, 0.05],
      [0.158, -0.015],
      [0.180, -0.10],
      [0.205, -0.30],
      [0.205, -0.48],
      [0.162, -0.61],
      [0.090, -0.68],
      [0.0, -0.70],
    ];
  } else {
    // Classic KuroCat compact rounded cat ears
    earPts = [
      [0.255, -0.055],
      [0.232, 0.030],
      [0.195, 0.125],
      [0.145, 0.215],
      [0.088, 0.286],
      [0.040, 0.328],
      [0.014, 0.342],
      [0.0, 0.346],
    ];
  }

  const spline = new THREE.SplineCurve([
    new THREE.Vector2(0, shape === 'floppy' ? 0.11 : earPts[0][1]),
    ...earPts.map(([r, y]) => new THREE.Vector2(r, y)),
  ]);
  // LatheGeometry needs a base-to-crown profile for outward-facing normals.
  if (shape === 'floppy') spline.points.reverse();
  const geo = new THREE.LatheGeometry(spline.getSpacedPoints(24), 26);

  if (shape === 'floppy') {
    const pos = geo.attributes.position;
    for (let i = 0; i < pos.count; i++) {
      const x = pos.getX(i);
      const y = pos.getY(i);
      const z = pos.getZ(i);
      const droopU = 1 - smoothstep(-0.68, 0.05, y);
      // Gentle drape & slight forward curl at plush tips without flaring too wide
      pos.setXYZ(i, x * (1.0 + 0.04 * droopU), y, z * 0.66 + droopU * 0.13);
    }
    geo.computeVertexNormals();
  }
  geo.setAttribute('rest', geo.attributes.position.clone());
  return geo;
}

/**
 * Build sculpted 3D cheek fluff tufts along the lower cheek silhouette (breaks pure Lathe symmetry).
 * Bakes `rest` attributes in headMount-local space adjusted to body rest space (y + headCy).
 */
export function buildCheekTuftsGeo(headCy = MOCHI_HEAD_CY, widthMul = 1.0, scaleMul = 1.0) {
  const parts = [];
  const buildTuft = (side, curvePts, ryBase, rzBase) => {
    const curve = new THREE.CatmullRomCurve3(
      curvePts.map(([x, y, z]) => new THREE.Vector3(side * x * widthMul, y, z)),
      false,
      'centripetal',
    );
    const rings = 9;
    const radial = 12;
    const positions = [];
    const rests = [];
    const indices = [];
    const p = new THREE.Vector3();
    const tangent = new THREE.Vector3();
    const upRef = new THREE.Vector3(0, 1, 0);
    const binorm = new THREE.Vector3();
    const normY = new THREE.Vector3();

    for (let i = 0; i <= rings; i++) {
      const u = i / rings;
      curve.getPoint(u, p);
      curve.getTangent(u, tangent).normalize();
      binorm.crossVectors(tangent, upRef);
      if (binorm.lengthSq() < 1e-4) binorm.set(0, 0, 1);
      else binorm.normalize();
      normY.crossVectors(binorm, tangent).normalize();

      const taper = Math.pow(Math.max(0.02, 1.0 - u), 0.76) * (1.0 + 0.12 * Math.sin(u * Math.PI));
      const ry = (u === 1 ? 0.008 : ryBase * taper) * scaleMul;
      const rz = (u === 1 ? 0.007 : rzBase * taper) * scaleMul;

      for (let j = 0; j < radial; j++) {
        const a = (j / radial) * Math.PI * 2;
        const cy = Math.cos(a) * ry;
        const cz = Math.sin(a) * rz;
        const vx = p.x + normY.x * cy + binorm.x * cz;
        const vy = p.y + normY.y * cy + binorm.y * cz;
        const vz = p.z + normY.z * cy + binorm.z * cz;
        positions.push(vx, vy, vz);
        rests.push(vx, vy + headCy, vz);
      }
    }

    for (let i = 0; i < rings; i++) {
      for (let j = 0; j < radial; j++) {
        const nextJ = (j + 1) % radial;
        const a = i * radial + j;
        const b = i * radial + nextJ;
        const c = (i + 1) * radial + j;
        const d = (i + 1) * radial + nextJ;
        if (side > 0) {
          indices.push(a, c, b, b, c, d);
        } else {
          indices.push(a, b, c, b, d, c);
        }
      }
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
    geo.setAttribute('rest', new THREE.Float32BufferAttribute(rests, 3));
    geo.setIndex(indices);
    geo.computeVertexNormals();
    return geo;
  };

  for (const s of [-1, 1]) {
    parts.push(
      buildTuft(
        s,
        [
          [0.54, -0.06, 0.07],
          [0.61, -0.08, 0.04],
          [0.66, -0.11, 0.01],
          [0.68, -0.14, -0.02],
        ],
        0.058,
        0.054,
      ),
    );
    parts.push(
      buildTuft(
        s,
        [
          [0.50, -0.14, 0.08],
          [0.56, -0.17, 0.05],
          [0.61, -0.20, 0.02],
          [0.63, -0.225, 0.0],
        ],
        0.048,
        0.046,
      ),
    );
  }

  // Merge all tuft BufferGeometries
  let totalVerts = 0;
  for (const g of parts) totalVerts += g.attributes.position.count;
  const posArr = new Float32Array(totalVerts * 3);
  const normArr = new Float32Array(totalVerts * 3);
  const restArr = new Float32Array(totalVerts * 3);
  const idxArr = [];
  let vOff = 0;
  for (const g of parts) {
    posArr.set(g.attributes.position.array, vOff * 3);
    normArr.set(g.attributes.normal.array, vOff * 3);
    restArr.set(g.attributes.rest.array, vOff * 3);
    const idx = g.index.array;
    for (let k = 0; k < idx.length; k++) idxArr.push(idx[k] + vOff);
    vOff += g.attributes.position.count;
    g.dispose();
  }
  const merged = new THREE.BufferGeometry();
  merged.setAttribute('position', new THREE.BufferAttribute(posArr, 3));
  merged.setAttribute('normal', new THREE.BufferAttribute(normArr, 3));
  merged.setAttribute('rest', new THREE.BufferAttribute(restArr, 3));
  merged.setIndex(idxArr);
  return merged;
}

/**
 * Shared GLSL Plush Fur System across Cat, Shiba, Lop Rabbit, and Penguin.
 *
 * Species mode (`uSpecies`):
 *   0 = Cat (calico / ginger tabby / british blue / ragdoll colourpoint)
 *   1 = Shiba Inu (heart-dipped urajiro face + bib + dark velvet option)
 *   2 = Lop Rabbit (soft cream cheek/muzzle/tummy frosting + ear tip shading)
 *   3 = Baby Penguin (clean heart-shaped white face mask + snow belly dome)
 */
export class PlushFurSystem {
  constructor() {
    this.uniforms = {
      uSpecies: { value: 0 },
      uFur: { value: new THREE.Color('#FBF7EF') },
      uLight: { value: new THREE.Color('#FFFDF8') },
      uPoint: { value: new THREE.Color('#8E7B6D') },
      uEarInner: { value: new THREE.Color('#F6BDB4') },
      uEarOuter: { value: new THREE.Color('#8E7B6D') },
      uEarOuterAmt: { value: 0.0 },
      uEarTip: { value: new THREE.Color('#563B2E') },
      uEarTipAmt: { value: 0.0 },
      uPawColor: { value: new THREE.Color('#FFFBF4') },
      uPatchA: { value: new THREE.Color('#EE9A47') },
      uPatchB: { value: new THREE.Color('#3A302B') },
      uTailTip: { value: new THREE.Color('#FFFBF4') },
      uTailTipAmt: { value: 0.0 },
      uTailGradient: { value: 0.0 },
      uTailStripes: { value: 0.0 },
      uCalico: { value: 0.0 },
      uPoints: { value: 0.0 },
      uMuzzle: { value: 0.0 },
      uBib: { value: 0.0 },
      uTuxedo: { value: 0.0 },
      uStripes: { value: 0.0 },
      uIsDark: { value: 0.0 },
      uInnerAmt: { value: 0.90 },
      uPlushAmt: { value: 0.55 },
      uPlushSilver: { value: 0.45 },
      uPlushGhost: { value: 0.0 },
      uPlushBelly: { value: 0.45 },
      uPlushShellThickness: { value: 0.036 },
    };
  }

  createMaterial(part, side = 0) {
    const defines = { [part]: 1 };
    if (side < 0) defines.LEFT = 1;
    if (side > 0) defines.RIGHT = 1;

    const vertexShader = `
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      #if defined(ARM) || defined(TAIL)
        attribute float along;
        varying float vAlong;
      #else
        varying float vAlong;
      #endif
      #if defined(CAT_BODY) || defined(EAR)
        attribute vec3 rest;
      #endif

      void main() {
        #if defined(CAT_BODY) || defined(EAR)
          vRest = rest;
        #else
          vRest = position;
        #endif
        #if defined(ARM) || defined(TAIL)
          vAlong = along;
        #else
          vAlong = 0.0;
        #endif

        vec4 mvPos = modelViewMatrix * vec4(position, 1.0);
        vNormal = normalize(normalMatrix * normal);
        vViewDir = normalize(-mvPos.xyz);
        gl_Position = projectionMatrix * mvPos;
      }
    `;

    const fragmentShader = `
      uniform float uSpecies;
      uniform vec3 uFur, uLight, uPoint, uEarInner, uEarOuter, uEarTip, uPawColor, uPatchA, uPatchB, uTailTip;
      uniform float uEarOuterAmt, uEarTipAmt, uTailTipAmt, uTailGradient, uTailStripes;
      uniform float uCalico, uPoints, uMuzzle, uBib, uTuxedo, uStripes, uIsDark, uInnerAmt;
      uniform float uPlushAmt, uPlushSilver, uPlushGhost, uPlushBelly;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      varying float vAlong;

      float hash31(vec3 p) {
        p = fract(p * vec3(443.897, 441.423, 437.195));
        p += dot(p, p.yzx + 19.19);
        return fract((p.x + p.y) * p.z);
      }
      float vnoise3(vec3 p) {
        vec3 i = floor(p);
        vec3 f = fract(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = hash31(i);
        float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
        float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
        float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
        float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
        float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
        float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
        float n111 = hash31(i + vec3(1.0, 1.0, 1.0));
        float nx00 = mix(n000, n100, f.x);
        float nx10 = mix(n010, n110, f.x);
        float nx01 = mix(n001, n101, f.x);
        float nx11 = mix(n011, n111, f.x);
        return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
      }
      float blob(vec2 p, vec2 c, vec2 r) {
        return 1.0 - smoothstep(0.88, 1.0, length((p - c) / r));
      }
      float stroke(vec2 p, vec2 a, vec2 b, float w, float taper) {
        vec2 ab = b - a;
        float h = clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0);
        float r = w * mix(1.0, taper, h);
        return 1.0 - smoothstep(r * 0.80, r, length(p - a - ab * h));
      }
      float rings(float x, float n, float fill) {
        float f = fract(x * n);
        float d = abs(f - 0.5);
        return 1.0 - smoothstep(fill * 0.5 - 0.035, fill * 0.5, d);
      }
      float patch3(vec3 x, vec3 c, vec3 r, float seed) {
        vec3 d = (x - c) / r;
        float wob = 0.09 * sin(x.x * 8.5 + x.y * 6.0 + seed) + 0.06 * sin(x.z * 10.5 - x.y * 7.5 + seed * 1.7);
        return 1.0 - smoothstep(0.87, 1.0, length(d) + wob);
      }

      void main() {
        vec3 col = uFur;
        vec3 p = vRest;
        float light = 0.0, dark = 0.0, point = 0.0, inner = 0.0;
        float patchA = 0.0, patchB = 0.0;

        #ifdef CAT_BODY
          float headCy = uSpecies < 0.5 ? 1.49 : ${MOCHI_HEAD_CY.toFixed(2)};
          float headRx = uSpecies < 0.5 ? 0.715 : 0.62;
          float headRy = uSpecies < 0.5 ? 0.48 : 0.44;
          float headRz = uSpecies < 0.5 ? 0.57 : 0.50;
          vec3 hp = vec3(p.x / headRx, (p.y - headCy) / headRy, p.z / headRz);
          float headZone = smoothstep(uSpecies < 0.5 ? 1.06 : 1.22, uSpecies < 0.5 ? 1.26 : 1.42, p.y);
          float torsoZone = 1.0 - smoothstep(uSpecies < 0.5 ? 1.04 : 1.18, uSpecies < 0.5 ? 1.26 : 1.42, p.y);

          if (uSpecies < 0.5) {
            // === SPECIES 0: CAT (Calico, Ginger Tabby, British Blue, Ragdoll) ===
            if (hp.z > -0.10) {
              vec2 q = hp.xy;
              if (uPoints > 0.01) {
                float maskDist = length((q - vec2(0.0, 0.08)) / vec2(0.96, 0.86));
                float facePt = (1.0 - smoothstep(0.58, 1.04, maskDist)) * smoothstep(-0.45, -0.02, q.y)
                             * smoothstep(-0.08, 0.25, hp.z);
                point = max(point, facePt * headZone);
              }
              if (uMuzzle > 0.01 || uTuxedo > 0.01) {
                if (uStripes > 0.5 && uTuxedo < 0.5) {
                  // Plump peanut tabby muzzle pad
                  float mL = blob(q, vec2(-0.20, -0.29), vec2(0.30, 0.24));
                  float mR = blob(q, vec2( 0.20, -0.29), vec2(0.30, 0.24));
                  float mC = blob(q, vec2( 0.0,  -0.46), vec2(0.28, 0.21));
                  light = max(light, max(max(mL, mR), mC) * uMuzzle * headZone * smoothstep(0.05, 0.30, hp.z));
                } else {
                  float m = max(
                    max(blob(q, vec2(-0.18, -0.34), vec2(0.28, 0.24)), blob(q, vec2(0.18, -0.34), vec2(0.28, 0.24))),
                    blob(q, vec2(0.0, -0.52), vec2(0.30, 0.23))
                  );
                  light = max(light, m * uMuzzle * headZone);
                  if (uTuxedo > 0.01) {
                    float blazePeak = (1.0 - smoothstep(0.0, 0.14, abs(q.x) - max(0.0, (0.34 - q.y) * 0.72)))
                                    * smoothstep(-0.75, -0.25, q.y)
                                    * (1.0 - smoothstep(0.26, 0.42, q.y))
                                    * smoothstep(0.12, 0.36, hp.z);
                    light = max(light, max(m, blazePeak) * uTuxedo * headZone);
                  }
                }
              }
              if (uStripes > 0.01) {
                float mk = stroke(q, vec2(0.0, 0.36), vec2(0.0, 0.80), 0.068, 0.50);
                mk = max(mk, stroke(vec2(abs(q.x), q.y), vec2(0.16, 0.34), vec2(0.29, 0.78), 0.058, 0.44));
                mk = max(mk, stroke(vec2(abs(q.x), q.y), vec2(0.66, 0.04), vec2(0.94, 0.14), 0.052, 0.42));
                dark = max(dark, mk * uStripes * headZone * smoothstep(0.05, 0.30, hp.z));
              }
            }
            if (uBib > 0.01 || uTuxedo > 0.01 || uStripes > 0.01 || (uPoints > 0.5 && uTuxedo > 0.5)) {
              float ang = abs(atan(p.x, p.z));
              if (uBib > 0.01 || uTuxedo > 0.01) {
                float tummy = 1.0 - smoothstep(0.78, 1.0, length(vec2(ang / 1.02, (p.y - 0.62) / 0.58)));
                float chest = 1.0 - smoothstep(0.78, 1.0, length(vec2(ang / 0.76, (p.y - 1.20) / 0.28)));
                float neck = (1.0 - smoothstep(0.32, 0.46, ang)) * smoothstep(0.6, 0.95, p.y) * (1.0 - smoothstep(1.3, 1.46, p.y));
                float bib = max(max(tummy, chest), neck) * (1.0 - smoothstep(1.34, 1.48, p.y));
                light = max(light, bib * max(uBib, uTuxedo));
              }
              if (uPoints > 0.5 && uTuxedo > 0.5) {
                float flank = smoothstep(0.62, 1.18, ang) * smoothstep(0.06, 0.36, p.y) * (1.0 - smoothstep(0.86, 1.18, p.y));
                point = max(point, flank * 0.82);
              }
              if (uStripes > 0.01) {
                float wave = p.y * 0.88 + 0.05 * sin(ang * 3.0);
                float reach = smoothstep(0.55, 1.05, ang);
                float band = rings(wave, 5.2, 0.34 * reach) * step(0.18, p.y) * torsoZone;
                dark = max(dark, band * uStripes * 0.65);
              }
            }
            if (uCalico > 0.01) {
              vec3 hq = vec3(hp.x, hp.y, hp.z);
              patchA = max(patchA, patch3(hq, vec3(-0.62, 0.42, 0.48), vec3(0.60, 0.66, 0.82), 0.0) * headZone);
              patchB = max(patchB, patch3(hq, vec3(0.60, 0.68, 0.30), vec3(0.58, 0.52, 0.92), 2.0) * headZone);
              patchA = max(patchA, patch3(p, vec3(0.42, 0.76, -0.30), vec3(0.42, 0.42, 0.48), 1.0) * torsoZone);
              patchB = max(patchB, patch3(p, vec3(-0.40, 0.88, -0.36), vec3(0.36, 0.30, 0.40), 3.0) * torsoZone);
              patchA = max(patchA, patch3(p, vec3(-0.50, 0.32, -0.10), vec3(0.26, 0.22, 0.30), 5.0) * torsoZone);
              patchB = max(patchB, patch3(p, vec3(0.52, 0.30, 0.05), vec3(0.18, 0.15, 0.22), 6.0) * torsoZone);
              patchA = max(patchA, patch3(p, vec3(0.54, 0.64, 0.14), vec3(0.34, 0.42, 0.42), 7.0) * torsoZone);
              patchB = max(patchB, patch3(p, vec3(-0.54, 0.42, 0.16), vec3(0.28, 0.32, 0.36), 8.0) * torsoZone);
              patchA *= uCalico;
              patchB *= uCalico;
            }
          } else if (uSpecies < 1.5) {
            // === SPECIES 1: SHIBA INU (Heart-dipped Urajiro face + creamy chest/belly bib) ===
            float zFront = smoothstep(-0.08, 0.24, hp.z);
            vec2 q = hp.xy;
            float archLimit = -0.06 - 0.14 * exp(-abs(q.x) * 3.9) + 0.25 * pow(clamp(abs(q.x), 0.0, 1.0), 1.55);
            float urajiro = (1.0 - smoothstep(archLimit - 0.11, archLimit + 0.06, q.y)) * zFront;
            float muz = 1.0 - smoothstep(0.22, 0.42, length((q - vec2(0.0, -0.22)) / vec2(0.42, 0.34)));
            float faceMask = max(urajiro, muz * zFront) * headZone;
            if (uIsDark > 0.5) {
              // Black Shiba: warm tan cheek urajiro + crisp white chin/chest bib
              float chinWhite = (1.0 - smoothstep(-0.46, -0.25, q.y)) * (1.0 - smoothstep(0.26, 0.48, abs(q.x))) * zFront * headZone;
              patchA = faceMask;
              light = max(light, max(chinWhite, muz * zFront * headZone * 0.85));
            } else {
              light = max(light, faceMask * 0.97);
            }
            float ang = abs(atan(p.x, p.z));
            float bibW = mix(0.68, 0.50, smoothstep(0.10, 1.20, p.y));
            float torsoBib = (1.0 - smoothstep(bibW * 0.72, bibW, ang)) * smoothstep(0.06, 0.24, p.y) * (1.0 - smoothstep(1.24, 1.44, p.y));
            light = max(light, torsoBib * 0.96);
          } else if (uSpecies < 2.5) {
            // === SPECIES 2: LOP RABBIT (Soft marshmallow tummy & rosy-cream cheeks) ===
            float zFront = smoothstep(-0.08, 0.30, hp.z);
            vec2 q = hp.xy;
            float cheeks = (1.0 - smoothstep(0.55, 1.15, length((q - vec2(0.0, -0.34)) / vec2(0.84, 0.42)))) * zFront * headZone;
            float blaze = (1.0 - smoothstep(0.55, 1.10, length((q - vec2(0.0, -0.10)) / vec2(0.28, 0.48)))) * zFront * headZone;
            light = max(light, max(cheeks, blaze * 0.55));
            float ang = abs(atan(p.x, p.z));
            float tummy = 1.0 - smoothstep(0.75, 1.0, length(vec2(ang / 0.92, (p.y - 0.62) / 0.56)));
            light = max(light, tummy * 0.92 * torsoZone);
          } else if (uSpecies < 3.5) {
            // === SPECIES 3: BABY EMPEROR PENGUIN (Smooth heart-lobe face mask + wide snow-white belly) ===
            vec2 q = hp.xy;
            float zFront = smoothstep(-0.06, 0.22, hp.z);
            float lobeL = length((q - vec2(-0.38, 0.10)) / vec2(0.52, 0.46));
            float lobeR = length((q - vec2( 0.38, 0.10)) / vec2(0.52, 0.46));
            float faceCenter = length((q - vec2(0.0, -0.22)) / vec2(0.64, 0.48));
            float heartFace = max(
              1.0 - smoothstep(0.88, 1.0, min(lobeL, lobeR)),
              1.0 - smoothstep(0.88, 1.0, faceCenter)
            ) * zFront * headZone;
            // Gentle cheek-pinch narrowing at the neck without a harsh dark collar stripe
            float neckPinch = (1.0 - smoothstep(0.32, 0.56, abs(p.x))) * exp(-pow((p.y - 1.24) / 0.07, 2.0)) * smoothstep(0.1, 0.4, p.z);
            light = max(light, heartFace * (1.0 - neckPinch * 0.06));

            float ang = abs(atan(p.x, p.z));
            float wBelly = mix(0.88, 0.64, smoothstep(0.15, 1.15, p.y));
            float bellyD = length(vec2(ang / wBelly, (p.y - 0.65) / 0.62));
            float belly = (1.0 - smoothstep(0.88, 0.96, bellyD)) * smoothstep(0.04, 0.25, p.z);
            light = max(light, belly);
            // Soft penguin crown shading
            float hoodGrad = smoothstep(1.42, 1.88, p.y) * (1.0 - light);
            point = max(point, hoodGrad * 0.72);
          } else if (uSpecies < 4.5) {
            // === SPECIES 4: RED PANDA (Espresso belly, creamy eyebrow dots/muzzle/cheeks, dark tear stripes) ===
            vec2 q = hp.xy;
            float zFront = smoothstep(-0.08, 0.24, hp.z);
            float bellyDark = smoothstep(1.22, 0.78, p.y) * (0.68 + 0.32 * smoothstep(-0.1, 0.35, p.z));
            float backDark = smoothstep(0.65, 0.05, p.y) * (1.0 - smoothstep(-0.15, 0.25, p.z));
            point = max(point, max(bellyDark, backDark) * torsoZone);

            // Creamy white facial markings: arched eyebrow teardrops, plump muzzle, fuller soft cheek flares
            float browL = blob(q, vec2(-0.26, 0.36), vec2(0.145, 0.105));
            float browR = blob(q, vec2( 0.26, 0.36), vec2(0.145, 0.105));
            float muz = blob(q, vec2(0.0, -0.27), vec2(0.37, 0.25));
            float cheekL = blob(q, vec2(-0.54, -0.14), vec2(0.27, 0.28));
            float cheekR = blob(q, vec2( 0.54, -0.14), vec2(0.27, 0.28));
            float rpLight = max(max(max(browL, browR), muz), max(cheekL, cheekR)) * zFront * headZone;

            // Gentle warm-chestnut tear accents so bright happy eyes stay clean and smiling
            float tear = stroke(vec2(abs(q.x), q.y), vec2(0.35, -0.06), vec2(0.40, -0.28), 0.068, 0.55) * zFront * headZone;
            light = max(light, rpLight * (1.0 - tear * 0.68));
            point = max(point, tear * 0.62);
          } else {
            // === SPECIES 5: CALL DUCK (Pillowy warm cream volume + crisp Mallard hood & white neck ring) ===
            float ang = abs(atan(p.x, p.z));
            float tummy = (1.0 - smoothstep(0.72, 1.0, length(vec2(ang / 0.88, (p.y - 0.50) / 0.48))))
                        * smoothstep(0.02, 0.25, p.z) * torsoZone;
            light = max(light, tummy * 0.62);
            // Soft pillowy warmth along lower sides/rim so snow-white duck keeps cute rounded depth
            float sideShade = smoothstep(0.55, 1.35, ang) * (1.0 - smoothstep(0.78, 1.15, p.y)) * torsoZone;
            dark = max(dark, sideShade * 0.08 * (1.0 - uPoints));
            if (uPoints > 0.01) {
              float headHood = smoothstep(1.19, 1.30, p.y) * uPoints;
              point = max(point, headHood);
              // Crisp adorable white Mallard neck ring right below the hood
              float neckRing = exp(-pow((p.y - 1.15) / 0.055, 2.0)) * uPoints;
              light = max(light, neckRing * 0.96);
            }
          }
        #endif

        #ifdef EAR
          float earAbsY = abs(p.y);
          point = smoothstep(0.02, 0.16, earAbsY) * uPoints;
          #ifdef LEFT
            patchA = uCalico;
          #endif
          #ifdef RIGHT
            patchB = uCalico;
          #endif
          if (uSpecies > 1.5 && uSpecies < 2.5) {
            // Floppy lop-rabbit ear: soft darker tip droop + subtle warm pink inner hollow
            float droopU = 1.0 - smoothstep(-0.54, -0.08, p.y);
            point = max(point, droopU * uEarTipAmt);
            inner = (1.0 - smoothstep(-0.30, -0.10, p.y)) * smoothstep(-0.56, -0.42, p.y)
                  * (1.0 - smoothstep(0.06, 0.16, abs(p.x))) * smoothstep(-0.02, 0.06, p.z);
          } else if (uSpecies >= 3.5 && uSpecies < 4.5) {
            // Red panda rounded ear: dark back/base, creamy-white fuzzy top/outer rim, soft warm inner hollow
            float rEar = length(vec2(p.x / 0.23, (p.y - 0.06) / 0.24));
            float rim = smoothstep(0.70, 0.90, rEar) * smoothstep(-0.02, 0.08, p.y) * smoothstep(-0.08, 0.05, p.z);
            light = rim * 0.95;
            inner = (1.0 - smoothstep(0.38, 0.58, length(vec2(p.x / 0.19, (p.y - 0.09) / 0.18))))
                  * smoothstep(-0.02, 0.06, p.z);
            float backMask = 1.0 - smoothstep(-0.04, 0.04, p.z);
            point = max(point, backMask * smoothstep(-0.02, 0.10, p.y) * 0.75);
          } else {
            float rMax = mix(0.24, 0.0, clamp((earAbsY + 0.05) / 0.35, 0.0, 1.0));
            inner = (1.0 - smoothstep(0.45, 0.58, abs(p.x) / max(rMax, 0.001)))
                  * smoothstep(0.03, 0.08, p.y)
                  * (1.0 - smoothstep(0.21, 0.26, p.y))
                  * smoothstep(-0.02, 0.04, p.z);
          }
        #endif

        #ifdef TAIL
          if (uSpecies >= 3.5 && uSpecies < 4.5) {
            float band = rings(vAlong, 4.5, 0.46) * step(0.10, vAlong) * uTailStripes;
            float tip = smoothstep(0.84, 0.94, vAlong);
            point = max(band, tip);
            light = (1.0 - band) * (1.0 - tip) * smoothstep(0.08, 0.20, vAlong) * 0.44;
          } else {
            point = smoothstep(0.0, 0.36, vAlong) * uPoints;
            patchA = smoothstep(0.08, 0.18, vAlong) * (1.0 - smoothstep(0.52, 0.6, vAlong)) * uCalico;
            patchB = smoothstep(0.6, 0.68, vAlong) * (1.0 - smoothstep(0.86, 0.92, vAlong)) * uCalico;
            dark = max(dark, rings(vAlong, 5.0, 0.38) * step(0.16, vAlong) * uTailStripes * 0.65);
            light = max(light, smoothstep(0.82, 0.94, vAlong) * uTailStripes * 0.5);
          }
        #endif

        #ifdef ARM
          if (uSpecies > 2.5 && uSpecies < 3.5) {
            // Penguin flipper: sleek outer wing color, slightly paler underside
            float under = smoothstep(-0.2, 0.5, -normalize(vNormal).y);
            light = under * 0.12;
          } else if (uSpecies >= 3.5 && uSpecies < 4.5) {
            // Red panda arm: smooth transition to dark espresso plush sleeves/forearms
            point = smoothstep(0.12, 0.48, vAlong);
          } else if (uSpecies >= 4.5) {
            // Call duck wing: soft warm ridge shading + brighter underside so wings pop against white belly
            float ny = normalize(vNormal).y;
            float under = smoothstep(-0.2, 0.5, -ny);
            light = under * 0.16;
            float ridge = smoothstep(0.10, 0.72, vAlong) * smoothstep(-0.2, 0.5, ny);
            dark = max(dark, ridge * 0.22 * (1.0 - uPoints));
            point = smoothstep(0.58, 0.96, vAlong) * uPoints * 0.36;
          } else if (uPoints > 0.5 && uTuxedo < 0.5) {
            point = smoothstep(0.22, 0.78, vAlong);
          } else if (uPoints > 0.5 && uTuxedo > 0.5) {
            light = smoothstep(0.18, 0.52, vAlong);
          } else if (uSpecies > 0.5 && uSpecies < 1.5 && uIsDark > 0.5) {
            // Black Shiba: tan upper sleeves -> cream/tan lower paws
            patchA = smoothstep(0.45, 0.85, vAlong);
          } else {
            light = smoothstep(0.56, 0.82, vAlong) * uMuzzle;
            dark = rings(vAlong, 3.0, 0.32) * step(0.25, vAlong) * (1.0 - light) * uStripes * 0.55;
            #ifdef RIGHT
              if (uSpecies < 0.5 && uCalico > 0.5) {
                patchA = max(patchA, (1.0 - smoothstep(0.28, 0.50, vAlong)) * uCalico);
              }
            #endif
          }
        #endif

        #ifdef PAW
          col = uPawColor;
        #else
          #ifdef EAR
            col = mix(col, uEarOuter, uEarOuterAmt * smoothstep(0.0, 0.14, abs(p.y)));
            col = mix(col, uEarTip, uEarTipAmt * smoothstep(0.16, 0.54, abs(p.y)));
          #endif
          col = mix(col, uPoint, point);
          col = mix(col, uPoint, dark * 0.75);
          col = mix(col, uPatchA, patchA);
          col = mix(col, uPatchB, patchB * (1.0 - patchA));
          col = mix(col, uLight, light);
          col = mix(col, uEarInner, inner * uInnerAmt);
          #ifdef EAR
            if (uSpecies < 1.5) {
              // Subtle 3D ear cavity depth shadow in lower-inner hollow (Cat + Shiba)
              col *= 1.0 - inner * smoothstep(0.18, 0.04, p.y) * 0.14;
            } else if (uSpecies < 2.5) {
              // Gentle lop ear concavity shadow
              col *= 1.0 - inner * 0.10;
            } else if (uSpecies >= 3.5 && uSpecies < 4.5) {
              col *= 1.0 - inner * 0.12;
            }
          #endif
        #endif

        #ifdef TAIL
          float tTipStart = mix(0.70, 0.18, uTailGradient);
          float tTipEnd = mix(0.90, 0.88, uTailGradient);
          col = mix(col, uTailTip, smoothstep(tTipStart, tTipEnd, vAlong) * uTailTipAmt * (1.0 - uTailStripes));
        #endif

        // Unified KuroCat studio plush lighting
        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);
        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float fillLit = dot(n, vec3(0.7510, 0.3108, 0.5827));

        #ifdef CAT_BODY
          float earJoin = smoothstep(1.66, 1.94, p.y);
          keyLit = mix(keyLit, max(keyLit, 0.56), earJoin * 0.55);
          float baseAO = mix(uSpecies < 0.5 ? 0.90 : 0.86, 1.0, smoothstep(0.0, 0.24, p.y));
        #else
          float baseAO = 1.0;
        #endif
        #ifdef EAR
          keyLit = mix(keyLit, 0.56, 0.45);
        #endif
        #ifdef ARM
          float armRootAlpha = 1.0;
          float armRootBlend = 1.0 - smoothstep(0.10, 0.48, vAlong);
          keyLit = mix(keyLit, max(keyLit, 0.45), armRootBlend * 0.55);
        #else
          float armRootAlpha = 1.0;
          float armRootBlend = 0.0;
        #endif

        float baseLum = dot(col, vec3(0.299, 0.587, 0.114));
        float lightFur = smoothstep(0.58, 0.90, baseLum);

        float effectiveDark = uIsDark * (1.0 - light * 0.85) * (1.0 - patchA * 0.6);
        if (effectiveDark > 0.5) {
          float velvetKey = pow(max(0.0, keyLit), 1.65);
          float velvetFill = max(0.0, fillLit) * 0.18;
          vec3 sheen = vec3(0.016, 0.018, 0.024) * (velvetKey + velvetFill);
          vec3 rimGlow = vec3(0.032, 0.038, 0.056) * pow(1.0 - ndv, 2.5) * (1.0 - armRootBlend);
          col += sheen + rimGlow;
          #ifdef CAT_BODY
            float darkFrontMask = smoothstep(0.12, 0.52, p.z / max(0.25, length(p.xz)));
            float darkCrownGlow = smoothstep(1.66, 1.94, p.y) * darkFrontMask * smoothstep(0.65, -0.35, p.x / 0.72);
            col += vec3(0.028, 0.032, 0.042) * darkCrownGlow;
          #endif
          col *= baseAO;
        } else {
          // MoMeow-inspired creamy 3D plush wrap lighting across all non-dark coats: velvet crown sheen + warm jaw bounce + clean biscuit-rose contour
          float wrap = keyLit * 0.5 + 0.5;
          float litLo = mix(0.86, 0.83, lightFur);
          float litHi = mix(1.07, 1.015, lightFur);
          float shadeMul = mix(litLo, litHi, smoothstep(0.08, 0.92, wrap));
          col *= shadeMul * baseAO;
          col += vec3(0.034, 0.030, 0.026) * max(0.0, keyLit) * 0.40 * (1.0 - lightFur * 0.75);
          col += max(0.0, fillLit) * 0.028 * vec3(1.0, 0.94, 0.90) * (1.0 - lightFur * 0.45);
          #ifdef CAT_BODY
            float frontMask = smoothstep(0.12, 0.52, p.z / max(0.25, length(p.xz)));
            float crownGlow = smoothstep(1.66, 1.94, p.y) * frontMask * smoothstep(0.65, -0.35, p.x / 0.72);
            col += vec3(0.055, 0.050, 0.042) * crownGlow * (1.0 - lightFur * 0.45);
            float jawLo = uSpecies < 0.5 ? 1.12 : 1.24;
            float jawBounce = smoothstep(jawLo, jawLo + 0.12, p.y) * (1.0 - smoothstep(jawLo + 0.14, jawLo + 0.26, p.y)) * frontMask;
            col += vec3(0.028, 0.020, 0.016) * jawBounce * (1.0 - lightFur * 0.50);
          #endif
          #ifdef ARM
            float rimStrength = mix(0.11, 0.0, armRootBlend);
            float contourMul = 0.58;
          #else
            float rimStrength = mix(0.10, 0.025, uPlushAmt);
            float contourMul = 1.0;
          #endif
          float rimPow = pow(1.0 - ndv, 1.9);
          float edgeBand = smoothstep(0.42, 0.92, 1.0 - ndv);
          col *= 1.0 - rimStrength * rimPow;
          vec3 contourTint = vec3(0.83, 0.78, 0.76);
          float contourAmt = lightFur * (0.20 * rimPow + 0.18 * edgeBand) * (1.0 - armRootBlend) * contourMul;
          col = mix(col, col * contourTint, clamp(contourAmt, 0.0, 0.34));
        }

        // Fine silky velvety plush micro-grain (zero blotchy patches!)
        if (uPlushAmt > 0.005) {
          float pAmt = uPlushAmt;
          #ifdef CAT_BODY
            float hCy = uSpecies < 0.5 ? 1.49 : ${MOCHI_HEAD_CY.toFixed(2)};
            float hRx = uSpecies < 0.5 ? 0.715 : 0.62;
            float hRy = uSpecies < 0.5 ? 0.48 : 0.44;
            float hRz = uSpecies < 0.5 ? 0.57 : 0.50;
            vec3 hpP = vec3(p.x / hRx, (p.y - hCy) / hRy, p.z / hRz);
            float hZone = smoothstep(uSpecies < 0.5 ? 1.06 : 1.20, uSpecies < 0.5 ? 1.28 : 1.44, p.y);
            float tZone = 1.0 - hZone;
            float nFine = vnoise3(p * 28.0);
            float nMicro = vnoise3(p * 54.0);
            float furGrain = (nFine - 0.5) * 0.55 + (nMicro - 0.5) * 0.45;
            float faceCenterCalm = hZone * (1.0 - smoothstep(0.28, 0.72, length(hpP.xy - vec2(0.0, 0.04)))) * smoothstep(0.15, 0.55, hpP.z);
            float bodyAmp = 0.052;
            float faceAmp = 0.018;
            float grainAmp = mix(bodyAmp, faceAmp, faceCenterCalm) * pAmt;
            col *= (1.0 + furGrain * grainAmp);

            // Soft under-chin shadow so round head pops warmly above chest without pinching neck
            float creaseY = uSpecies < 0.5 ? 1.11 : 1.24;
            float creaseW = uSpecies < 0.5 ? 0.11 : 0.095;
            float neckCrease = exp(-pow((p.y - creaseY) / creaseW, 2.0)) * smoothstep(0.05, 0.55, p.z / max(0.2, length(p.xz)));
            col *= (1.0 - neckCrease * 0.12);

            if (uPlushGhost > 0.01) {
              float gAng = abs(atan(p.x, p.z));
              float gWave = p.y * 0.95 + 0.06 * sin(gAng * 3.0) + (nFine - 0.5) * 0.08;
              float gBand = rings(gWave, 5.4, 0.34) * smoothstep(0.55, 1.15, gAng) * tZone * smoothstep(0.16, 0.36, p.y);
              col *= (1.0 - gBand * 0.10 * uPlushGhost * pAmt);
            }
          #else
            float fGrain = (vnoise3(p * 30.0) - 0.5) * 0.048;
            col *= (1.0 + fGrain * pAmt);
          #endif

          // Soft luminous velvet grazing sheen along silhouette edges (suppressed on bright coats)
          float rimVelvet = pow(1.0 - ndv, 2.25);
          vec3 sheenTint = mix(vec3(0.045, 0.048, 0.055), vec3(0.075, 0.088, 0.108), uPlushSilver);
          col += sheenTint * rimVelvet * pAmt * (1.0 - armRootBlend) * (1.0 - lightFur * 0.88);
        }

        gl_FragColor = vec4(col, armRootAlpha);
        #include <colorspace_fragment>
      }
    `;

    return new THREE.ShaderMaterial({
      uniforms: this.uniforms,
      vertexShader,
      fragmentShader,
      defines,
      transparent: false,
      depthWrite: true,
    });
  }

  createPlushShellMaterial(part, shellFrac) {
    const defines = { [part]: 1 };
    const uniforms = {
      ...this.uniforms,
      uShellFrac: { value: shellFrac },
    };

    const vertexShader = `
      attribute vec3 rest;
      uniform float uSpecies;
      uniform float uPlushAmt;
      uniform float uPlushShellThickness;
      uniform float uShellFrac;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      varying float vFluffMask;

      void main() {
        vRest = rest;
        vec3 localPos = position;
        vec3 localNrm = normalize(normal);

        float fluffMask = 1.0;
        #ifdef CAT_BODY
          float hCy0 = uSpecies < 0.5 ? 1.49 : ${MOCHI_HEAD_CY.toFixed(2)};
          float hRx0 = uSpecies < 0.5 ? 0.715 : 0.62;
          float hRy0 = uSpecies < 0.5 ? 0.48 : 0.44;
          float hRz0 = uSpecies < 0.5 ? 0.57 : 0.50;
          vec3 hp0 = vec3(rest.x / hRx0, (rest.y - hCy0) / hRy0, rest.z / hRz0);
          float hZone = smoothstep(uSpecies < 0.5 ? 1.06 : 1.22, uSpecies < 0.5 ? 1.28 : 1.44, rest.y);
          // Keep central eye/nose/mouth patch crisp so features never blur
          float eyeClear = 1.0 - smoothstep(0.38, 0.80, length((hp0.xy - vec2(0.0, 0.05)) / vec2(0.88, 0.74)));
          float frontFace = smoothstep(0.08, 0.52, hp0.z);
          float cheekBoost = (1.0 - smoothstep(0.15, 0.65, abs(hp0.y + 0.24))) * smoothstep(0.55, 0.92, abs(hp0.x)) * hZone;
          float bellyBoost = (1.0 - hZone) * smoothstep(0.04, 0.22, rest.y) * 1.15;
          fluffMask = mix(1.0 + bellyBoost * 0.22, 0.92 + cheekBoost * 0.38, hZone);
          float crownFront = smoothstep(0.10, 0.50, hp0.z) * smoothstep(0.25, 0.85, hp0.y);
          fluffMask *= (1.0 - crownFront * 0.78);
          fluffMask *= (1.0 - eyeClear * frontFace * hZone * 0.96);
          fluffMask *= smoothstep(0.02, 0.10, rest.y);
        #else
          float earInnerClear = (1.0 - smoothstep(0.05, 0.14, abs(rest.x))) * smoothstep(0.04, 0.10, rest.y) * smoothstep(0.0, 0.05, rest.z);
          fluffMask = 0.68 * (1.0 - earInnerClear * 0.85) * smoothstep(-0.04, 0.06, rest.y);
        #endif

        vFluffMask = fluffMask;
        float push = uPlushShellThickness * uShellFrac * fluffMask * uPlushAmt;
        localPos += localNrm * push;

        vNormal = normalize(normalMatrix * localNrm);
        vec4 mv = modelViewMatrix * vec4(localPos, 1.0);
        vViewDir = normalize(-mv.xyz);
        gl_Position = projectionMatrix * mv;
      }
    `;

    const fragmentShader = `
      uniform vec3 uFur, uLight, uPoint, uEarOuter, uEarTip, uPatchA, uPatchB;
      uniform float uSpecies, uCalico, uPoints, uIsDark, uEarOuterAmt, uEarTipAmt;
      uniform float uPlushAmt, uPlushSilver, uShellFrac;
      varying vec3 vRest;
      varying vec3 vNormal;
      varying vec3 vViewDir;
      varying float vFluffMask;

      float hash31(vec3 p) {
        p = fract(p * vec3(443.897, 441.423, 437.195));
        p += dot(p, p.yzx + 19.19);
        return fract((p.x + p.y) * p.z);
      }
      float vnoise3(vec3 p) {
        vec3 i = floor(p);
        vec3 f = fract(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = hash31(i);
        float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
        float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
        float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
        float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
        float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
        float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
        float n111 = hash31(i + vec3(1.0, 1.0, 1.0));
        float nx00 = mix(n000, n100, f.x);
        float nx10 = mix(n010, n110, f.x);
        float nx01 = mix(n001, n101, f.x);
        float nx11 = mix(n011, n111, f.x);
        return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
      }

      void main() {
        if (uPlushAmt < 0.05 || vFluffMask < 0.04) discard;
        vec3 p = vRest;
        vec3 n = normalize(vNormal);
        vec3 v = normalize(vViewDir);
        float ndv = clamp(dot(n, v), 0.0, 1.0);

        vec3 sampleP = p + vec3(0.0, uShellFrac * 0.014, 0.0);
        float clump = vnoise3(sampleP * 28.0);
        float strand = vnoise3(sampleP * 54.0);
        float density = clump * 0.55 + strand * 0.45;

        // Silhouette-focused plush halo: crystal clean across front belly/face, soft fuzzy rim around edges!
        float rimMask = smoothstep(0.46, 0.90, 1.0 - ndv);
        float cutoff = mix(0.36, 0.68, uShellFrac);
        float alpha = smoothstep(cutoff - 0.14, cutoff + 0.14, density);
        alpha *= mix(0.42, 0.22, uShellFrac) * clamp(vFluffMask, 0.0, 1.0) * uPlushAmt * rimMask * 1.45;
        alpha = clamp(alpha, 0.0, 0.62);
        if (alpha < 0.02) discard;

        vec3 col = uFur;
        #ifdef CAT_BODY
          float ang = abs(atan(p.x, p.z));
          float frontZone = (1.0 - smoothstep(0.55, 0.88, ang)) * smoothstep(0.08, 1.35, p.y);
          if (uSpecies > 2.5) {
            col = mix(col, uLight, frontZone);
          } else if (uSpecies > 0.5) {
            col = mix(col, uLight, frontZone * 0.88);
          }
          if (uCalico > 0.5) {
            if (p.x < -0.15 && p.y > 1.32) col = uPatchA;
            if (p.x > 0.15 && p.y > 1.38) col = uPatchB;
            if (p.x > 0.34 && p.y > 0.36 && p.y < 1.02) col = uPatchA;
            if (p.x < -0.34 && p.y > 0.24 && p.y < 0.80) col = uPatchB;
          }
        #endif
        #ifdef EAR
          col = mix(col, uEarOuter, uEarOuterAmt * smoothstep(0.0, 0.12, abs(p.y)));
          col = mix(col, uEarTip, uEarTipAmt * smoothstep(0.16, 0.46, abs(p.y)));
          if (uPoints > 0.5) col = mix(col, uPoint, smoothstep(0.02, 0.16, abs(p.y)));
        #endif

        float sLum = dot(col, vec3(0.299, 0.587, 0.114));
        float sLight = smoothstep(0.60, 0.90, sLum);

        float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
        float wrap = keyLit * 0.5 + 0.5;
        float shadeMul = mix(0.88, 1.12, smoothstep(0.12, 0.92, wrap));
        col *= shadeMul;

        float tipLift = mix(mix(0.96, 1.08, uShellFrac), mix(0.92, 0.86, uShellFrac), sLight);
        col *= tipLift;
        col *= mix(vec3(1.0), vec3(0.88, 0.84, 0.80), sLight);
        col += mix(vec3(0.020, 0.022, 0.026), vec3(0.036, 0.042, 0.052), uPlushSilver)
             * uShellFrac * (0.45 + 0.55 * (1.0 - ndv)) * uPlushAmt * (1.0 - sLight * 0.85);

        gl_FragColor = vec4(col, alpha);
        #include <colorspace_fragment>
      }
    `;

    return new THREE.ShaderMaterial({
      uniforms,
      vertexShader,
      fragmentShader,
      defines,
      transparent: true,
      depthWrite: false,
      depthTest: true,
      side: THREE.FrontSide,
    });
  }
}

/**
 * KuroCat-grade expressive glass cabochon eye shader:
 * - Optional winged upper eyeliner lash curve (Ragdoll, Lop Rabbit, Penguin, Cat)
 * - Two-tone jewel iris gradient + bottom crescent glow + soft limbal ring
 * - Catchlight style: 1 = single dot, 2 = double dot, 3 = 4-point star sparkle
 * - Seamless upper eyelid cut (angry / sleepy), cross-eyed boop, spinning dizzy spirals
 */
export function createExpressiveEyeMaterial(side, u, opts = {}) {
  const scale = opts.scale || [0.89, 0.85];
  const tilt = opts.tilt ?? -0.08;
  return new THREE.ShaderMaterial({
    uniforms: {
      uSide: { value: side },
      uScale: { value: new THREE.Vector2(scale[0], scale[1]) },
      uTilt: { value: side * tilt },
      uEyeTop: u.uEyeTop,
      uEyeBottom: u.uEyeBottom,
      uEyeTopR: u.uEyeTopR || u.uEyeTop,
      uEyeBottomR: u.uEyeBottomR || u.uEyeBottom,
      uHeterochromia: u.uHeterochromia || { value: 0.0 },
      uLashFlick: u.uLashFlick || { value: 0.0 },
      uPupilCol: u.uPupilCol,
      uLashCol: u.uLashCol,
      uLook: u.uLook,
      uLift: u.uLift,
      uPupilRad: u.uPupilRad,
      uCross: u.uAngry,
      uSleepy: u.uSleepy,
      uCurious: u.uCurious,
      uDizzy: u.uDizzy,
      uDizzyPhase: u.uDizzyPhase,
      uCrossEye: u.uCrossEye,
      uShineAmt: u.uCatchlight,
      uCatchlightStyle: u.uCatchlightStyle || { value: opts.catchlightStyle ?? 2.0 },
      uLimbalAmt: u.uLimbalAmt,
      uEyeliner: u.uEyeliner || { value: opts.eyeliner ?? 0.0 },
      uRefinedEye: { value: opts.refined ? 1.0 : 0.0 },
    },
    transparent: true,
    depthTest: true,
    depthWrite: false,
    polygonOffset: true,
    polygonOffsetFactor: -2,
    polygonOffsetUnits: -2,
    vertexShader: `
      varying vec2 vEye;
      void main() {
        vEye = uv * 2.0 - 1.0;
        gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
      }
    `,
    fragmentShader: `
      uniform float uSide;
      uniform vec2 uScale;
      uniform float uTilt;
      uniform vec3 uEyeTop, uEyeBottom, uEyeTopR, uEyeBottomR, uPupilCol, uLashCol;
      uniform float uHeterochromia, uLashFlick;
      uniform vec2 uLook, uPupilRad;
      uniform float uLift;
      uniform float uCross, uSleepy, uCurious, uDizzy, uDizzyPhase, uCrossEye;
      uniform float uShineAmt, uCatchlightStyle, uLimbalAmt, uEyeliner, uRefinedEye;
      varying vec2 vEye;

      void main() {
        float ct = cos(uTilt), st = sin(uTilt);
        vec2 rotEye = vec2(vEye.x * ct - vEye.y * st, vEye.x * st + vEye.y * ct);
        vec2 p = rotEye / max(uScale, vec2(0.05));
        float ox = p.x * uSide;

        float r = length(p);
        float aa = max(fwidth(r), 0.016);
        float outerMask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, r);

        float lidAlpha = 1.0;
        float lashMask = 0.0;
        float lidShadow = 0.0;
        float eyelinerTailMask = 0.0;

        if (uRefinedEye > 0.5) {
          if (uLift < 0.5 && uDizzy < 0.5 && uCross <= 0.01) {
            // Delicate soft-curved warm-cocoa upper lash line hugging the upper arc (no harsh spike)
            float oxC = clamp(ox, -1.04, 1.04);
            float upperArch = 0.86 + 0.08 * oxC - 0.60 * oxC * oxC;
            outerMask *= (1.0 - smoothstep(upperArch - aa, upperArch + aa, p.y));
            float slope = 0.08 - 1.20 * oxC;
            float centerY = upperArch + 0.022;
            float perpDist = abs(p.y - centerY) / sqrt(1.0 + slope * slope);
            float halfW = mix(0.022, 0.054, smoothstep(-0.92, 0.35, oxC)) * (1.0 - 0.62 * smoothstep(0.55, 1.04, ox));
            float inArc = smoothstep(-0.98, -0.88, ox) * (1.0 - smoothstep(0.96, 1.05, ox));
            lashMask = (1.0 - smoothstep(halfW - aa, halfW + aa, perpDist)) * inArc * step(-0.08, p.y);
            lidShadow = smoothstep(0.05, 0.88, p.y) * 0.34 * outerMask;

            if (uLashFlick > 0.5) {
              // Two delicate MoMeow outer-corner lash flicks
              vec2 fp = vec2(ox, p.y);
              vec2 l1a = vec2(0.76, 0.44), l1b = vec2(1.16, 0.58);
              vec2 ab1 = l1b - l1a;
              float h1 = clamp(dot(fp - l1a, ab1) / dot(ab1, ab1), 0.0, 1.0);
              float d1 = length(fp - l1a - ab1 * h1 - vec2(0.0, 0.03 * sin(h1 * 3.14159)));
              float w1 = mix(0.026, 0.005, h1);
              float m1 = 1.0 - smoothstep(w1 - aa, w1 + aa, d1);

              vec2 l2a = vec2(0.88, 0.22), l2b = vec2(1.19, 0.32);
              vec2 ab2 = l2b - l2a;
              float h2 = clamp(dot(fp - l2a, ab2) / dot(ab2, ab2), 0.0, 1.0);
              float d2 = length(fp - l2a - ab2 * h2 - vec2(0.0, 0.02 * sin(h2 * 3.14159)));
              float w2 = mix(0.024, 0.005, h2);
              float m2 = 1.0 - smoothstep(w2 - aa, w2 + aa, d2);

              eyelinerTailMask = max(m1, m2) * uLashFlick;
              lashMask = max(lashMask, eyelinerTailMask);
            }
          }
        } else if (uLift < 0.5 && uEyeliner > 0.5 && uDizzy < 0.5 && uCross <= 0.01) {
          float oxC = clamp(ox, -1.04, 1.04);
          float upperArch = 0.78 + 0.18 * oxC - 0.68 * oxC * oxC;
          outerMask *= (1.0 - smoothstep(upperArch - aa, upperArch + aa, p.y));

          float wt = clamp((ox - 0.92) / 0.36, 0.0, 1.0);
          float curveY;
          float slope;
          if (ox <= 0.92) {
            curveY = 0.78 + 0.18 * ox - 0.68 * ox * ox;
            slope = 0.18 - 1.36 * ox;
          } else {
            float wt2 = wt * wt;
            float wt3 = wt2 * wt;
            curveY = (2.0 * wt3 - 3.0 * wt2 + 1.0) * 0.3701
                   + (wt3 - 2.0 * wt2 + wt) * (-0.4071)
                   + (-2.0 * wt3 + 3.0 * wt2) * 0.25
                   + (wt3 - wt2) * 0.05;
            float dyDwt = (6.0 * wt2 - 6.0 * wt) * 0.3701
                        + (3.0 * wt2 - 4.0 * wt + 1.0) * (-0.4071)
                        + (-6.0 * wt2 + 6.0 * wt) * 0.25
                        + (3.0 * wt2 - 2.0 * wt) * 0.05;
            slope = dyDwt / 0.36;
          }
          float centerY = curveY + 0.024 * (1.0 - 0.65 * wt);
          float perpDist = abs(p.y - centerY) / sqrt(1.0 + slope * slope);
          float halfW = ox <= 0.92
            ? mix(0.024, 0.072, smoothstep(-1.00, 0.45, ox))
            : mix(0.072, 0.010, pow(wt, 0.85));
          float inLineX = smoothstep(-1.01, -0.95, ox) * (1.0 - smoothstep(1.24, 1.30, ox));
          eyelinerTailMask = (1.0 - smoothstep(halfW - aa, halfW + aa, perpDist)) * inLineX;
          lashMask = max(lashMask, eyelinerTailMask);
          lidShadow = max(lidShadow, smoothstep(-0.24, 0.0, p.y - upperArch) * 0.20 * outerMask);
        }

        if (max(outerMask, eyelinerTailMask) < 0.004) discard;

        if (uCross > 0.01 || uSleepy > 0.01) {
          float crossY = uCross > 0.01 ? (mix(1.18, 0.20, uCross) + uSide * p.x * 0.36 * uCross) : 2.0;
          float restY = uSleepy > 0.01 ? mix(1.06, -0.05, uSleepy) : 2.0;
          float lidY = min(crossY, restY);
          float lidAmt = max(uCross, uSleepy);
          float lashH = 0.105 * smoothstep(0.05, 0.32, lidAmt);
          float lidDist = p.y - lidY;
          if (lidDist > lashH + aa) discard;
          lidAlpha = 1.0 - smoothstep(lashH - aa, lashH + aa, lidDist);
          lashMask = max(lashMask, smoothstep(-aa, aa, lidDist));
          lidShadow = max(lidShadow, smoothstep(-0.24, 0.0, lidDist) * 0.22 * lidAmt);
        }

        vec3 eyeTop = (uSide > 0.0 && uHeterochromia > 0.5) ? uEyeTopR : uEyeTop;
        vec3 eyeBottom = (uSide > 0.0 && uHeterochromia > 0.5) ? uEyeBottomR : uEyeBottom;

        vec2 gaze = uLook * vec2(0.22, 0.18);
        gaze.x -= uSide * uCrossEye * 0.34;
        float ty = clamp(0.5 - p.y * 0.5, 0.0, 1.0);
        vec3 col;
        if (uRefinedEye > 0.5) {
          // MoMeow 5-layer watery glass eye (Layers 1-3: radial iris + upper lid shadow + lower bounce crescent)
          vec2 irisCenter = vec2(gaze.x * 0.30, -0.52 + gaze.y * 0.18);
          float ir = clamp(length(p - irisCenter) / 1.24, 0.0, 1.0);
          vec3 innerGem = min(eyeBottom * 1.18 + vec3(0.10), vec3(1.0));
          vec3 midJewel = mix(eyeTop, eyeBottom, 0.50);
          vec3 outerDeep = eyeTop * 0.62;
          col = ir < 0.52
            ? mix(innerGem, midJewel, smoothstep(0.0, 0.52, ir))
            : mix(midJewel, outerDeep, smoothstep(0.52, 1.0, ir));
          col = mix(col, uPupilCol * 0.85, smoothstep(-0.05, 0.90, p.y) * 0.44);
          float limbal = smoothstep(0.84, 0.98, r);
          col = mix(col, col * 0.46 + vec3(0.01), limbal * uLimbalAmt);
          float crescent = smoothstep(0.24, 0.80, -p.y) * (1.0 - smoothstep(0.70, 0.94, r));
          col = mix(col, min(eyeBottom * 1.25 + vec3(0.12), vec3(1.0)), crescent * 0.56);
        } else {
          col = mix(eyeTop, eyeBottom, ty);
          col *= mix(1.0, 0.88, smoothstep(0.26, 0.94, p.y));
          float crescent = smoothstep(0.08, 0.85, -p.y) * (1.0 - smoothstep(0.68, 0.94, r));
          col = mix(col, min(col * 1.18 + vec3(0.04), vec3(1.0)), crescent * 0.36);
          float limbal = smoothstep(0.84, 0.98, r);
          col = mix(col, col * 0.50 + vec3(0.01), limbal * uLimbalAmt);
        }

        vec2 rad = mix(uPupilRad, vec2(0.54, 0.72), uCurious * 0.7);
        gaze = mix(gaze, vec2(0.0, -0.05), uLift);
        rad = mix(rad, uRefinedEye > 0.5 ? vec2(0.43, 0.48) : vec2(0.32, 0.38), uLift);
        vec2 pd = (p - gaze) / max(rad, vec2(0.05));
        float pr = length(pd);
        float paa = max(fwidth(pr), 0.032);
        float pupilMask = (1.0 - smoothstep(1.0 - paa, 1.0 + paa, pr)) * (1.0 - smoothstep(0.90, 0.96, r));
        col = mix(col, uPupilCol, pupilMask);
        col *= (1.0 - lidShadow);

        if (uRefinedEye > 0.5) {
          // Layer 4 (over pupil): cool-blue upper cornea window/sky reflection
          vec2 skyP = (p - vec2(gaze.x * 0.18, 0.44 + gaze.y * 0.14)) / vec2(0.78, 0.44);
          float skyMask = (1.0 - smoothstep(0.55, 1.0, length(skyP))) * smoothstep(0.05, 0.55, p.y) * (1.0 - smoothstep(0.86, 0.97, r));
          col = mix(col, vec3(0.75, 0.86, 1.0), skyMask * 0.24 * (1.0 - uLift * 0.35));
        }

        float sAmt = clamp(uShineAmt + uCurious * 0.65, 0.0, 1.35);
        if (sAmt > 0.02) {
          float hi = 0.0;
          if (uRefinedEye > 0.5) {
            // Layer 5: MoMeow multi-sparkle catchlights (gleam halo + tilted main oval + companion micro-dot + lower-right dot/star)
            vec2 mainC = gaze * 0.30 + vec2(-0.29, 0.34);
            float gleam = (1.0 - smoothstep(0.0, 0.42 * sAmt, length(p - mainC))) * 0.34;
            vec2 dp = p - mainC;
            float rc = cos(-0.45), rs = sin(-0.45);
            vec2 rotP = vec2(dp.x * rc - dp.y * rs, dp.x * rs + dp.y * rc) / (vec2(0.185, 0.225) * sAmt);
            float hMain = 1.0 - smoothstep(0.82, 1.0, length(rotP));
            float rComp = 0.068 * sAmt;
            float hComp = (1.0 - smoothstep(rComp - 0.016, rComp + 0.014, length(p - (gaze * 0.24 + vec2(-0.02, 0.44))))) * 0.85;

            vec2 secC = gaze * 0.20 + vec2(0.36, -0.31);
            float hSec = 0.0;
            if (uCatchlightStyle > 2.5) {
              vec2 sp = max(abs(p - secC) / (vec2(0.19, 0.22) * sAmt), vec2(1e-4));
              float starR = pow(pow(sp.x, 0.52) + pow(sp.y, 0.52), 1.92);
              hSec = (1.0 - smoothstep(0.68, 0.86, starR)) * 0.90;
            } else {
              vec2 sd = p - secC;
              vec2 sRot = vec2(sd.x * rc + sd.y * rs, -sd.x * rs + sd.y * rc) / (vec2(0.105, 0.078) * sAmt);
              hSec = (1.0 - smoothstep(0.80, 1.0, length(sRot))) * 0.88;
            }
            hi = max(gleam, max(hMain, max(hComp, hSec)));
          } else if (uCatchlightStyle > 2.5) {
            // 4-point star sparkle + twin micro dots
            float starScale = min(sAmt, 1.10);
            vec2 starSpan = clamp(rad * 0.68, vec2(0.30, 0.34), vec2(0.44, 0.48)) * starScale;
            vec2 sp = max(abs(p - gaze * 0.8) / starSpan, vec2(1e-4));
            float starR = pow(pow(sp.x, 0.52) + pow(sp.y, 0.52), 1.92);
            float hStar = 1.0 - smoothstep(0.68, 0.84, starR);

            vec2 d1 = p - (gaze * 0.42 + vec2(-0.34, 0.36));
            float r1 = 0.115 * sAmt;
            float h1 = 1.0 - smoothstep(r1 - 0.022, r1 + 0.016, length(d1));

            vec2 d2 = p - (gaze * 0.34 + vec2(0.31, -0.32));
            float r2 = 0.072 * sAmt;
            float h2 = 1.0 - smoothstep(r2 - 0.018, r2 + 0.014, length(d2));
            hi = max(hStar, max(h1, h2));
          } else {
            bool singleDot = uCatchlightStyle > 0.5 && uCatchlightStyle < 1.5;
            vec2 d1 = p - (gaze * 0.42 + (singleDot ? vec2(-0.23, 0.28) : vec2(-0.27, 0.30)));
            float r1 = (singleDot ? 0.18 : (uRefinedEye > 0.5 ? 0.235 : 0.205)) * sAmt;
            float h1 = 1.0 - smoothstep(r1 - 0.026, r1 + 0.020, length(d1));
            float h2 = 0.0;
            float h3 = 0.0;
            if (!singleDot) {
              vec2 d2 = p - (gaze * 0.34 + vec2(0.28, -0.30));
              float r2 = (uRefinedEye > 0.5 ? 0.112 : 0.10) * sAmt;
              h2 = 1.0 - smoothstep(r2 - 0.022, r2 + 0.018, length(d2));
              if (uCurious > 0.15) {
                vec2 d3 = p - (gaze * 0.30 + vec2(-0.36, -0.17));
                float r3 = 0.085 * uCurious;
                h3 = 1.0 - smoothstep(r3 - 0.020, r3 + 0.016, length(d3));
              }
            }
            hi = max(h1, max(h2, h3));
          }
          hi = clamp(hi, 0.0, 1.0) * (1.0 - smoothstep(0.90, 0.97, r));
          col = mix(col, vec3(1.0), hi * min(1.0, sAmt * 1.15));
        }

        if (uDizzy > 0.02) {
          float turns = 2.25;
          float ang = atan(p.y, p.x);
          float sc = r * turns + (uSide * ang - uDizzyPhase) / 6.2831853;
          float dArm = abs(fract(sc + 0.5) - 0.5);
          float fw = max(fwidth(r) * turns, 0.045);
          float armW = mix(0.24, 0.19, r);
          float armMask = 1.0 - smoothstep(armW - fw, armW + fw, dArm);
          float centerDot = 1.0 - smoothstep(0.06, 0.12, r);
          float spiralMask = max(armMask, centerDot) * (1.0 - smoothstep(0.84, 0.94, r));
          vec3 dizzyBg = min(mix(eyeTop, eyeBottom, ty) * 1.08 + vec3(0.03), vec3(1.0));
          vec3 dizzyCol = mix(dizzyBg, uPupilCol, spiralMask);
          col = mix(col, dizzyCol, uDizzy);
        }

        col = mix(col, uLashCol, clamp(max(lashMask, eyelinerTailMask), 0.0, 1.0));
        float alpha = max(outerMask * lidAlpha, eyelinerTailMask * lidAlpha);
        if (alpha < 0.008) discard;
        gl_FragColor = vec4(col, alpha);
        #include <colorspace_fragment>
      }
    `,
  });
}

// ------------------------------------------------------------------ Minimal Designer-Toy Collar & Charms
export function buildSlimCollar(neckR, zScale = MOCHI_Z_SCALE, colorHex = '#D9483B', thickness = 0.026) {
  const mat = new THREE.MeshStandardMaterial({ color: colorHex, roughness: 0.52, metalness: 0.08 });
  const band = new TaperTube3D(34, 8, mat, 4);
  band.update(
    (t, out) => {
      const a = mix(-1.42, 1.42, t);
      out.set(
        Math.sin(a) * (neckR + 0.015),
        -0.028 * Math.cos(a),
        Math.cos(a) * (neckR + 0.015) * zScale,
      );
    },
    (t) => thickness * (0.35 + 0.65 * smoothstep(0, 0.22, Math.min(t, 1 - t))),
  );
  return { band, mat };
}

export function buildGoldBell(bellHex = '#EDB938', opts = {}) {
  const g = new THREE.Group();
  const RB = 0.062;
  const bellMat = opts.glossy
    ? new THREE.MeshStandardMaterial({
        color: bellHex,
        roughness: 0.24,
        metalness: 0.16,
        emissive: new THREE.Color('#9E6A12'),
        emissiveIntensity: 0.16,
      })
    : new THREE.MeshStandardMaterial({ color: bellHex, roughness: 0.28, metalness: 0.58 });
  const ball = new THREE.Mesh(new THREE.SphereGeometry(RB, 20, 14), bellMat);
  const slitMat = new THREE.MeshBasicMaterial({ color: opts.glossy ? '#3A2818' : '#241C14' });
  const slit = new THREE.Mesh(new THREE.PlaneGeometry(0.060, 0.011), slitMat);
  slit.position.set(0, -0.018, Math.sqrt(RB * RB - 0.018 * 0.018) + 0.002);
  slit.rotation.x = -0.32;
  const glint = new THREE.Mesh(
    new THREE.CircleGeometry(opts.glossy ? 0.015 : 0.012, 12),
    new THREE.MeshBasicMaterial({ color: opts.glossy ? '#FFFDF0' : '#FFF8DC' }),
  );
  glint.position.set(-0.018, 0.020, Math.sqrt(RB * RB - 0.018 * 0.018 - 0.020 * 0.020) + 0.002);
  glint.rotation.set(-0.35, -0.35, 0);
  const loop = new THREE.Mesh(new THREE.TorusGeometry(0.018, 0.0055, 8, 16), bellMat);
  loop.position.y = RB + 0.007;
  const hang = new THREE.Group();
  hang.position.y = -(RB + 0.012);
  hang.add(ball, slit, glint, loop);
  g.add(hang);
  return { group: g, bellMat };
}

export function buildRefinedBow(ribbonHex = '#E0475E', knotHex = '#FFA3B4') {
  const g = new THREE.Group();
  const wingMat = new THREE.MeshStandardMaterial({ color: ribbonHex, roughness: 0.42, metalness: 0.04 });
  const knotMat = new THREE.MeshStandardMaterial({ color: knotHex || ribbonHex, roughness: 0.38, metalness: 0.06 });

  const wingShape = new THREE.Shape();
  wingShape.moveTo(0, 0);
  wingShape.bezierCurveTo(0.056, 0.062, 0.138, 0.068, 0.138, 0.0);
  wingShape.bezierCurveTo(0.138, -0.068, 0.056, -0.062, 0, 0);
  const wingGeo = new THREE.ExtrudeGeometry(wingShape, {
    depth: 0.026,
    bevelEnabled: true,
    bevelSegments: 4,
    bevelSize: 0.009,
    bevelThickness: 0.009,
  });
  wingGeo.center();

  const tailShape = new THREE.Shape();
  tailShape.moveTo(0, 0);
  tailShape.bezierCurveTo(0.018, -0.018, 0.024, -0.064, 0.0, -0.078);
  tailShape.bezierCurveTo(-0.024, -0.064, -0.018, -0.018, 0, 0);
  const tailGeo = new THREE.ExtrudeGeometry(tailShape, {
    depth: 0.012,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.005,
    bevelThickness: 0.005,
  });

  for (const s of [-1, 1]) {
    const w = new THREE.Mesh(wingGeo, wingMat);
    w.position.set(s * 0.070, 0.002, 0);
    if (s < 0) w.scale.x = -1;
    w.rotation.y = s * -0.22;
    w.rotation.z = s * 0.10;
    g.add(w);

    const tail = new THREE.Mesh(tailGeo, wingMat);
    tail.position.set(s * 0.026, -0.022, 0.002);
    tail.rotation.z = s * 0.32;
    g.add(tail);
  }
  const knot = new THREE.Mesh(new THREE.SphereGeometry(0.035, 16, 12), knotMat);
  knot.scale.set(0.94, 0.88, 0.84);
  knot.position.z = 0.010;
  g.add(knot);
  return { group: g, wingMat, knotMat };
}

export function buildDaintyBow(ribbonHex = '#E0485C', knotHex = '#F598A8') {
  const g = new THREE.Group();
  const wingMat = new THREE.MeshStandardMaterial({ color: ribbonHex, roughness: 0.48, metalness: 0.06 });
  const knotMat = new THREE.MeshStandardMaterial({ color: knotHex || ribbonHex, roughness: 0.44, metalness: 0.08 });

  const wingShape = new THREE.Shape();
  wingShape.moveTo(0, 0);
  wingShape.bezierCurveTo(0.055, 0.056, 0.132, 0.062, 0.132, 0.0);
  wingShape.bezierCurveTo(0.132, -0.062, 0.055, -0.056, 0, 0);
  const wingGeo = new THREE.ExtrudeGeometry(wingShape, {
    depth: 0.022,
    bevelEnabled: true,
    bevelSegments: 3,
    bevelSize: 0.008,
    bevelThickness: 0.008,
  });
  wingGeo.center();

  for (const s of [-1, 1]) {
    const w = new THREE.Mesh(wingGeo, wingMat);
    w.position.set(s * 0.066, 0, 0);
    if (s < 0) w.scale.x = -1;
    w.rotation.y = s * -0.22;
    w.rotation.z = s * 0.08;
    g.add(w);
  }
  const knot = new THREE.Mesh(new THREE.SphereGeometry(0.032, 14, 10), knotMat);
  knot.scale.set(0.92, 0.88, 0.82);
  knot.position.z = 0.008;
  g.add(knot);
  return { group: g, wingMat, knotMat };
}

export function buildSakuraFlower() {
  const g = new THREE.Group();
  const leafMat = new THREE.MeshStandardMaterial({ color: '#76C770', roughness: 0.55 });
  const leafGeo = new THREE.SphereGeometry(0.044, 10, 8);
  leafGeo.scale(1.4, 0.58, 0.35);
  for (const s of [-1, 1]) {
    const lf = new THREE.Mesh(leafGeo, leafMat);
    lf.position.set(s * 0.058, -0.032, -0.012);
    lf.rotation.z = s * 0.48;
    g.add(lf);
  }

  const petalShape = new THREE.Shape();
  petalShape.moveTo(0, 0);
  petalShape.bezierCurveTo(-0.042, 0.038, -0.046, 0.092, -0.014, 0.105);
  petalShape.lineTo(0, 0.088);
  petalShape.lineTo(0.014, 0.105);
  petalShape.bezierCurveTo(0.046, 0.092, 0.042, 0.038, 0, 0);
  const petalGeo = new THREE.ExtrudeGeometry(petalShape, {
    depth: 0.012,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.004,
    bevelThickness: 0.004,
  });
  const petalMat = new THREE.MeshStandardMaterial({
    color: '#FFB6C8',
    roughness: 0.42,
    emissive: new THREE.Color('#FF8AA8'),
    emissiveIntensity: 0.10,
  });
  for (let i = 0; i < 5; i++) {
    const p = new THREE.Mesh(petalGeo, petalMat);
    p.rotation.z = (i / 5) * Math.PI * 2;
    p.rotation.x = -0.14;
    g.add(p);
  }
  const center = new THREE.Mesh(
    new THREE.SphereGeometry(0.028, 12, 10),
    new THREE.MeshStandardMaterial({ color: '#FFE07D', roughness: 0.35, emissive: new THREE.Color('#E8A624'), emissiveIntensity: 0.14 }),
  );
  center.scale.set(1, 1, 0.65);
  center.position.z = 0.015;
  g.add(center);
  return g;
}

export function buildKobanCharm() {
  const g = new THREE.Group();
  const goldMat = new THREE.MeshStandardMaterial({
    color: '#FFD85E',
    roughness: 0.22,
    metalness: 0.16,
    emissive: new THREE.Color('#9E6A12'),
    emissiveIntensity: 0.18,
  });
  const loop = new THREE.Mesh(new THREE.TorusGeometry(0.016, 0.005, 8, 16), goldMat);
  const coinGeo = new THREE.CylinderGeometry(0.056, 0.056, 0.016, 22);
  coinGeo.rotateX(Math.PI / 2);
  coinGeo.scale(0.86, 1.18, 1.0);
  const coin = new THREE.Mesh(coinGeo, goldMat);
  coin.position.y = -0.068;

  const ridgeMat = new THREE.MeshStandardMaterial({ color: '#D49A28', roughness: 0.30, metalness: 0.20 });
  for (const ry of [-0.044, -0.068, -0.092]) {
    const ridge = new THREE.Mesh(new THREE.BoxGeometry(0.054, 0.006, 0.020), ridgeMat);
    ridge.position.y = ry;
    g.add(ridge);
  }
  g.add(loop, coin);
  return g;
}

export function buildHeadTangerine() {
  const g = new THREE.Group();
  const aoTex = makeSoftShadowTexture();
  const ao = new THREE.Mesh(
    new THREE.PlaneGeometry(0.32, 0.24),
    new THREE.MeshBasicMaterial({ map: aoTex, transparent: true, depthWrite: false, opacity: 0.42 }),
  );
  ao.rotation.x = -Math.PI / 2;
  ao.position.y = -0.095;

  const bodyMat = new THREE.MeshStandardMaterial({
    color: '#FF9424',
    roughness: 0.32,
    metalness: 0.04,
    emissive: new THREE.Color('#B84B04'),
    emissiveIntensity: 0.08,
  });
  const orb = new THREE.Mesh(new THREE.SphereGeometry(0.115, 22, 16), bodyMat);
  orb.scale.set(1.12, 0.90, 1.08);
  const glint = new THREE.Mesh(
    new THREE.CircleGeometry(0.022, 12),
    new THREE.MeshBasicMaterial({ color: '#FFF6CF', transparent: true, opacity: 0.78 }),
  );
  glint.position.set(-0.045, 0.052, 0.096);
  glint.rotation.set(-0.55, -0.35, 0.35);

  const calyxMat = new THREE.MeshStandardMaterial({ color: '#3F9640', roughness: 0.45 });
  const calyx = new THREE.Mesh(new THREE.CylinderGeometry(0.026, 0.012, 0.016, 6), calyxMat);
  calyx.position.y = 0.100;

  const leafShape = new THREE.Shape();
  leafShape.moveTo(0, 0);
  leafShape.quadraticCurveTo(0.068, 0.066, 0.125, 0.016);
  leafShape.quadraticCurveTo(0.060, -0.026, 0, 0);
  const leafGeo = new THREE.ExtrudeGeometry(leafShape, {
    depth: 0.008,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.003,
    bevelThickness: 0.003,
  });
  const leaf = new THREE.Mesh(leafGeo, new THREE.MeshStandardMaterial({ color: '#56B850', roughness: 0.42 }));
  leaf.position.set(0.005, 0.102, 0.0);
  leaf.rotation.set(-0.18, 0.25, 0.15);

  g.add(ao, orb, glint, calyx, leaf);
  return g;
}

export function buildStripedScarf(neckR, zScale = MOCHI_Z_SCALE, primaryHex = '#3D5A80', secondaryHex = '#F4F7FC') {
  const g = new THREE.Group();
  const navyMat = new THREE.MeshStandardMaterial({ color: primaryHex, roughness: 0.78 });
  const creamMat = new THREE.MeshStandardMaterial({ color: secondaryHex, roughness: 0.78 });

  const segs = 12;
  const rScarf = neckR + 0.018;
  for (let i = 0; i < segs; i++) {
    const a0 = mix(-1.46, 1.46, i / segs);
    const a1 = mix(-1.46, 1.46, (i + 1) / segs);
    const seg = new TaperTube3D(6, 8, i % 2 === 0 ? navyMat : creamMat, 5);
    seg.update(
      (t, out) => {
        const a = mix(a0, a1, t);
        out.set(Math.sin(a) * rScarf, -0.030 * Math.cos(a), Math.cos(a) * rScarf * zScale);
      },
      () => 0.054,
    );
    g.add(seg.mesh);
  }

  // Cute draped scarf tail resting on left upper chest with soft rounded knit tip
  const tailSegs = 4;
  const tailZ = rScarf * zScale + 0.025;
  for (let i = 0; i < tailSegs; i++) {
    const u0 = i / tailSegs;
    const u1 = (i + 1) / tailSegs;
    const tSeg = new TaperTube3D(6, 8, i % 2 === 0 ? creamMat : navyMat, 6);
    tSeg.update(
      (t, out) => {
        const u = mix(u0, u1, t);
        out.set(-0.14 - u * 0.09, -0.035 - u * 0.16, tailZ + Math.sin(u * Math.PI) * 0.028);
      },
      (t) => {
        const u = mix(u0, u1, t);
        const baseR = mix(0.048, 0.054, Math.min(u / 0.85, 1.0));
        const tipFade = u > 0.82 ? Math.cos(((u - 0.82) / 0.18) * Math.PI * 0.35) : 1.0;
        return baseR * tipFade;
      },
    );
    g.add(tSeg.mesh);
  }
  const tipCap = new THREE.Mesh(new THREE.SphereGeometry(1, 12, 10), navyMat);
  tipCap.scale.set(0.038, 0.030, 0.038);
  tipCap.position.set(-0.23, -0.195, tailZ);
  g.add(tipCap);
  return g;
}

export function buildCloudMane(neckR, zScale = MOCHI_Z_SCALE) {
  const g = new THREE.Group();
  const puffMat = new THREE.MeshStandardMaterial({
    color: '#FFFDF9',
    roughness: 0.90,
    emissive: new THREE.Color('#FFF6EC'),
    emissiveIntensity: 0.36,
  });
  const puffGeo = new THREE.SphereGeometry(1, 14, 12);
  const count = 15;
  for (let i = 0; i < count; i++) {
    const u = i / (count - 1);
    const a = mix(-1.42, 1.42, u);
    const centerCradle = Math.abs(a) < 0.24 ? 0.84 : 1.0;
    const pr = (0.068 + 0.016 * Math.sin(u * Math.PI)) * centerCradle;
    const puff = new THREE.Mesh(puffGeo, puffMat);
    puff.scale.set(pr * 1.32, pr * 0.86, pr * 1.08);
    puff.position.set(
      Math.sin(a) * (neckR + 0.024),
      -0.066 - 0.026 * Math.cos(a),
      Math.cos(a) * (neckR + 0.024) * zScale,
    );
    g.add(puff);
  }
  return g;
}

export function buildPearlDrop() {
  const g = new THREE.Group();
  const bezelMat = new THREE.MeshStandardMaterial({
    color: '#EDE4FC',
    roughness: 0.24,
    metalness: 0.22,
    emissive: new THREE.Color('#9080BE'),
    emissiveIntensity: 0.16,
  });
  const loop = new THREE.Mesh(new THREE.TorusGeometry(0.016, 0.0048, 8, 16), bezelMat);
  const gemMat = new THREE.MeshStandardMaterial({
    color: '#70CEFF',
    roughness: 0.12,
    metalness: 0.08,
    emissive: new THREE.Color('#2C78C4'),
    emissiveIntensity: 0.28,
  });
  const gemGeo = new THREE.SphereGeometry(0.048, 18, 14);
  gemGeo.scale(0.90, 1.28, 0.82);
  const gem = new THREE.Mesh(gemGeo, gemMat);
  gem.position.y = -0.058;
  const glint = new THREE.Mesh(
    new THREE.CircleGeometry(0.012, 10),
    new THREE.MeshBasicMaterial({ color: '#FFFFFF' }),
  );
  glint.position.set(-0.015, -0.038, 0.036);
  glint.rotation.set(-0.3, -0.3, 0);
  g.add(loop, gem, glint);
  return g;
}

export function buildStarCharm(starHex = '#F6D56E', rimHex = '#C29632') {
  const g = new THREE.Group();
  const shape = new THREE.Shape();
  shape.moveTo(0, 1);
  shape.quadraticCurveTo(0.18, 0.22, 0.92, 0);
  shape.quadraticCurveTo(0.18, -0.18, 0, -1);
  shape.quadraticCurveTo(-0.18, -0.18, -0.92, 0);
  shape.quadraticCurveTo(-0.18, 0.22, 0, 1);
  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: 0.22,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.06,
    bevelThickness: 0.06,
  });
  geo.center();
  const starMat = new THREE.MeshStandardMaterial({
    color: starHex,
    emissive: new THREE.Color(starHex),
    emissiveIntensity: 0.24,
    roughness: 0.22,
    metalness: 0.20,
  });
  const star = new THREE.Mesh(geo, starMat);
  star.scale.setScalar(0.068);
  star.position.y = -0.062;
  const loop = new THREE.Mesh(
    new THREE.TorusGeometry(0.016, 0.005, 8, 14),
    new THREE.MeshStandardMaterial({ color: rimHex, roughness: 0.26, metalness: 0.25 }),
  );
  g.add(star, loop);
  return { group: g, starMat };
}

export function buildMiniKerchief(neckR, zScale = MOCHI_Z_SCALE, mainHex = '#D9434E', dotHex = '#FFF4DF') {
  const g = new THREE.Group();
  const clothMat = new THREE.MeshStandardMaterial({ color: mainHex, roughness: 0.72, metalness: 0.02 });
  const dotMat = new THREE.MeshStandardMaterial({ color: dotHex, roughness: 0.65 });

  // Soft curved collar roll hugging neck
  const roll = new TaperTube3D(24, 8, clothMat, 4);
  const rBand = neckR + 0.018;
  roll.update(
    (t, out) => {
      const a = mix(-1.42, 1.42, t);
      out.set(Math.sin(a) * rBand, -0.022 * Math.cos(a), Math.cos(a) * rBand * zScale);
    },
    (t) => 0.028 * (0.45 + 0.55 * smoothstep(0, 0.25, Math.min(t, 1 - t))),
  );
  g.add(roll.mesh);

  // Cute curved triangular bib front hugging upper chest
  const bibShape = new THREE.Shape();
  bibShape.moveTo(-0.22, 0.0);
  bibShape.quadraticCurveTo(0, -0.02, 0.22, 0.0);
  bibShape.quadraticCurveTo(0.11, -0.15, 0.0, -0.205);
  bibShape.quadraticCurveTo(-0.11, -0.15, -0.22, 0.0);
  const bibGeo = new THREE.ExtrudeGeometry(bibShape, {
    depth: 0.020,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.008,
    bevelThickness: 0.008,
  });
  const pos = bibGeo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i);
    const y = pos.getY(i);
    const z = pos.getZ(i);
    const curveZ = -Math.pow(x / 0.22, 2) * 0.065 + Math.max(0, -y) * 0.16;
    pos.setZ(i, z + curveZ);
  }
  bibGeo.computeVertexNormals();
  const bib = new THREE.Mesh(bibGeo, clothMat);
  bib.position.set(0, -0.015, rBand * zScale + 0.002);
  g.add(bib);

  // 3 subtle cream polka dots on the folded kerchief
  const dotGeo = new THREE.SphereGeometry(0.015, 10, 8);
  dotGeo.scale(1, 1, 0.45);
  for (const [dx, dy, dz] of [
    [-0.078, -0.072, rBand * zScale + 0.026],
    [0.078, -0.072, rBand * zScale + 0.026],
    [0.0, -0.140, rBand * zScale + 0.044],
  ]) {
    const d = new THREE.Mesh(dotGeo, dotMat);
    d.position.set(dx, dy, dz);
    g.add(d);
  }
  return g;
}

export function buildBoneCharm(colorHex = '#FFE07D') {
  const g = new THREE.Group();
  const mat = new THREE.MeshStandardMaterial({
    color: colorHex,
    roughness: 0.22,
    metalness: 0.18,
    emissive: new THREE.Color('#9E6A12'),
    emissiveIntensity: 0.16,
  });
  const loop = new THREE.Mesh(new THREE.TorusGeometry(0.016, 0.005, 8, 16), mat);
  const bar = new THREE.Mesh(new THREE.CapsuleGeometry(0.017, 0.080, 6, 12), mat);
  bar.rotation.z = Math.PI / 2;
  bar.position.y = -0.056;
  const knobGeo = new THREE.SphereGeometry(0.022, 12, 10);
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const k = new THREE.Mesh(knobGeo, mat);
      k.position.set(sx * 0.048, -0.056 + sy * 0.016, 0);
      g.add(k);
    }
  }
  g.add(loop, bar);
  return g;
}

export function buildDaisyFlower(petalHex = '#FFFDF8', centerHex = '#FFD45E') {
  const g = new THREE.Group();
  const leafMat = new THREE.MeshStandardMaterial({ color: '#70C46B', roughness: 0.55 });
  const leafGeo = new THREE.SphereGeometry(0.040, 10, 8);
  leafGeo.scale(1.4, 0.56, 0.35);
  for (const s of [-1, 1]) {
    const lf = new THREE.Mesh(leafGeo, leafMat);
    lf.position.set(s * 0.054, -0.030, -0.012);
    lf.rotation.z = s * 0.48;
    g.add(lf);
  }
  const petalShape = new THREE.Shape();
  petalShape.moveTo(0, 0);
  petalShape.bezierCurveTo(-0.028, 0.036, -0.032, 0.095, 0, 0.106);
  petalShape.bezierCurveTo(0.032, 0.095, 0.028, 0.036, 0, 0);
  const petalGeo = new THREE.ExtrudeGeometry(petalShape, {
    depth: 0.011,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.004,
    bevelThickness: 0.004,
  });
  const petalMat = new THREE.MeshStandardMaterial({
    color: petalHex,
    roughness: 0.38,
    emissive: new THREE.Color('#FFF2DA'),
    emissiveIntensity: 0.14,
  });
  for (let i = 0; i < 6; i++) {
    const p = new THREE.Mesh(petalGeo, petalMat);
    p.rotation.z = (i / 6) * Math.PI * 2;
    p.rotation.x = -0.14;
    g.add(p);
  }
  const center = new THREE.Mesh(
    new THREE.SphereGeometry(0.028, 12, 10),
    new THREE.MeshStandardMaterial({
      color: centerHex,
      roughness: 0.32,
      emissive: new THREE.Color('#E8A624'),
      emissiveIntensity: 0.16,
    }),
  );
  center.scale.set(1, 1, 0.65);
  center.position.z = 0.015;
  g.add(center);
  return g;
}

export function buildMiniStrawberry() {
  const g = new THREE.Group();
  const ao = new THREE.Mesh(
    new THREE.PlaneGeometry(0.28, 0.22),
    new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.40 }),
  );
  ao.rotation.x = -Math.PI / 2;
  ao.position.y = -0.105;

  const bodyGeo = new THREE.SphereGeometry(0.108, 20, 16);
  const pos = bodyGeo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i);
    const y = pos.getY(i);
    const z = pos.getZ(i);
    const taper = mix(0.68, 1.12, smoothstep(-0.108, 0.06, y));
    pos.setXYZ(i, x * taper, y * 1.16, z * taper);
  }
  bodyGeo.computeVertexNormals();
  const body = new THREE.Mesh(
    bodyGeo,
    new THREE.MeshStandardMaterial({
      color: '#FF4E6A',
      roughness: 0.30,
      metalness: 0.04,
      emissive: new THREE.Color('#9E1832'),
      emissiveIntensity: 0.10,
    }),
  );
  const glint = new THREE.Mesh(
    new THREE.CircleGeometry(0.020, 10),
    new THREE.MeshBasicMaterial({ color: '#FFF0F4', transparent: true, opacity: 0.80 }),
  );
  glint.position.set(-0.042, 0.056, 0.088);
  glint.rotation.set(-0.45, -0.35, 0.3);

  const seedMat = new THREE.MeshBasicMaterial({ color: '#FFEBB4' });
  const seedGeo = new THREE.SphereGeometry(0.008, 6, 6);
  for (const [a, sy] of [
    [-0.55, 0.02], [-0.15, -0.02], [0.25, 0.03], [0.60, -0.01], [-0.35, -0.06], [0.35, -0.06],
  ]) {
    const sr = 0.102 * mix(0.75, 1.08, smoothstep(-0.08, 0.06, sy));
    const sd = new THREE.Mesh(seedGeo, seedMat);
    sd.scale.set(0.8, 1.3, 0.6);
    sd.position.set(Math.sin(a) * sr, sy, Math.cos(a) * sr);
    g.add(sd);
  }

  const leafMat = new THREE.MeshStandardMaterial({ color: '#46B658', roughness: 0.44 });
  for (let i = 0; i < 5; i++) {
    const lf = new THREE.Mesh(new THREE.ConeGeometry(0.026, 0.072, 6), leafMat);
    const a = (i / 5) * Math.PI * 2 + 0.3;
    lf.position.set(Math.cos(a) * 0.026, 0.122, Math.sin(a) * 0.026);
    lf.rotation.set(Math.sin(a) * 1.15, 0, -Math.cos(a) * 1.15);
    g.add(lf);
  }
  const stem = new THREE.Mesh(new THREE.CylinderGeometry(0.010, 0.014, 0.040, 8), leafMat);
  stem.position.y = 0.145;
  g.add(ao, body, glint, stem);
  return g;
}

export function buildMiniPeach() {
  const g = new THREE.Group();
  const ao = new THREE.Mesh(
    new THREE.PlaneGeometry(0.28, 0.22),
    new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.40 }),
  );
  ao.rotation.x = -Math.PI / 2;
  ao.position.y = -0.095;

  const orb = new THREE.Mesh(
    new THREE.SphereGeometry(0.112, 22, 16),
    new THREE.MeshStandardMaterial({
      color: '#FFA89A',
      roughness: 0.36,
      metalness: 0.02,
      emissive: new THREE.Color('#D95C6E'),
      emissiveIntensity: 0.10,
    }),
  );
  orb.scale.set(1.06, 0.96, 1.04);
  const topTip = new THREE.Mesh(
    new THREE.ConeGeometry(0.056, 0.058, 16),
    new THREE.MeshStandardMaterial({ color: '#FF8688', roughness: 0.38 }),
  );
  topTip.position.y = 0.095;
  const glint = new THREE.Mesh(
    new THREE.CircleGeometry(0.022, 10),
    new THREE.MeshBasicMaterial({ color: '#FFF6F4', transparent: true, opacity: 0.78 }),
  );
  glint.position.set(-0.044, 0.052, 0.094);
  glint.rotation.set(-0.45, -0.35, 0.3);

  const leafShape = new THREE.Shape();
  leafShape.moveTo(0, 0);
  leafShape.quadraticCurveTo(0.062, 0.060, 0.116, 0.015);
  leafShape.quadraticCurveTo(0.056, -0.024, 0, 0);
  const leafGeo = new THREE.ExtrudeGeometry(leafShape, {
    depth: 0.008,
    bevelEnabled: true,
    bevelSegments: 2,
    bevelSize: 0.003,
    bevelThickness: 0.003,
  });
  const leafMat = new THREE.MeshStandardMaterial({ color: '#56BC58', roughness: 0.42 });
  for (const [s, rot] of [[1, 0.25], [-1, -0.35]]) {
    const leaf = new THREE.Mesh(leafGeo, leafMat);
    leaf.position.set(s * 0.008, 0.106, 0);
    if (s < 0) leaf.scale.x = -1;
    leaf.rotation.set(-0.15, 0.2 * s, rot);
    g.add(leaf);
  }
  g.add(ao, orb, topTip, glint);
  return g;
}

export function buildMiniBeret(capHex = '#C87D74', stemHex = '#FFF3E4') {
  const g = new THREE.Group();
  const ao = new THREE.Mesh(
    new THREE.PlaneGeometry(0.38, 0.30),
    new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.42 }),
  );
  ao.rotation.x = -Math.PI / 2;
  ao.position.y = -0.055;

  const capMat = new THREE.MeshStandardMaterial({
    color: capHex,
    roughness: 0.72,
    emissive: new THREE.Color(capHex),
    emissiveIntensity: 0.08,
  });
  const puff = new THREE.Mesh(new THREE.SphereGeometry(0.20, 24, 16), capMat);
  puff.scale.set(1.16, 0.48, 1.08);
  const band = new THREE.Mesh(new THREE.TorusGeometry(0.155, 0.022, 8, 24), capMat);
  band.rotation.x = Math.PI / 2;
  band.position.y = -0.042;
  const stem = new THREE.Mesh(
    new THREE.CapsuleGeometry(0.012, 0.036, 4, 8),
    new THREE.MeshStandardMaterial({ color: stemHex, roughness: 0.55 }),
  );
  stem.position.set(0.01, 0.104, 0.0);
  stem.rotation.z = -0.22;
  g.add(ao, puff, band, stem);
  return g;
}

export function buildMiniCrown() {
  const g = new THREE.Group();
  const ao = new THREE.Mesh(
    new THREE.PlaneGeometry(0.32, 0.26),
    new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.40 }),
  );
  ao.rotation.x = -Math.PI / 2;
  ao.position.y = -0.055;

  const goldMat = new THREE.MeshStandardMaterial({
    color: '#FFE06E',
    roughness: 0.22,
    metalness: 0.22,
    emissive: new THREE.Color('#B87B14'),
    emissiveIntensity: 0.20,
  });
  const band = new THREE.Mesh(new THREE.CylinderGeometry(0.138, 0.118, 0.072, 24), goldMat);
  const pearlMat = new THREE.MeshStandardMaterial({ color: '#FFFDF8', roughness: 0.18, emissive: new THREE.Color('#FFF2CC'), emissiveIntensity: 0.16 });
  for (let i = 0; i < 5; i++) {
    const a = (i / 5) * Math.PI * 2;
    const spike = new THREE.Mesh(new THREE.ConeGeometry(0.036, 0.078, 8), goldMat);
    spike.position.set(Math.sin(a) * 0.112, 0.068, Math.cos(a) * 0.112);
    const pearl = new THREE.Mesh(new THREE.SphereGeometry(0.016, 10, 8), pearlMat);
    pearl.position.set(Math.sin(a) * 0.112, 0.108, Math.cos(a) * 0.112);
    g.add(spike, pearl);
  }
  const gem = new THREE.Mesh(
    new THREE.SphereGeometry(0.022, 10, 8),
    new THREE.MeshStandardMaterial({ color: '#74C8FF', roughness: 0.15, emissive: new THREE.Color('#2874C4'), emissiveIntensity: 0.28 }),
  );
  gem.scale.set(0.9, 1.1, 0.65);
  gem.position.set(0, -0.004, 0.132);
  g.add(ao, band, gem);
  return g;
}

export function buildBotHalo(colorHex = '#7DD3FC') {
  const g = new THREE.Group();
  const haloMat = new THREE.MeshBasicMaterial({ color: colorHex });
  const ring = new THREE.Mesh(new THREE.TorusGeometry(0.24, 0.024, 12, 36), haloMat);
  ring.rotation.x = Math.PI / 2;
  const glowMat = new THREE.MeshBasicMaterial({ color: colorHex, transparent: true, opacity: 0.28, depthWrite: false });
  const glow = new THREE.Mesh(new THREE.TorusGeometry(0.24, 0.048, 10, 36), glowMat);
  glow.rotation.x = Math.PI / 2;
  g.add(ring, glow);
  return g;
}

export function buildBotAntenna(stemHex = '#D9A84E', orbHex = '#FFB84D') {
  const g = new THREE.Group();
  const baseMat = new THREE.MeshStandardMaterial({ color: '#4A3C32', roughness: 0.28, metalness: 0.40 });
  const stemMat = new THREE.MeshStandardMaterial({ color: stemHex, roughness: 0.26, metalness: 0.35 });
  const orbMat = new THREE.MeshBasicMaterial({ color: orbHex });

  const base = new THREE.Mesh(new THREE.CylinderGeometry(0.068, 0.088, 0.045, 16), baseMat);
  const stem = new TaperTube3D(12, 8, stemMat, 4);
  stem.update(
    (t, out) => {
      out.set(Math.sin(t * Math.PI * 0.65) * 0.04, t * 0.22, -t * t * 0.02);
    },
    (t) => mix(0.020, 0.014, t),
  );
  const orb = new THREE.Mesh(new THREE.SphereGeometry(0.056, 16, 12), orbMat);
  orb.position.set(Math.sin(Math.PI * 0.65) * 0.04, 0.235, -0.02);
  g.add(base, stem.mesh, orb);
  return g;
}

export function buildBambooSprout() {
  const g = new THREE.Group();
  const stemMat = new THREE.MeshStandardMaterial({ color: '#5A9E48', roughness: 0.38, metalness: 0.04 });
  const leafMat = new THREE.MeshStandardMaterial({ color: '#6FB854', roughness: 0.34, metalness: 0.02, side: THREE.DoubleSide });
  const leafDarkMat = new THREE.MeshStandardMaterial({ color: '#4E8F3E', roughness: 0.38, side: THREE.DoubleSide });
  const dewMat = new THREE.MeshPhysicalMaterial({ color: '#E8FAFF', roughness: 0.08, transmission: 0.2, clearcoat: 1.0 });

  const stem = new TaperTube3D(10, 8, stemMat, 4);
  stem.update(
    (t, out) => out.set(Math.sin(t * 2.2) * 0.022, t * 0.17, -t * t * 0.015),
    (t) => mix(0.022, 0.013, t),
  );
  const makeLeaf = (side, len, wid, mat) => {
    const shape = new THREE.Shape();
    shape.moveTo(0, 0);
    shape.quadraticCurveTo(len * 0.42, wid * 0.95, len, 0.01);
    shape.quadraticCurveTo(len * 0.42, -wid * 0.80, 0, 0);
    const geo = new THREE.ExtrudeGeometry(shape, { depth: 0.012, bevelEnabled: true, bevelThickness: 0.004, bevelSize: 0.004, bevelSegments: 2 });
    const mesh = new THREE.Mesh(geo, mat);
    mesh.position.set(0.008 * side, 0.155, -0.01);
    mesh.rotation.set(0.24, side * 0.22, side < 0 ? Math.PI - 0.52 : 0.48);
    return mesh;
  };
  const leafL = makeLeaf(-1, 0.17, 0.064, leafMat);
  const leafR = makeLeaf(1, 0.145, 0.056, leafDarkMat);
  const dew = new THREE.Mesh(new THREE.SphereGeometry(0.020, 12, 10), dewMat);
  dew.position.set(0.078, 0.205, 0.008);
  g.add(stem.mesh, leafL, leafR, dew);
  return g;
}

export function buildAcornCap() {
  const g = new THREE.Group();
  const capMat = new THREE.MeshStandardMaterial({ color: '#7D4D2C', roughness: 0.62, metalness: 0.02 });
  const rimMat = new THREE.MeshStandardMaterial({ color: '#9E6A42', roughness: 0.56 });
  const twigMat = new THREE.MeshStandardMaterial({ color: '#5A3620', roughness: 0.68 });

  const dome = new THREE.Mesh(new THREE.SphereGeometry(0.21, 20, 14, 0, Math.PI * 2, 0, Math.PI * 0.55), capMat);
  dome.scale.set(1.06, 0.66, 0.98);
  dome.position.y = -0.01;
  const rim = new THREE.Mesh(new THREE.TorusGeometry(0.205, 0.028, 10, 24), rimMat);
  rim.rotation.x = Math.PI / 2;
  rim.scale.set(1.04, 0.96, 1.0);
  const twig = new TaperTube3D(8, 6, twigMat, 3);
  twig.update(
    (t, out) => out.set(Math.sin(t * 1.4) * 0.028, 0.105 + t * 0.085, -t * 0.02),
    (t) => mix(0.026, 0.015, t),
  );
  // Subtle quilted scale beads around the acorn cap
  const beadGeo = new THREE.SphereGeometry(0.026, 8, 6);
  for (let i = 0; i < 8; i++) {
    const a = (i / 8) * Math.PI * 2;
    const b = new THREE.Mesh(beadGeo, rimMat);
    b.scale.set(1.2, 0.85, 0.8);
    b.position.set(Math.cos(a) * 0.175, 0.048, Math.sin(a) * 0.165);
    g.add(b);
  }
  g.add(dome, rim, twig.mesh);
  return g;
}

export function buildLotusLeafHat() {
  const g = new THREE.Group();
  const leafMat = new THREE.MeshStandardMaterial({ color: '#65B562', roughness: 0.42, metalness: 0.02, side: THREE.DoubleSide });
  const rimMat = new THREE.MeshStandardMaterial({ color: '#4E964D', roughness: 0.48, side: THREE.DoubleSide });
  const veinMat = new THREE.MeshStandardMaterial({ color: '#9BE086', roughness: 0.38 });
  const stemMat = new THREE.MeshStandardMaterial({ color: '#4A8E49', roughness: 0.46 });
  const dropMat = new THREE.MeshPhysicalMaterial({ color: '#E6F9FF', roughness: 0.06, clearcoat: 1.0, clearcoatRoughness: 0.08 });

  // Smooth organically domed miniature lotus-leaf umbrella/beret (zero sawblade spikes!)
  const radSegs = 48;
  const ringSegs = 12;
  const positions = [];
  const indices = [];
  const maxR = 0.270;
  for (let ir = 0; ir <= ringSegs; ir++) {
    const u = ir / ringSegs;
    for (let ia = 0; ia <= radSegs; ia++) {
      const a = (ia / radSegs) * Math.PI * 2;
      // Ultra-soft 5-lobe edge undulation + one tiny cute side notch near angle 0.35
      const undul = 1.0 + Math.sin(a * 5.0) * 0.022;
      const notchD = Math.abs(Math.atan2(Math.sin(a - 0.55), Math.cos(a - 0.55)));
      const notch = 1.0 - Math.exp(-Math.pow(notchD / 0.16, 2.0)) * 0.24 * smoothstep(0.35, 1.0, u);
      const r = maxR * u * undul * notch;
      // Smooth umbrella dome arching down gently at the brim
      const y = 0.072 * (1.0 - u * u) - 0.006 * Math.sin(a * 5.0) * u * u;
      positions.push(Math.cos(a) * r, y, Math.sin(a) * r);
    }
  }
  const row = radSegs + 1;
  for (let ir = 0; ir < ringSegs; ir++) {
    for (let ia = 0; ia < radSegs; ia++) {
      const p0 = ir * row + ia;
      const p1 = p0 + 1;
      const p2 = p0 + row;
      const p3 = p2 + 1;
      indices.push(p0, p1, p2);
      indices.push(p1, p3, p2);
    }
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  const leaf = new THREE.Mesh(geo, leafMat);
  g.add(leaf);

  // Thin darker soft underside rim cushion so the leaf has tactile plush thickness
  const under = new THREE.Mesh(new THREE.TorusGeometry(0.242, 0.012, 8, 40), rimMat);
  under.rotation.x = Math.PI / 2;
  under.position.y = 0.002;
  g.add(under);

  // Delicate lighter-green radial veins hugging the dome curve
  for (let i = 0; i < 6; i++) {
    const a = (i / 6) * Math.PI * 2 + 0.15;
    if (Math.abs(Math.atan2(Math.sin(a - 0.55), Math.cos(a - 0.55))) < 0.25) continue;
    const vein = new TaperTube3D(8, 5, veinMat, 3);
    vein.update(
      (t, out) => {
        const u = mix(0.08, 0.86, t);
        const rr = maxR * u * (1.0 + Math.sin(a * 5.0) * 0.022);
        const yy = 0.072 * (1.0 - u * u) + 0.006;
        out.set(Math.cos(a) * rr, yy, Math.sin(a) * rr);
      },
      (t) => mix(0.007, 0.003, t),
    );
    g.add(vein.mesh);
  }

  // Slender curved stem arching gracefully on top
  const stem = new TaperTube3D(10, 6, stemMat, 3);
  stem.update(
    (t, out) => out.set(Math.sin(t * 2.1) * 0.036, 0.068 + t * 0.082, -Math.pow(t, 1.4) * 0.035),
    (t) => mix(0.016, 0.010, t),
  );
  const dew = new THREE.Mesh(new THREE.SphereGeometry(0.028, 14, 12), dropMat);
  dew.scale.set(1.04, 0.78, 1.04);
  dew.position.set(-0.105, 0.066, 0.095);
  g.add(stem.mesh, dew);
  return g;
}

export function buildMiniWitchHat(hatHex = '#4E447E', bandHex = '#F6CE5B') {
  const g = new THREE.Group();
  const hatMat = new THREE.MeshStandardMaterial({ color: hatHex, roughness: 0.48, metalness: 0.05 });
  const bandMat = new THREE.MeshStandardMaterial({ color: bandHex, roughness: 0.28, metalness: 0.42, emissive: bandHex, emissiveIntensity: 0.16 });
  const brim = new THREE.Mesh(new THREE.CylinderGeometry(0.32, 0.34, 0.028, 28), hatMat);
  // Slight wave on brim for storybook charm
  const bPos = brim.geometry.attributes.position;
  for (let i = 0; i < bPos.count; i++) {
    const x = bPos.getX(i);
    const z = bPos.getZ(i);
    const a = Math.atan2(z, x);
    bPos.setY(i, bPos.getY(i) + Math.sin(a * 2.0 + 0.5) * 0.014 * Math.hypot(x, z));
  }
  brim.geometry.computeVertexNormals();

  // Gently curved pointed witch hat cone
  const cone = new TaperTube3D(14, 16, hatMat, 4);
  cone.update(
    (t, out) => out.set(Math.pow(t, 2.0) * 0.14, 0.012 + t * 0.38, -Math.pow(t, 1.8) * 0.08),
    (t) => mix(0.20, 0.012, Math.pow(t, 0.88)),
  );
  const hangStem = new THREE.Mesh(
    new THREE.CylinderGeometry(0.006, 0.006, 0.085, 8),
    bandMat,
  );
  hangStem.position.set(0.165, 0.348, -0.08);
  hangStem.rotation.z = -0.28;
  const { group: tipStar } = buildStarCharm('#FFE885', '#C89828');
  tipStar.scale.setScalar(0.88);
  tipStar.position.set(0.180, 0.348, -0.08);

  const band = new THREE.Mesh(new THREE.TorusGeometry(0.185, 0.026, 10, 24), bandMat);
  band.rotation.x = Math.PI / 2;
  band.position.y = 0.036;

  // Front miniature diamond-star buckle
  const buckle = new THREE.Mesh(new THREE.OctahedronGeometry(0.044, 0), new THREE.MeshStandardMaterial({
    color: '#FFF4C2', roughness: 0.18, metalness: 0.55, emissive: '#FFE27A', emissiveIntensity: 0.35,
  }));
  buckle.scale.set(0.95, 1.05, 0.48);
  buckle.position.set(0, 0.048, 0.198);

  g.add(brim, cone.mesh, hangStem, tipStar, band, buckle);
  return g;
}

export function buildSailorCap() {
  const g = new THREE.Group();
  const whiteMat = new THREE.MeshStandardMaterial({ color: '#FFFDF8', roughness: 0.56, metalness: 0.02 });
  const navyMat = new THREE.MeshStandardMaterial({ color: '#2D4C7C', roughness: 0.48, metalness: 0.04 });
  const goldMat = new THREE.MeshStandardMaterial({ color: '#F6CF65', roughness: 0.24, metalness: 0.48, emissive: '#E6B848', emissiveIntensity: 0.18 });

  // Crisp navy ribbon band (clearly visible between white cuff and plump crown)
  const band = new THREE.Mesh(new THREE.CylinderGeometry(0.216, 0.210, 0.090, 28), navyMat);
  band.position.y = 0.048;

  // Plump rounded top crown
  const crown = new THREE.Mesh(new THREE.SphereGeometry(0.246, 26, 18), whiteMat);
  crown.scale.set(1.06, 0.50, 1.06);
  crown.position.y = 0.122;

  // Cute upturned rolled white brim cuff
  const cuff = new THREE.Mesh(new THREE.TorusGeometry(0.206, 0.022, 12, 32), whiteMat);
  cuff.rotation.x = Math.PI / 2;
  cuff.position.y = 0.002;

  // Front golden anchor/button emblem sitting proudly on the navy band
  const emblemRing = new THREE.Mesh(new THREE.TorusGeometry(0.034, 0.010, 8, 18), goldMat);
  emblemRing.position.set(0, 0.056, 0.218);
  const emblemCore = new THREE.Mesh(new THREE.SphereGeometry(0.019, 10, 8), goldMat);
  emblemCore.scale.set(1.0, 1.0, 0.65);
  emblemCore.position.set(0, 0.056, 0.222);

  g.add(band, crown, cuff, emblemRing, emblemCore);
  return g;
}

export function buildCrescentMoon(colorHex = '#FFE68A') {
  const g = new THREE.Group();
  const shape = new THREE.Shape();
  // True slim storybook crescent moon built from outer circle minus offset inner arc
  const R = 0.140;
  const r = 0.112;
  const cx = 0.068;
  const cy = 0.018;
  const outerPts = 28;
  const startA = 0.72;
  const endA = Math.PI * 2 - 0.92;
  for (let i = 0; i <= outerPts; i++) {
    const a = mix(startA, endA, i / outerPts);
    const x = Math.cos(a) * R;
    const y = Math.sin(a) * R;
    if (i === 0) shape.moveTo(x, y);
    else shape.lineTo(x, y);
  }
  const ex = Math.cos(endA) * R;
  const ey = Math.sin(endA) * R;
  const sx = Math.cos(startA) * R;
  const sy = Math.sin(startA) * R;
  const inEndA = Math.atan2(ey - cy, ex - cx);
  let inStartA = Math.atan2(sy - cy, sx - cx);
  if (inStartA > inEndA) inStartA -= Math.PI * 2;
  for (let i = 1; i <= 20; i++) {
    const a = mix(inEndA, inStartA, i / 20);
    shape.lineTo(cx + Math.cos(a) * r, cy + Math.sin(a) * r);
  }
  shape.closePath();
  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: 0.032,
    bevelEnabled: true,
    bevelThickness: 0.012,
    bevelSize: 0.008,
    bevelSegments: 3,
  });
  geo.center();
  const mat = new THREE.MeshStandardMaterial({
    color: colorHex,
    emissive: new THREE.Color(colorHex),
    emissiveIntensity: 0.44,
    roughness: 0.22,
    metalness: 0.18,
  });
  const mesh = new THREE.Mesh(geo, mat);
  mesh.scale.setScalar(0.92);
  mesh.rotation.z = -0.25;
  g.add(mesh);
  return { group: g, mat };
}

export function buildMiniAngelWings(colorHex = '#ECFDFF') {
  const g = new THREE.Group();
  const wingMat = new THREE.MeshStandardMaterial({
    color: colorHex,
    emissive: new THREE.Color('#B8F3FF'),
    emissiveIntensity: 0.22,
    roughness: 0.36,
    transparent: true,
    opacity: 0.92,
  });
  const featherGeo = new THREE.SphereGeometry(1, 14, 12);
  const wings = [];
  for (const s of [-1, 1]) {
    const wg = new THREE.Group();
    wg.position.set(s * 0.62, 0.0, -0.14);
    // 3 layered plump chibi feather puffs per side
    const f1 = new THREE.Mesh(featherGeo, wingMat);
    f1.scale.set(0.22, 0.095, 0.068);
    f1.position.set(s * 0.14, 0.09, 0);
    f1.rotation.z = s * 0.48;

    const f2 = new THREE.Mesh(featherGeo, wingMat);
    f2.scale.set(0.18, 0.082, 0.062);
    f2.position.set(s * 0.11, -0.02, -0.01);
    f2.rotation.z = s * 0.22;

    const f3 = new THREE.Mesh(featherGeo, wingMat);
    f3.scale.set(0.135, 0.068, 0.056);
    f3.position.set(s * 0.07, -0.11, -0.015);
    f3.rotation.z = s * -0.06;

    wg.add(f1, f2, f3);
    g.add(wg);
    wings.push({ group: wg, s });
  }
  return { group: g, wings, mat: wingMat };
}
