/**
 * RongrongCat3D — Rebuilt 3D designer-vinyl desktop kitten inspired by KuroCat:
 * - Continuous one-piece mochi-pear LatheGeometry silhouette + soft studio velvet/plush shader
 * - Smooth spline-lathed rounded ears with seamless crown lighting (earJoin)
 * - 4 selectable designer-toy fur skins: 'calico' 三花 (default), 'ginger', 'blue' 蓝白, 'ragdoll'
 * - Almond-oval cabochon eyes with cheeky outward tilt (±0.09 rad), zero-seam discard upper eyelids,
 *   curious starlight catchlights, spinning dizzy spirals, and cross-eyed boop
 * - Cute low-shoulder arms (0.78 height) tucked neatly behind the keyboard when idle,
 *   reaching out to strike real pressed keycaps and slide the 3D wireless mouse with global cursor!
 */

import * as THREE from '../vendor/three.module.min.js';
import {
  Spring1D,
  Spring3D,
  TaperTube3D,
  approach,
  clamp,
  makeSoftShadowTexture,
  mix,
  smoothstep,
} from './pet_props.js';

const BODY_H = 1.98;
const HEAD_CY = 1.56;
const Z_SCALE = 0.82;

const BODY_PROFILE_PTS = [
  [0.0, 0.0],
  [0.46, 0.006],
  [0.60, 0.06],
  [0.74, 0.19],
  [0.80, 0.43],  // widest plush thighs
  [0.76, 0.67],  // plump belly
  [0.68, 0.91],  // mid chest
  [0.60, 1.12],  // upper chest
  [0.57, 1.32],  // soft continuous neck
  [0.65, 1.50],  // chubby cheeks widest
  [0.61, 1.69],  // eye line
  [0.52, 1.87],  // forehead
  [0.34, 1.948], // crown shoulder
  [0.0, BODY_H],
];

export const CAT_SKIN_PRESETS = {
  calico: {
    fur: '#FBF7EF',
    light: '#FFFDF8',
    point: '#FBF7EF',
    earInner: '#F6BDB4',
    paw: '#FFFBF4',
    patchA: '#EE9A47',
    patchB: '#3A302B',
    calico: 1.0,
    eyeTop: '#A86B12',
    eyeBottom: '#F7D36A',
    pupil: '#17120D',
    nose: '#F2909D',
    mouth: '#7A5A48',
    whisker: '#B9AAA0',
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    catchlight: 1.0,
    limbalAmt: 0.24,
  },
  ginger: {
    fur: '#EF9E4B',
    light: '#FFF4E0',
    point: '#B75816',
    earInner: '#F4B8AE',
    paw: '#FFF5E4',
    patchA: '#EF9E4B',
    patchB: '#EF9E4B',
    calico: 0.0,
    eyeTop: '#B96C14',
    eyeBottom: '#FFD66B',
    pupil: '#15120E',
    nose: '#EE8D98',
    mouth: '#86502D',
    whisker: '#FFF9EE',
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 0.0,
    stripes: 1.0,
    isDark: 0.0,
    innerAmt: 0.92,
    catchlight: 1.0,
    limbalAmt: 0.24,
  },
  blue: {
    fur: '#A4AFC3',
    light: '#FFFDF9',
    point: '#A4AFC3',
    earInner: '#F4B9C0',
    paw: '#FFF8F2',
    patchA: '#A4AFC3',
    patchB: '#A4AFC3',
    calico: 0.0,
    eyeTop: '#C07A1C',
    eyeBottom: '#F8CF6A',
    pupil: '#17110C',
    nose: '#F3A0AE',
    mouth: '#6E6474',
    whisker: '#FFFFFF',
    points: 0.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.92,
    catchlight: 1.0,
    limbalAmt: 0.24,
  },
  ragdoll: {
    fur: '#F7F3EA',
    light: '#FDFBF7',
    point: '#8A786A',
    earInner: '#DEC4BE',
    paw: '#FDFBF7',
    patchA: '#F7F3EA',
    patchB: '#F7F3EA',
    calico: 0.0,
    eyeTop: '#2C5594',
    eyeBottom: '#A3D2F2',
    pupil: '#101624',
    nose: '#EE8E9E',
    mouth: '#5C524C',
    whisker: '#7E6F64',
    points: 1.0,
    muzzle: 1.0,
    bib: 1.0,
    tuxedo: 1.0,
    stripes: 0.0,
    isDark: 0.0,
    innerAmt: 0.90,
    catchlight: 1.0,
    limbalAmt: 0.26,
  },
};

const ARM_ROOT_PUSH_GLSL = `
  float rootK = 1.0 - smoothstep(0.0, 0.28, along);
  float rootPush = 0.28 * rootK * rootK;
  mv.xyz += normalize(mv.xyz) * rootPush;
`;

function createFurMaterial(part, side = 0, uniforms) {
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
    #ifdef CAT_BODY
      attribute vec3 rest;
    #endif

    void main() {
      #ifdef CAT_BODY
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
      #ifdef ARM
        vec4 mv = mvPos;
        ${ARM_ROOT_PUSH_GLSL}
        mvPos = mv;
      #endif
      vNormal = normalize(normalMatrix * normal);
      vViewDir = normalize(-mvPos.xyz);
      gl_Position = projectionMatrix * mvPos;
    }
  `;

  const fragmentShader = `
    uniform vec3 uFur, uLight, uPoint, uEarInner, uPawColor, uPatchA, uPatchB;
    uniform float uCalico;
    uniform float uPoints, uMuzzle, uBib, uTuxedo, uStripes, uIsDark, uInnerAmt;
    varying vec3 vRest;
    varying vec3 vNormal;
    varying vec3 vViewDir;
    varying float vAlong;

    float blob(vec2 p, vec2 c, vec2 r) {
      return 1.0 - smoothstep(0.86, 1.0, length((p - c) / r));
    }
    float stroke(vec2 p, vec2 a, vec2 b, float w, float taper) {
      vec2 ab = b - a;
      float h = clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0);
      float r = w * mix(1.0, taper, h);
      return 1.0 - smoothstep(r * 0.78, r, length(p - a - ab * h));
    }
    float rings(float x, float n, float fill) {
      float f = fract(x * n);
      float d = abs(f - 0.5);
      return 1.0 - smoothstep(fill * 0.5 - 0.04, fill * 0.5, d);
    }

    // Organic patch: ellipsoid with a wavy, hand-painted edge
    float patch3(vec3 x, vec3 c, vec3 r, float seed) {
      vec3 d = (x - c) / r;
      float wob = 0.10 * sin(x.x * 9.0 + x.y * 6.0 + seed) + 0.07 * sin(x.z * 11.0 - x.y * 8.0 + seed * 1.7);
      return 1.0 - smoothstep(0.86, 1.0, length(d) + wob);
    }

    void main() {
      vec3 col = uFur;
      vec3 p = vRest;
      float light = 0.0, dark = 0.0, point = 0.0, inner = 0.0;
      float patchA = 0.0, patchB = 0.0;

      #ifdef CAT_BODY
        vec3 hp = vec3(p.x / 0.62, (p.y - ${HEAD_CY.toFixed(2)}) / 0.44, p.z / 0.50);
        float headZone = smoothstep(1.22, 1.42, p.y);
        float torsoZone = 1.0 - smoothstep(1.18, 1.42, p.y);

        if (hp.z > -0.10) {
          vec2 q = hp.xy;
          if (uPoints > 0.01) {
            // Ragdoll colourpoint: soft mask around the eyes (its white blaze is painted on top)
            float maskDist = length((q - vec2(0.0, 0.04)) / vec2(0.86, 0.78));
            float facePt = (1.0 - smoothstep(0.54, 1.02, maskDist)) * smoothstep(-0.55, -0.05, q.y)
                         * smoothstep(-0.08, 0.25, hp.z);
            point = max(point, facePt * headZone);
          }
          if (uMuzzle > 0.01 || uTuxedo > 0.01) {
            float m = max(
              max(blob(q, vec2(-0.18, -0.34), vec2(0.28, 0.24)), blob(q, vec2(0.18, -0.34), vec2(0.28, 0.24))),
              blob(q, vec2(0.0, -0.54), vec2(0.32, 0.24))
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
            // Rounded tummy oval + a soft chest bow up to the chin (no straight 'apron' strip)
            float tummy = 1.0 - smoothstep(0.80, 1.0, length(vec2(ang / 1.05, (p.y - 0.62) / 0.58)));
            float chest = 1.0 - smoothstep(0.80, 1.0, length(vec2(ang / 0.80, (p.y - 1.22) / 0.30)));
            float neck = (1.0 - smoothstep(0.34, 0.48, ang)) * smoothstep(0.6, 0.95, p.y) * (1.0 - smoothstep(1.3, 1.46, p.y));
            float bib = max(max(tummy, chest), neck) * (1.0 - smoothstep(1.34, 1.48, p.y));
            light = max(light, bib * max(uBib, uTuxedo));
          }
          if (uPoints > 0.5 && uTuxedo > 0.5) {
            float flank = smoothstep(0.75, 1.35, ang) * smoothstep(0.08, 0.45, p.y) * (1.0 - smoothstep(0.85, 1.25, p.y));
            point = max(point, flank * 0.62);
          }
          if (uStripes > 0.01) {
            float wave = p.y * 0.88 + 0.05 * sin(ang * 3.0);
            float reach = smoothstep(0.55, 1.05, ang);
            float band = rings(wave, 5.2, 0.34 * reach) * step(0.18, p.y) * torsoZone;
            dark = max(dark, band * uStripes * 0.65);
          }
        }
        if (uCalico > 0.01) {
          // 三花: orange over the left eye & crown, a dark cap on the right, big saddle patches
          vec3 hq = vec3(hp.x, hp.y, hp.z);
          patchA = max(patchA, patch3(hq, vec3(-0.62, 0.42, 0.55), vec3(0.55, 0.62, 0.75), 0.0) * headZone);
          patchB = max(patchB, patch3(hq, vec3(0.62, 0.78, 0.25), vec3(0.50, 0.42, 0.95), 2.0) * headZone);
          patchB = max(patchB, patch3(hq, vec3(-0.15, 0.95, -0.35), vec3(0.42, 0.30, 0.55), 4.0) * headZone);
          patchA = max(patchA, patch3(p, vec3(0.42, 0.78, -0.30), vec3(0.42, 0.42, 0.48), 1.0) * torsoZone);
          patchB = max(patchB, patch3(p, vec3(-0.40, 0.92, -0.38), vec3(0.36, 0.30, 0.40), 3.0) * torsoZone);
          patchA = max(patchA, patch3(p, vec3(-0.50, 0.36, -0.10), vec3(0.26, 0.22, 0.30), 5.0) * torsoZone);
          patchB = max(patchB, patch3(p, vec3(0.52, 0.30, 0.05), vec3(0.18, 0.15, 0.22), 6.0) * torsoZone);
          // front-visible flank spots so the pattern reads from the desk camera too
          patchA = max(patchA, patch3(p, vec3(0.62, 0.62, 0.22), vec3(0.24, 0.30, 0.26), 7.0) * torsoZone);
          patchB = max(patchB, patch3(p, vec3(-0.62, 0.30, 0.24), vec3(0.17, 0.15, 0.2), 8.0) * torsoZone);
          patchA *= uCalico;
          patchB *= uCalico;
        }
      #endif

      #ifdef EAR
        float earAbsY = abs(p.y);
        point = smoothstep(0.02, 0.16, earAbsY) * uPoints;
        float rMax = mix(0.24, 0.0, clamp((earAbsY + 0.05) / 0.35, 0.0, 1.0));
        #ifdef LEFT
          patchA = uCalico;
        #endif
        #ifdef RIGHT
          patchB = uCalico;
        #endif
        inner = (1.0 - smoothstep(0.46, 0.58, abs(p.x) / max(rMax, 0.001)))
              * smoothstep(0.03, 0.08, p.y)
              * (1.0 - smoothstep(0.21, 0.25, p.y))
              * smoothstep(-0.02, 0.04, p.z);
      #endif

      #ifdef TAIL
        point = smoothstep(0.0, 0.36, vAlong) * uPoints;
        patchA = smoothstep(0.08, 0.18, vAlong) * (1.0 - smoothstep(0.52, 0.6, vAlong)) * uCalico;
        patchB = smoothstep(0.6, 0.68, vAlong) * (1.0 - smoothstep(0.86, 0.92, vAlong)) * uCalico;
        dark = max(dark, rings(vAlong, 5.0, 0.38) * step(0.16, vAlong) * uStripes * 0.65);
        light = max(light, smoothstep(0.84, 0.94, vAlong) * uStripes * 0.5);
      #endif

      #ifdef ARM
        if (uPoints > 0.5 && uTuxedo < 0.5) {
          point = smoothstep(0.22, 0.78, vAlong);
        } else if (uPoints > 0.5 && uTuxedo > 0.5) {
          light = smoothstep(0.18, 0.52, vAlong);
        } else {
          light = smoothstep(0.56, 0.78, vAlong) * uMuzzle;
          dark = rings(vAlong, 3.0, 0.32) * step(0.25, vAlong) * (1.0 - light) * uStripes * 0.55;
        }
      #endif

      #ifdef PAW
        col = uPawColor;
      #else
        col = mix(col, uPoint, point);
        col = mix(col, uPoint, dark * 0.75);
        col = mix(col, uPatchA, patchA);
        col = mix(col, uPatchB, patchB * (1.0 - patchA));
        col = mix(col, uLight, light);
        col = mix(col, uEarInner, inner * uInnerAmt);
      #endif

      // Designer-vinyl / soft matte-velvet 3D studio lighting
      vec3 n = normalize(vNormal);
      vec3 v = normalize(vViewDir);
      float ndv = clamp(dot(n, v), 0.0, 1.0);
      float keyLit = dot(n, vec3(-0.2785, 0.7361, 0.6167));
      float fillLit = dot(n, vec3(0.7510, 0.3108, 0.5827));

      #ifdef CAT_BODY
        float earJoin = smoothstep(1.66, 1.94, p.y);
        keyLit = mix(keyLit, max(keyLit, 0.56), earJoin * 0.55);
        float baseAO = mix(0.84, 1.0, smoothstep(0.0, 0.24, p.y));
      #else
        float baseAO = 1.0;
      #endif
      #ifdef EAR
        keyLit = mix(keyLit, 0.56, 0.48);
      #endif

      if (uIsDark > 0.5) {
        float velvetKey = pow(max(0.0, keyLit), 1.65);
        float velvetFill = max(0.0, fillLit) * 0.16;
        vec3 sheen = vec3(0.020, 0.021, 0.027) * (velvetKey + velvetFill);
        vec3 rimGlow = vec3(0.040, 0.046, 0.068) * pow(1.0 - ndv, 2.4);
        #if defined(PAW) || defined(ARM)
          sheen *= 1.65;
          rimGlow *= 1.55;
        #endif
        col += sheen + rimGlow;
        col *= baseAO;
      } else {
        float wrap = keyLit * 0.5 + 0.5;
        float shadeMul = mix(0.84, 1.08, smoothstep(0.12, 0.92, wrap));
        col *= shadeMul * baseAO;
        col += vec3(0.036, 0.032, 0.028) * max(0.0, keyLit) * 0.45;
        col *= 1.0 - 0.14 * pow(1.0 - ndv, 2.2);
      }

      gl_FragColor = vec4(col, 1.0);
      #include <colorspace_fragment>
    }
  `;

  return new THREE.ShaderMaterial({
    uniforms,
    vertexShader,
    fragmentShader,
    defines,
  });
}

function createEyeShaderMaterial(side, u) {
  return new THREE.ShaderMaterial({
    uniforms: {
      uSide: { value: side },
      uScale: { value: new THREE.Vector2(0.156 / 0.175, 0.136 / 0.160) },
      uTilt: { value: side * -0.09 },
      uEyeTop: u.uEyeTop,
      uEyeBottom: u.uEyeBottom,
      uPupilCol: u.uPupilCol,
      uLashCol: u.uLashCol,
      uLook: u.uLook,
      uPupilRad: u.uPupilRad,
      uCross: u.uAngry,
      uSleepy: u.uSleepy,
      uCurious: u.uCurious,
      uDizzy: u.uDizzy,
      uDizzyPhase: u.uDizzyPhase,
      uCrossEye: u.uCrossEye,
      uShineAmt: u.uCatchlight,
      uLimbalAmt: u.uLimbalAmt,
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
      uniform vec3 uEyeTop, uEyeBottom, uPupilCol, uLashCol;
      uniform vec2 uLook, uPupilRad;
      uniform float uCross, uSleepy, uCurious, uDizzy, uDizzyPhase, uCrossEye, uShineAmt, uLimbalAmt;
      varying vec2 vEye;

      void main() {
        float ct = cos(uTilt), st = sin(uTilt);
        vec2 rotEye = vec2(vEye.x * ct - vEye.y * st, vEye.x * st + vEye.y * ct);
        vec2 p = rotEye / max(uScale, vec2(0.05));

        float r = length(p);
        float aa = max(fwidth(r), 0.018);
        float outerMask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, r);
        if (outerMask < 0.004) discard;

        // Zero-seam upper eyelid clip revealing real 3D shaded fur underneath!
        float lidAlpha = 1.0;
        float lashMask = 0.0;
        float lidShadow = 0.0;
        if (uCross > 0.01 || uSleepy > 0.01) {
          float crossY = uCross > 0.01 ? (mix(1.18, 0.20, uCross) + uSide * p.x * 0.36 * uCross) : 2.0;
          float restY = uSleepy > 0.01 ? mix(1.06, -0.05, uSleepy) : 2.0;
          float lidY = min(crossY, restY);
          float lidAmt = max(uCross, uSleepy);
          float lashH = 0.105 * smoothstep(0.05, 0.32, lidAmt);
          float lidDist = p.y - lidY;
          if (lidDist > lashH + aa) discard;
          lidAlpha = 1.0 - smoothstep(lashH - aa, lashH + aa, lidDist);
          lashMask = smoothstep(-aa, aa, lidDist);
          lidShadow = smoothstep(-0.24, 0.0, lidDist) * 0.22 * lidAmt;
        }

        // Luminous glass-cabochon iris gradient
        float ty = clamp(0.5 - p.y * 0.5, 0.0, 1.0);
        vec3 col = mix(uEyeTop, uEyeBottom, ty);
        col *= mix(1.0, 0.88, smoothstep(0.26, 0.94, p.y));
        float crescent = smoothstep(0.08, 0.85, -p.y) * (1.0 - smoothstep(0.68, 0.94, r));
        col = mix(col, min(col * 1.18 + vec3(0.04), vec3(1.0)), crescent * 0.36);

        float limbal = smoothstep(0.84, 0.98, r);
        col = mix(col, col * 0.50 + vec3(0.01), limbal * uLimbalAmt);

        // Gaze offset + optional cross-eyed boop
        vec2 gaze = uLook * vec2(0.22, 0.18);
        gaze.x -= uSide * uCrossEye * 0.34;
        vec2 rad = mix(uPupilRad, vec2(0.52, 0.72), uCurious * 0.7);
        vec2 pd = (p - gaze) / max(rad, vec2(0.05));
        float pr = length(pd);
        float paa = max(fwidth(pr), 0.032);
        float pupilMask = (1.0 - smoothstep(1.0 - paa, 1.0 + paa, pr)) * (1.0 - smoothstep(0.90, 0.96, r));
        col = mix(col, uPupilCol, pupilMask);

        col *= (1.0 - lidShadow);

        // Specular catchlights + curious extra sparkle
        float sAmt = clamp(uShineAmt + uCurious * 0.75, 0.0, 1.35);
        if (sAmt > 0.02) {
          vec2 d1 = p - (gaze * 0.42 + vec2(-0.28, 0.32));
          float r1 = 0.205 * sAmt;
          float h1 = 1.0 - smoothstep(r1 - 0.026, r1 + 0.020, length(d1));

          vec2 d2 = p - (gaze * 0.34 + vec2(0.29, -0.30));
          float r2 = 0.10 * sAmt;
          float h2 = 1.0 - smoothstep(r2 - 0.022, r2 + 0.018, length(d2));

          float h3 = 0.0;
          if (uCurious > 0.15) {
            vec2 d3 = p - (gaze * 0.30 + vec2(-0.36, -0.17));
            float r3 = 0.085 * uCurious;
            h3 = 1.0 - smoothstep(r3 - 0.020, r3 + 0.016, length(d3));
          }
          float hi = clamp(max(h1, max(h2, h3)), 0.0, 1.0) * (1.0 - smoothstep(0.90, 0.97, r));
          col = mix(col, vec3(1.0), hi * min(1.0, sAmt * 1.15));
        }

        // Hypnotic spinning Archimedean spiral eyes when shaken dizzy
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
          vec3 dizzyBg = min(mix(uEyeTop, uEyeBottom, ty) * 1.08 + vec3(0.03), vec3(1.0));
          vec3 dizzyCol = mix(dizzyBg, uPupilCol, spiralMask);
          col = mix(col, dizzyCol, uDizzy);
        }

        col = mix(col, uLashCol, lashMask);
        float alpha = outerMask * lidAlpha;
        if (alpha < 0.008) discard;
        gl_FragColor = vec4(col, alpha);
        #include <colorspace_fragment>
      }
    `,
  });
}

export class RongrongCat3D {
  constructor() {
    this.id = 'rongrong';
    this.root = new THREE.Group();
    this.catRoot = new THREE.Group();
    this.catRoot.scale.setScalar(0.92);
    this.root.add(this.catRoot);

    this.hitMeshes = [];
    this.zoneMap = new Map();

    const p0 = CAT_SKIN_PRESETS.calico;
    this.uniforms = {
      uFur: { value: new THREE.Color(p0.fur) },
      uLight: { value: new THREE.Color(p0.light) },
      uPoint: { value: new THREE.Color(p0.point) },
      uEarInner: { value: new THREE.Color(p0.earInner) },
      uPawColor: { value: new THREE.Color(p0.paw) },
      uPatchA: { value: new THREE.Color(p0.patchA) },
      uPatchB: { value: new THREE.Color(p0.patchB) },
      uCalico: { value: p0.calico },
      uPoints: { value: p0.points },
      uMuzzle: { value: p0.muzzle },
      uBib: { value: p0.bib },
      uTuxedo: { value: p0.tuxedo },
      uStripes: { value: p0.stripes },
      uIsDark: { value: p0.isDark },
      uInnerAmt: { value: p0.innerAmt },
      uEyeTop: { value: new THREE.Color(p0.eyeTop) },
      uEyeBottom: { value: new THREE.Color(p0.eyeBottom) },
      uPupilCol: { value: new THREE.Color(p0.pupil) },
      uLashCol: { value: new THREE.Color('#221B17') },
      uLook: { value: new THREE.Vector2(0, 0) },
      uPupilRad: { value: new THREE.Vector2(0.43, 0.67) },
      uAngry: { value: 0 },
      uSleepy: { value: 0 },
      uCurious: { value: 0 },
      uDizzy: { value: 0 },
      uDizzyPhase: { value: 0 },
      uCrossEye: { value: 0 },
      uCatchlight: { value: p0.catchlight },
      uLimbalAmt: { value: p0.limbalAmt },
    };

    // Contact shadow
    this.shadow = new THREE.Mesh(
      new THREE.PlaneGeometry(2.05, 1.65),
      new THREE.MeshBasicMaterial({ map: makeSoftShadowTexture(), transparent: true, depthWrite: false, opacity: 0.72 }),
    );
    this.shadow.rotation.x = -Math.PI / 2;
    this.shadow.position.set(0, 0.004, 0.02);
    this.catRoot.add(this.shadow);

    // 1) Continuous one-piece mochi-pear body LatheGeometry
    const curve = new THREE.CatmullRomCurve3(
      BODY_PROFILE_PTS.map(([r, y]) => new THREE.Vector3(r, y, 0)),
      false,
      'centripetal',
    );
    this.outlinePts = curve.getSpacedPoints(180);
    const profile = curve.getSpacedPoints(48).map((q) => new THREE.Vector2(Math.max(0, q.x), q.y));
    profile[0].x = 0;
    profile[profile.length - 1].x = 0;

    this.bodyGeo = new THREE.LatheGeometry(profile, 56);
    const bPos = this.bodyGeo.attributes.position;
    for (let i = 0; i < bPos.count; i++) {
      bPos.setZ(i, bPos.getZ(i) * Z_SCALE);
    }
    this.bodyGeo.computeVertexNormals();
    this.bodyRest = new Float32Array(bPos.array);
    this.bodyGeo.setAttribute('rest', new THREE.BufferAttribute(this.bodyRest, 3));

    this.bodyMesh = new THREE.Mesh(this.bodyGeo, createFurMaterial('CAT_BODY', 0, this.uniforms));
    this.catRoot.add(this.bodyMesh);
    this._regHit(this.bodyMesh, 'body');

    // 2) Tucked rounded hind feet
    const pawMat = createFurMaterial('PAW', 0, this.uniforms);
    const hindGeo = new THREE.SphereGeometry(1, 20, 14);
    this.hindPaws = [];
    for (const s of [-1, 1]) {
      const hp = new THREE.Mesh(hindGeo, pawMat);
      hp.scale.set(0.185, 0.105, 0.17);
      const bx = s * 0.54;
      const by = 0.065;
      const bz = 0.34;
      hp.position.set(bx, by, bz);
      hp.rotation.y = s * 0.24;
      this.catRoot.add(hp);
      this.hindPaws.push({ mesh: hp, bx, by, bz });
      this._regHit(hp, 'body');
    }

    // 3) Snug collar + delicate miniature AI Passport round medal tag
    this.collarGroup = new THREE.Group();
    this.collarY = 1.25;
    this.collarR = this._radiusAtY(this.collarY);
    const collarMat = new THREE.MeshStandardMaterial({ color: '#D9483B', roughness: 0.45 });
    const collarBand = new TaperTube3D(32, 8, collarMat, 3);
    collarBand.update(
      (t, out) => {
        const a = mix(-1.35, 1.35, t);
        out.set(
          Math.sin(a) * (this.collarR + 0.025),
          0.010 * (1 - Math.cos(a)),
          Math.cos(a) * (this.collarR + 0.025) * Z_SCALE,
        );
      },
      (t) => 0.020 * (0.35 + 0.65 * smoothstep(0, 0.22, Math.min(t, 1 - t))),
    );
    this.collarGroup.add(collarBand.mesh);

    this.pendantPivot = new THREE.Group();
    this.pendantPivot.position.set(0, -0.010, (this.collarR + 0.046) * Z_SCALE);
    const medalBody = new THREE.Mesh(
      new THREE.CylinderGeometry(0.068, 0.068, 0.022, 22),
      new THREE.MeshStandardMaterial({ color: '#E8B848', roughness: 0.28, metalness: 0.65 }),
    );
    medalBody.rotation.x = Math.PI / 2;
    medalBody.position.y = -0.075;
    this.pendantLedMat = new THREE.MeshBasicMaterial({ color: '#34D399' });
    const medalLed = new THREE.Mesh(new THREE.CircleGeometry(0.042, 18), this.pendantLedMat);
    medalLed.position.set(0, -0.075, 0.013);
    const pRing = new THREE.Mesh(
      new THREE.TorusGeometry(0.018, 0.005, 8, 16),
      new THREE.MeshStandardMaterial({ color: '#242934', roughness: 0.4 }),
    );
    pRing.position.y = -0.002;
    this.pendantPivot.add(medalBody, medalLed, pRing);
    this.collarGroup.add(this.pendantPivot);
    this.collarGroup.position.y = this.collarY;
    this.catRoot.add(this.collarGroup);

    // 4) Head Mount
    this.headMount = new THREE.Group();
    this.headMount.position.set(0, HEAD_CY, 0);
    this.catRoot.add(this.headMount);

    const invMat = new THREE.MeshBasicMaterial({ visible: false });
    const headHit = new THREE.Mesh(new THREE.SphereGeometry(0.56, 12, 10), invMat);
    headHit.position.set(0, 0.16, 0.06);
    this.headMount.add(headHit);
    this._regHit(headHit, 'head');

    const chinHit = new THREE.Mesh(new THREE.SphereGeometry(0.28, 10, 8), invMat);
    chinHit.position.set(0, -0.22, 0.32);
    this.headMount.add(chinHit);
    this._regHit(chinHit, 'chin');

    // 5) Smooth spline-lathed rounded KuroCat ears
    this.ears = [];
    const earGeo = this._buildEarGeo();
    for (const s of [-1, 1]) {
      const g = new THREE.Group();
      g.position.set(s * 0.295, 0.255, -0.015);
      g.rotation.set(-0.06, 0, -s * 0.06);
      const earMesh = new THREE.Mesh(earGeo, createFurMaterial('EAR', s, this.uniforms));
      earMesh.scale.set(1, 1, 0.56);
      g.add(earMesh);
      this.headMount.add(g);
      this.ears.push({ group: g, s });
      this._regHit(earMesh, 'head');
    }

    // 6) Almond-oval GLSL cabochon eyes + closed sleep arcs + happy upturned arcs + soft blush
    this.eyes = [];
    this.lidArcMat = new THREE.MeshBasicMaterial({ color: '#2C221E' });
    const blushMat = new THREE.MeshBasicMaterial({ map: this._makeBlushTex(), transparent: true, depthWrite: false, opacity: 0.55 });

    for (const s of [-1, 1]) {
      const lx = s * 0.232;
      const ly = 0.105;
      const eyeGeo = this._makeCurvedPatchGeo(lx, ly, 0.175, 0.160, 0.024, 20);
      const eyeMat = createEyeShaderMaterial(s, this.uniforms);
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

      const blushGeo = this._makeCurvedPatchGeo(lx + s * 0.06, ly - 0.15, 0.095, 0.052, 0.016, 8);
      const blush = new THREE.Mesh(blushGeo, blushMat);
      blush.renderOrder = 9;

      this.headMount.add(blush, eyeMesh, happyArc.mesh, closedArc.mesh);
      this.eyes.push({ s, mesh: eyeMesh, happyArc: happyArc.mesh, closedArc: closedArc.mesh, blush });
    }

    // 7) Delicate dainty nose, thin sculpted 'w' mouth, open talk mouth & fine whiskers
    const ny = -0.042;
    const noseGeo = new THREE.SphereGeometry(0.028, 14, 10);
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
        const x = u * 0.072;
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

    // Dainty short cheek whiskers
    this.whiskerMat = new THREE.MeshBasicMaterial({ color: p0.whisker, transparent: true, opacity: 0.62 });
    this.whiskerGroup = new THREE.Group();
    for (const s of [-1, 1]) {
      for (const [y0, y1, len] of [[0.0, 0.025, 0.19], [-0.045, -0.050, 0.22], [-0.088, -0.125, 0.18]]) {
        const wt = new TaperTube3D(8, 4, this.whiskerMat, 11);
        wt.update(
          (t, out) => {
            const x = s * (0.28 + t * len);
            const y = mix(y0, y1, t) - 0.04;
            out.set(x, y, this._surfaceZ(s * 0.27, y) + 0.018 * (1 - t));
          },
          (t) => 0.0045 * (1 - t * 0.45),
        );
        this.whiskerGroup.add(wt.mesh);
      }
    }
    this.headMount.add(this.whiskerGroup);

    // 8) Cozy mid-lower flank arms (0.78 height — tucked neatly onto belly when idle, reaching out for keys & mouse!)
    this.arms = [];
    this.paws = [];
    this.pawSprings = [
      new Spring3D(-0.24, 0.16, 0.56, 6.8, 0.64),
      new Spring3D(0.24, 0.16, 0.56, 6.8, 0.64),
    ];
    this.pawPressAmt = [0, 0];
    this.pawTuck = [1, 1];
    for (const s of [-1, 1]) {
      const armTube = new TaperTube3D(16, 10, createFurMaterial('ARM', s, this.uniforms), 18);
      const pawBall = new THREE.Mesh(new THREE.SphereGeometry(1, 16, 12), pawMat);
      pawBall.scale.set(0.118, 0.078, 0.112);
      pawBall.renderOrder = 20;
      this.catRoot.add(armTube.mesh, pawBall);
      this.arms.push(armTube);
      this.paws.push(pawBall);
      this._regHit(armTube.mesh, 'body');
      this._regHit(pawBall, 'body');
    }

    // 9) Graceful tapered tail
    this.tailTube = new TaperTube3D(22, 10, createFurMaterial('TAIL', 0, this.uniforms), 2);
    this.catRoot.add(this.tailTube.mesh);
    this._regHit(this.tailTube.mesh, 'tail');

    this.leanSpring = new Spring1D(0, 3.6, 0.68);
    this.tiltSpring = new Spring1D(0, 3.2, 0.65);
    this.nodSpring = new Spring1D(0, 4.8, 0.56);
    this.squashSpring = new Spring1D(0, 4.4, 0.52);
    this.earPerk = 0;
    this.earTwitch = 0;
    this.tailPhase = 0;
    this.pendantSwing = new Spring1D(0, 3.8, 0.35);
    this.accessoryMount = this.headMount;
    this._skinId = 'calico';
  }

  setSkin(skinId) {
    const p = CAT_SKIN_PRESETS[skinId] || CAT_SKIN_PRESETS.calico;
    this._skinId = CAT_SKIN_PRESETS[skinId] ? skinId : 'calico';
    this.uniforms.uFur.value.set(p.fur);
    this.uniforms.uLight.value.set(p.light);
    this.uniforms.uPoint.value.set(p.point);
    this.uniforms.uEarInner.value.set(p.earInner);
    this.uniforms.uPawColor.value.set(p.paw);
    this.uniforms.uPatchA.value.set(p.patchA);
    this.uniforms.uPatchB.value.set(p.patchB);
    this.uniforms.uCalico.value = p.calico;
    this.uniforms.uPoints.value = p.points;
    this.uniforms.uMuzzle.value = p.muzzle;
    this.uniforms.uBib.value = p.bib;
    this.uniforms.uTuxedo.value = p.tuxedo;
    this.uniforms.uStripes.value = p.stripes;
    this.uniforms.uIsDark.value = p.isDark;
    this.uniforms.uInnerAmt.value = p.innerAmt;
    this.uniforms.uEyeTop.value.set(p.eyeTop);
    this.uniforms.uEyeBottom.value.set(p.eyeBottom);
    this.uniforms.uPupilCol.value.set(p.pupil);
    this.uniforms.uCatchlight.value = p.catchlight;
    this.uniforms.uLimbalAmt.value = p.limbalAmt;
    this.noseMat.color.set(p.nose);
    this.mouthMat.color.set(p.mouth);
    this.whiskerMat.color.set(p.whisker);
    this.lidArcMat.color.set(p.isDark > 0.5 ? p.eyeTop : '#2C221E');
    this.uniforms.uLashCol.value.set(p.isDark > 0.5 ? '#101216' : '#221B17');
  }

  _regHit(mesh, zone) {
    this.hitMeshes.push(mesh);
    this.zoneMap.set(mesh.uuid, zone);
  }

  _radiusAtY(y) {
    const pts = this.outlinePts;
    for (let i = 1; i < pts.length; i++) {
      if (pts[i].y >= y) {
        const a = pts[i - 1];
        const b = pts[i];
        const t = (y - a.y) / Math.max(1e-5, b.y - a.y);
        return mix(a.x, b.x, t);
      }
    }
    return 0;
  }

  _surfaceZ(x, headLocalY) {
    const r = this._radiusAtY(clamp(HEAD_CY + headLocalY, 0.05, BODY_H - 0.02));
    const inside = Math.max(0.01, r * r - x * x);
    return Math.sqrt(inside) * Z_SCALE;
  }

  _makeCurvedPatchGeo(cx, cy, rx, ry, lift, segs = 18) {
    const geo = new THREE.PlaneGeometry(rx * 2, ry * 2, segs, segs);
    const pos = geo.attributes.position;
    for (let i = 0; i < pos.count; i++) {
      const lx = pos.getX(i);
      const ly = pos.getY(i);
      const x = cx + lx;
      const y = cy + ly;
      pos.setXYZ(i, x, y, this._surfaceZ(x, y) + lift);
    }
    geo.computeVertexNormals();
    return geo;
  }

  _buildEarGeo() {
    // KuroCat compact rounded cat ear LatheGeometry
    const earPts = [
      [0.23, -0.05],
      [0.21, 0.03],
      [0.18, 0.12],
      [0.135, 0.21],
      [0.082, 0.28],
      [0.036, 0.322],
      [0.012, 0.336],
      [0.0, 0.340],
    ];
    const spline = new THREE.SplineCurve([
      new THREE.Vector2(0, earPts[0][1]),
      ...earPts.map(([r, y]) => new THREE.Vector2(r, y)),
    ]);
    return new THREE.LatheGeometry(spline.getSpacedPoints(20), 26);
  }

  _makeBlushTex() {
    const c = document.createElement('canvas');
    c.width = 64;
    c.height = 64;
    const ctx = c.getContext('2d');
    const g = ctx.createRadialGradient(32, 32, 2, 32, 32, 30);
    g.addColorStop(0, 'rgba(244, 146, 166, 0.78)');
    g.addColorStop(0.55, 'rgba(244, 146, 166, 0.28)');
    g.addColorStop(1, 'rgba(244, 146, 166, 0)');
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, 64, 64);
    const tex = new THREE.CanvasTexture(c);
    tex.colorSpace = THREE.SRGBColorSpace;
    return tex;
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
    out.set(-0.55, HEAD_CY + 0.55, 0.2);
    this.catRoot.localToWorld(out);
    return out;
  }

  getMouthWorld(out = new THREE.Vector3()) {
    out.set(0, -0.09, 0.52);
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
      lbtn,
      rbtn,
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

    const targetLean = (listenBlend * 0.12) + (typingBlend * 0.06) + (mousing ? -0.15 : 0) + clamp(-dragVx * 0.04, -0.32, 0.32);
    const targetTilt = (listenBlend * -0.08) + (curious * 0.14) + (mousing ? 0.05 : 0) + (musicBeat * 0.06) + clamp(-dragVx * 0.03, -0.28, 0.28)
      + (dizzy * Math.sin(now * 8.5) * 0.12);
    const targetSquash = (mode === 'sleep' ? 0.10 : 0) + (boop * 0.10) + (puff * -0.05) + (breath * 0.015);

    const lean = clamp(this.leanSpring.step(targetLean, dt), -0.32, 0.32);
    const tilt = clamp(this.tiltSpring.step(targetTilt, dt), -0.36, 0.36);
    const nod = clamp(this.nodSpring.step(listenBlend * level * 0.05 + musicBeat * 0.025, dt), -0.25, 0.25);
    const squash = clamp(this.squashSpring.step(targetSquash, dt), -0.18, 0.22);

    // Deform body along spine while keeping face front Z crisp
    const pos = this.bodyGeo.attributes.position;
    const rest = this.bodyRest;
    const xWiden = 1 + squash * 0.40 + puff * 0.08 + breath * 0.012;
    const zWiden = 1 + squash * 0.28 + breath * 0.012;
    for (let i = 0; i < pos.count; i++) {
      const rx = rest[i * 3];
      const ry = rest[i * 3 + 1];
      const rz = rest[i * 3 + 2];
      const u = clamp(ry / BODY_H, 0, 1);
      const sw = u * u * (3 - 2 * u);
      const band = smoothstep(0.05, 0.55, u) * (1 - 0.35 * smoothstep(0.7, 1.0, u));
      const xScale = mix(1.0, xWiden, band);
      const faceFrontMask = (ry > 1.15 && rz > 0) ? 0.0 : 1.0;
      const zScale = mix(1.0, zWiden, band * faceFrontMask);
      const x = rx * xScale + lean * sw * 0.44;
      const y = ry * (1 - squash * 0.24 * smoothstep(0.15, 0.95, u)) - Math.abs(nod) * 0.07 * smoothstep(0.5, 1.0, u);
      const z = rz * zScale + typingBlend * 0.07 * sw;
      pos.setXYZ(i, x, y, z);
    }
    pos.needsUpdate = true;

    this.headMount.position.set(
      lean * 0.42,
      HEAD_CY * (1 - squash * 0.16) + nod * 0.10,
      typingBlend * 0.06,
    );
    this.headMount.rotation.set(
      typingBlend * 0.08 - listenBlend * 0.03 + nod * 0.40,
      lookX * 0.14,
      tilt,
    );

    // Ears
    const targetPerk = clamp(listenBlend * (0.35 + 0.65 * level) + curious * 0.50 - (hwMode === 'low_battery' ? 0.38 : 0), -0.45, 0.95);
    this.earPerk = approach(this.earPerk, targetPerk, 10, dt);
    if (Math.random() < dt * 0.35 && mode !== 'sleep') this.earTwitch = 1.0;
    this.earTwitch = approach(this.earTwitch, 0, 12, dt);

    for (const ear of this.ears) {
      const airplane = angry * 0.55 + (mode === 'sleep' ? 0.32 : 0);
      const tw = ear.s < 0 ? this.earTwitch * 0.20 : 0;
      ear.group.rotation.z = -ear.s * (0.06 + airplane - this.earPerk * 0.05 + tw);
      ear.group.rotation.x = -0.06 - this.earPerk * 0.08 + airplane * 0.20;
    }

    // Eyes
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
      eye.blush.material.opacity = this.uniforms.uIsDark.value > 0.5
        ? clamp(happy * 0.35, 0, 0.4)
        : clamp(0.32 + happy * 0.45 + listenBlend * 0.18, 0.18, 0.85);
    }

    // Mouth
    const mouthOpen = clamp(Math.max(level * 1.15 * listenBlend, state.mouthExtra || 0), 0, 1);
    if (mouthOpen > 0.10 && privacy < 0.5) {
      this.openMouthGroup.visible = true;
      const wide = Math.max(0, (state.mouthExtra || 0) - 0.5); // big yawn / chomp opens rounder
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

    // Collar + pendant
    this.collarGroup.position.set(lean * 0.25, this.collarY * (1 - squash * 0.2), typingBlend * 0.05);
    this.collarGroup.rotation.z = tilt * 0.35;
    this.pendantPivot.rotation.z = this.pendantSwing.step(clamp(-dragVx * 0.06 + musicBeat * 0.14, -0.55, 0.55), dt);
    if (hwMode === 'low_battery') this.pendantLedMat.color.set('#FF5C5C');
    else if (hwMode === 'media') this.pendantLedMat.color.set('#38BDF8');
    else if (hwMode === 'pomodoro') this.pendantLedMat.color.set('#FF6B35');
    else if (listenBlend > 0.2) this.pendantLedMat.color.set('#4EDCA0');
    else if (hwMode === 'offline') this.pendantLedMat.color.set('#64748B');
    else this.pendantLedMat.color.set('#34D399');

    // ---- Cozy KuroCat Arms & Paws: tucked cleanly in front of tummy when idle, reaching out for keys & mouse! ----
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
        sp.target.set(s * 0.22, HEAD_CY + 0.08, 0.56);
      } else if (byeWave > 0.1 && i === 1) {
        sp.target.set(0.68, HEAD_CY + 0.10 + Math.sin(now * 12) * 0.12, 0.38);
      } else if (dragging) {
        sp.target.set(s * 0.32 + Math.sin(now * 10 + i) * 0.04, 0.52, 0.58);
      } else if (useMouse) {
        this.catRoot.worldToLocal(tmpTarget.copy(mouseTopWorld));
        const clickDrop = (lbtn || rbtn) ? -0.025 : 0.0;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.03 + clickDrop, tmpTarget.z);
      } else if (useKey && pawTargets && pawTargets[i]) {
        this.catRoot.worldToLocal(tmpTarget.copy(pawTargets[i]));
        const hop = Math.sin(this.pawPressAmt[i] * Math.PI) * 0.16;
        sp.target.set(tmpTarget.x, tmpTarget.y + 0.03 + hop, tmpTarget.z);
      } else if (listenBlend > 0.35 && i === 1 && micHoldWorld) {
        this.catRoot.worldToLocal(tmpTarget.copy(micHoldWorld));
        sp.target.copy(tmpTarget);
      } else {
        // Neatly tucked onto front tummy right behind the keyboard!
        sp.target.set(s * 0.24, 0.16 - (isSleep ? 0.04 : 0) + breath * 0.008, 0.56);
      }

      const pawLocal = sp.step(dt);
      const shoulder = new THREE.Vector3(s * 0.48 + lean * 0.24, 0.72 - squash * 0.08, 0.26);
      const flare = 1 - tuck * 0.85;
      const c1 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.38).add(
        useMouse
          ? new THREE.Vector3(-0.08, -0.10, 0.20)
          : new THREE.Vector3(s * 0.11 * flare, -0.04 + (1 - tuck) * 0.08, mix(0.16, 0.04, tuck)),
      );
      const c2 = new THREE.Vector3().lerpVectors(shoulder, pawLocal, 0.72).add(
        useMouse
          ? new THREE.Vector3(-0.04, 0.08, 0.08)
          : new THREE.Vector3(s * 0.04 * flare, (1 - tuck) * 0.12, mix(0.10, 0.02, tuck)),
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
        (u) => mix(0.132, 0.098, smoothstep(0.0, 0.88, u)) * mix(1.0, 0.76, tuck * (1 - u * 0.4)),
      );
      this.paws[i].position.set(pawLocal.x, pawLocal.y - 0.008, pawLocal.z + 0.012);
      this.paws[i].scale.set(0.136 * mix(1.0, 0.92, tuck), 0.084 * mix(1.0, 0.92, tuck), 0.128 * mix(1.0, 0.92, tuck));
      this.paws[i].rotation.y = Math.atan2(pawLocal.x - c2.x, Math.max(0.1, pawLocal.z - c2.z)) * 0.42;
    }

    // Tail
    const tailFreq = 2.6 + (listenBlend * level * 3.2) + (happy * 3.2) + (hwMode === 'media' ? 2.6 : 0);
    this.tailPhase += dt * tailFreq;
    const sway = Math.sin(this.tailPhase) * (0.22 + happy * 0.22 + level * 0.16 + (hwMode === 'media' ? 0.14 : 0));
    const curl = Math.cos(this.tailPhase * 0.65) * 0.14;
    const t0 = new THREE.Vector3(0.42, 0.22, -0.34);
    const t1 = new THREE.Vector3(0.82 + sway * 0.18, 0.26, -0.34);
    const t2 = new THREE.Vector3(0.96 + sway * 0.40, 0.70 + curl * 0.18, -0.24);
    const t3 = new THREE.Vector3(0.80 + sway * 0.64, 1.04 + Math.abs(sway) * 0.10, -0.10 + curl * 0.22);

    this.tailTube.update(
      (t, out) => {
        const u = 1 - t;
        out.set(
          u * u * u * t0.x + 3 * u * u * t * t1.x + 3 * u * t * t * t2.x + t * t * t * t3.x,
          u * u * u * t0.y + 3 * u * u * t * t1.y + 3 * u * t * t * t2.y + t * t * t * t3.y,
          u * u * u * t0.z + 3 * u * u * t * t1.z + 3 * u * t * t * t2.z + t * t * t * t3.z,
        );
      },
      (t) => mix(0.135, 0.088, t),
    );
  }
}
