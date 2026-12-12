/**
 * pet_app.js — 3D Desktop Pet Stage, Physics & Interactive State Machine.
 * Runs inside Windows transparent WebView2 overlay (and standalone ?demo= mode for visual inspection).
 */

import * as THREE from '../vendor/three.module.min.js';
import { PetAudio } from './pet_audio.js';
import {
  Accessories3D,
  Desk3D,
  ParticlePool3D,
  StudioMic3D,
  Treat3D,
  approach,
  clamp,
  keyLegend,
  mix,
} from './pet_props.js';
import { RongrongCat3D } from './char_cat.js';
import { ShibaDog3D } from './char_shiba.js';
import { LopRabbit3D } from './char_rabbit.js';
import { AuroraPenguin3D } from './char_penguin.js';
import { XiaozhiBot3D } from './char_xiaozhi.js';

import { CHARACTER_META, CHARACTER_ORDER } from './pet_characters.js';

const hasHost = Boolean(window.chrome && window.chrome.webview);
function postHost(msg) {
  if (hasHost) {
    try {
      window.chrome.webview.postMessage(msg);
    } catch (_) {}
  }
}

// ------------------------------------------------------------------ Scene & Renderer
const canvas = document.getElementById('stage');
const renderer = new THREE.WebGLRenderer({
  canvas,
  alpha: true,
  antialias: true,
  premultipliedAlpha: true,
  powerPreference: 'low-power',
});
renderer.setPixelRatio(Math.min(2, window.devicePixelRatio || 1));
renderer.setClearColor(0x000000, 0);
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.setSize(window.innerWidth, window.innerHeight, false);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(22, window.innerWidth / Math.max(1, window.innerHeight), 0.1, 50);
const camAnchor = new THREE.Vector3(-0.04, 0.88, 0.34);
function updateCameraFrame() {
  const aspect = Math.max(0.55, window.innerWidth / Math.max(1, window.innerHeight));
  const tanHalfFov = Math.tan((camera.fov * Math.PI) / 360);
  const reqHalfW = 1.62;
  const dist = Math.max(7.6, reqHalfW / (tanHalfFov * aspect));
  const el = (20 * Math.PI) / 180;
  camera.position.set(
    camAnchor.x,
    camAnchor.y + Math.sin(el) * dist,
    camAnchor.z + Math.cos(el) * dist,
  );
  camera.lookAt(camAnchor);
  camera.updateMatrixWorld();
  camera.aspect = aspect;
  camera.updateProjectionMatrix();
}
updateCameraFrame();

// Soft studio lighting for vinyl/plush props & characters
const hemi = new THREE.HemisphereLight('#FFFBF4', '#6E7A8F', 1.15);
const keyLight = new THREE.DirectionalLight('#FFF7EB', 1.45);
keyLight.position.set(-2.2, 4.2, 3.8);
const rimLight = new THREE.DirectionalLight('#BCE3FF', 0.65);
rimLight.position.set(2.8, 2.4, -2.5);
scene.add(hemi, keyLight, rimLight);

const stageGroup = new THREE.Group();
scene.add(stageGroup);

const propsGroup = new THREE.Group();
stageGroup.add(propsGroup);

const desk = new Desk3D();
const mic = new StudioMic3D();
const accessories = new Accessories3D();
const particles = new ParticlePool3D(stageGroup);
propsGroup.add(desk.group, mic.group, accessories.tomato, accessories.lowBat);
const treat = new Treat3D();
scene.add(treat.group);

const rigTypes = {
  rongrong: RongrongCat3D,
  shiba: ShibaDog3D,
  rabbit: LopRabbit3D,
  penguin: AuroraPenguin3D,
  xiaozhi: XiaozhiBot3D,
};
const rigs = new Map();

const audio = new PetAudio();

function activeRig() {
  const id = cfg.character;
  if (!rigs.has(id)) {
    const rig = new rigTypes[id]();
    stageGroup.add(rig.root);
    rigs.set(id, rig);
  }
  return rigs.get(id);
}

function getPetDisplayName(charId = cfg.character) {
  const custom = cfg.pet_names && typeof cfg.pet_names[charId] === 'string' ? cfg.pet_names[charId].trim() : '';
  return custom || (CHARACTER_META[charId] ? CHARACTER_META[charId].defaultName : '绒绒');
}

function getActiveSkin(charId = cfg.character) {
  const meta = CHARACTER_META[charId] || CHARACTER_META.rongrong;
  const fromMap = cfg.skins && cfg.skins[charId];
  const candidate = fromMap || (charId === 'rongrong' ? cfg.cat_skin : meta.skins[0].id);
  return meta.skins.some((s) => s.id === candidate) ? candidate : meta.skins[0].id;
}

function attachAccessoriesToActive() {
  const rig = activeRig();
  rig.accessoryMount.add(accessories.headphones, accessories.glasses);
}

// ------------------------------------------------------------------ State & Config
const cfg = {
  enabled: true,
  on_voice: true,
  on_typing: true,
  corner: 'right',
  character: 'rongrong',
  cat_skin: 'calico',
  skins: Object.fromEntries(CHARACTER_ORDER.map(id => [id, CHARACTER_META[id].skins[0].id])),
  pet_names: {},
  display_mode: 'always', // 'always' | 'peek' | 'smart'
  scale: 1.0,
  sound: true,
  idle_fidgets: true,
  click_through: false,
  hardware_sync: true,
  hotkey: true,
  privacy_guard: true,
  fullscreen_hide: true,
  treats: 0,
};

const state = {
  mode: 'idle',      // 'idle' | 'listen' | 'type' | 'sleep' | 'peek'
  visible: true,
  level: 0,
  slowLevel: 0,
  typingBlend: 0,
  listenBlend: 0,
  mousing: false,
  mouseTopWorld: new THREE.Vector3(),
  lbtn: false,
  rbtn: false,
  lookX: 0,
  lookY: 0,
  blink: 0,
  happy: 0,
  laugh: 0,
  angry: 0,
  curious: 0,
  dizzy: 0,
  dizzyPhase: 0,
  boop: 0,
  puff: 0,
  privacy: 0,
  mouthExtra: 0,     // extra mouth opening for chewing / yawning (read by every rig)
  dragging: false,
  dragVx: 0,
  dragVy: 0,
  byeWave: 0,
  signatureTime: -1,
  hwMode: 'normal', // 'normal' | 'media' | 'pomodoro' | 'low_battery' | 'charging' | 'offline'
  pawTargets: [new THREE.Vector3(-0.3, 0.14, 0.8), new THREE.Vector3(0.3, 0.14, 0.8)],
  pawKeyActive: [false, false],
  pawKeyUntil: [-9, -9],
  micHoldWorld: new THREE.Vector3(),
};

const timers = {
  now: performance.now() / 1000,
  lastActionAt: performance.now() / 1000,
  lastVoiceAt: -99,
  lastKeyAt: -99,
  lastMouseAt: -99,
  lastGlobalGx: 0.5,
  lastGlobalGy: 0.5,
  lastOnsetAt: -99,
  lastWordAt: -99,
  quietFor: 0,
  loudFor: 0,
  nextBlinkAt: 1.5,
  nextIdleFidgetAt: (performance.now() / 1000) + 28 + Math.random() * 22,
  blinkStartAt: -9,
  happyUntil: -9,
  laughUntil: -9,
  angryUntil: -9,
  curiousUntil: -9,
  dizzyUntil: -9,
  boopUntil: -9,
  byeUntil: -9,
  signatureAt: -9,
  peekUntil: -9,
  nextParticleAt: 0,
  pawTurn: 0,
  altHeld: false,
  hoverOverPet: false,
  menuOpen: false,
  badgeUntil: -9,
  yawnAt: -9,
  wasSleeping: false,
  treatLeft: 300,
  privacyOn: false,
  fade: 0,
};
const pawKeys = [null, null];
const glyphLayer = document.getElementById('key-glyphs');

function releaseKeyboard() {
  desk.releaseKeys();
  pawKeys.fill(null);
  state.pawKeyUntil.fill(-9);
  timers.lastKeyAt = -99;
  glyphLayer.replaceChildren();
}

const badgeEl = document.getElementById('statusBadge');
function showBadge(text, dur = 2.0) {
  badgeEl.textContent = text;
  badgeEl.classList.add('show');
  timers.badgeUntil = timers.now + dur;
}

function scheduleIdleFidget(now, minDelay = 26, spread = 30) {
  timers.nextIdleFidgetAt = now + minDelay + Math.random() * spread;
}

attachAccessoriesToActive();
desk.setTheme(cfg.character, getActiveSkin());

// ------------------------------------------------------------------ Speech Bubble DOM
const bubbleEl = document.getElementById('speechBubble');
const bubbleLinesEl = document.getElementById('bubbleLines');
const sendCheckEl = document.getElementById('sendCheck');
const bubbleLayer = document.getElementById('bubbleLayer');

const bubbleState = {
  open: 0,
  words: [], // {el, width, freshUntil}
  currentRow: null,
  currentRowWidth: 0,
  rows: [],
  thinkingEl: null,
  sendingAt: -1,
  flying: [], // {el, sx, sy, tx, ty, born}
};

function resetBubbleDom() {
  bubbleLinesEl.innerHTML = '';
  bubbleState.words = [];
  bubbleState.rows = [];
  bubbleState.currentRow = null;
  bubbleState.currentRowWidth = 0;
  bubbleState.thinkingEl = null;
  bubbleState.sendingAt = -1;
  sendCheckEl.classList.remove('show');
}

function projectWorldToCss(worldPos) {
  const v = worldPos.clone().project(camera);
  return {
    x: (v.x * 0.5 + 0.5) * window.innerWidth,
    y: (-v.y * 0.5 + 0.5) * window.innerHeight,
  };
}

function spawnWordCapsule(now) {
  if (bubbleState.sendingAt >= 0) resetBubbleDom();
  if (bubbleState.thinkingEl) {
    bubbleState.thinkingEl.remove();
    bubbleState.thinkingEl = null;
  }
  const widths = [12, 16, 21, 26, 18];
  const w = widths[Math.floor(Math.random() * widths.length)];
  if (!bubbleState.currentRow || bubbleState.currentRowWidth + w > 94) {
    const row = document.createElement('div');
    row.className = 'bubble-row';
    bubbleLinesEl.appendChild(row);
    bubbleState.rows.push(row);
    bubbleState.currentRow = row;
    bubbleState.currentRowWidth = 0;
    while (bubbleState.rows.length > 3) {
      const old = bubbleState.rows.shift();
      old.remove();
    }
  }
  const pill = document.createElement('div');
  pill.className = 'word-pill fresh pop';
  pill.style.width = `${w}px`;
  pill.style.opacity = '0';
  bubbleState.currentRow.appendChild(pill);
  bubbleState.currentRowWidth += w + 5;
  bubbleState.words.push({ el: pill, freshUntil: now + 0.55 });

  // Launch flying capsule from mic / antenna
  const startWorld = cfg.character === 'rongrong'
    ? mic.getHoldPoint(new THREE.Vector3()).add(new THREE.Vector3(0, 0.22, 0))
    : activeRig().getMouthWorld(new THREE.Vector3()).add(new THREE.Vector3(0, 0.6, 0));
  const sp = projectWorldToCss(startWorld);
  const rect = pill.getBoundingClientRect();
  const fly = document.createElement('div');
  fly.className = 'flying-pill';
  fly.style.width = `${w}px`;
  fly.style.left = `${sp.x}px`;
  fly.style.top = `${sp.y}px`;
  bubbleLayer.appendChild(fly);
  bubbleState.flying.push({
    el: fly,
    targetPill: pill,
    sx: sp.x,
    sy: sp.y,
    tx: rect.left || 48,
    ty: rect.top || 24,
    born: now,
  });
}

function updateBubble(now, dt, wantListen) {
  for (const w of bubbleState.words) {
    if (now > w.freshUntil) w.el.classList.remove('fresh', 'pop');
  }
  for (let i = bubbleState.flying.length - 1; i >= 0; i--) {
    const f = bubbleState.flying[i];
    const u = clamp((now - f.born) / 0.34, 0, 1);
    const e = 1 - Math.pow(1 - u, 3);
    const cx = (f.sx + f.tx) * 0.5;
    const cy = Math.min(f.sy, f.ty) - 36;
    const x = (1 - e) * (1 - e) * f.sx + 2 * (1 - e) * e * cx + e * e * f.tx;
    const y = (1 - e) * (1 - e) * f.sy + 2 * (1 - e) * e * cy + e * e * f.ty;
    f.el.style.left = `${x - f.el.offsetWidth * 0.5}px`;
    f.el.style.top = `${y}px`;
    if (u >= 1) {
      f.targetPill.style.opacity = '1';
      f.el.remove();
      bubbleState.flying.splice(i, 1);
    }
  }

  // Thinking "..." during speech pause
  if (wantListen && timers.quietFor > 0.65 && bubbleState.words.length > 0 && bubbleState.sendingAt < 0) {
    if (!bubbleState.thinkingEl && bubbleState.currentRow) {
      const dots = document.createElement('div');
      dots.className = 'thinking-dots';
      dots.innerHTML = '<span></span><span></span><span></span>';
      bubbleState.currentRow.appendChild(dots);
      bubbleState.thinkingEl = dots;
    }
  } else if (bubbleState.thinkingEl) {
    bubbleState.thinkingEl.remove();
    bubbleState.thinkingEl = null;
  }

  // Trigger send animation when voice finishes
  if (!wantListen && bubbleState.words.length > 0 && bubbleState.sendingAt < 0) {
    bubbleState.sendingAt = now;
    sendCheckEl.classList.add('show');
    audio.sendChime();
  }

  const wantOpen = (wantListen && bubbleState.words.length > 0) || bubbleState.sendingAt >= 0;
  bubbleState.open = approach(bubbleState.open, wantOpen ? 1 : 0, wantOpen ? 14 : 9, dt);

  if (bubbleState.open > 0.02 || bubbleState.sendingAt >= 0) {
    bubbleEl.classList.add('visible');
    const anchor = projectWorldToCss(activeRig().getBubbleAnchorWorld());
    const bx = 8;
    const by = clamp(anchor.y - 44, 8, 52);
    let tx = 0;
    let ty = 0;
    let sc = mix(0.65, 1.0, bubbleState.open);
    let op = clamp(bubbleState.open * 1.4, 0, 1);

    if (bubbleState.sendingAt >= 0) {
      const sp = clamp((now - bubbleState.sendingAt) / 0.85, 0, 1);
      if (sp > 0.35) {
        const u = (sp - 0.35) / 0.65;
        const e = 1 - Math.pow(1 - u, 2);
        tx = -42 * e;
        ty = -34 * e;
        sc = 1 - 0.45 * e;
        op = 1 - e;
      }
      if (sp >= 1) {
        const wAnchor = activeRig().getBubbleAnchorWorld();
        for (let i = 0; i < 6; i++) {
          particles.spawn('star', wAnchor.x + (Math.random() - 0.5) * 0.5, wAnchor.y, 0.3,
            (Math.random() - 0.5) * 1.2, 0.8 + Math.random() * 0.7, 0, 0.75, 0.20);
        }
        resetBubbleDom();
      }
    }
    bubbleEl.style.left = `${bx}px`;
    bubbleEl.style.top = `${by}px`;
    bubbleEl.style.opacity = `${op}`;
    bubbleEl.style.transform = `translate(${tx}px, ${ty}px) scale(${sc})`;
  } else {
    bubbleEl.classList.remove('visible');
    bubbleEl.style.opacity = '0';
  }
}

// ------------------------------------------------------------------ Interactions & Hit-Testing
const raycaster = new THREE.Raycaster();
const ptrNdc = new THREE.Vector2();
const pointerTrail = [];
const shakeDetector = { lastDirX: 0, reversals: [] };
let lastRubTime = 0;
let lastRubX = 0;
let rubScore = 0;
let dragOffset = { active: false, downX: 0, downY: 0, moved: false };

function raycastPet(nx, ny) {
  ptrNdc.set(nx * 2 - 1, -(ny * 2 - 1));
  raycaster.setFromCamera(ptrNdc, camera);
  const rig = activeRig();
  const hits = raycaster.intersectObjects(rig.hitMeshes, false);
  if (!hits.length) return null;
  // Prefer specific sub-zones (nose, chin, head, tail) over body
  const priority = { nose: 4, belly: 3, tail: 3, head: 2, chin: 2, body: 1 };
  let best = null;
  let bestP = -1;
  for (const h of hits) {
    const z = rig.zoneMap.get(h.object.uuid) || 'body';
    const p = priority[z] || 0;
    if (p > bestP) {
      bestP = p;
      best = { zone: z, point: h.point };
    }
  }
  return best;
}

function triggerHappy(dur = 2.4, withHearts = false) {
  timers.happyUntil = Math.max(timers.happyUntil, timers.now + dur);
  timers.angryUntil = -9; // petting soothes grumpy mood!
  if (withHearts) {
    const p = activeRig().getMouthWorld();
    for (let i = 0; i < 3; i++) {
      particles.spawn('heart', p.x + (Math.random() - 0.5) * 0.55, p.y + 0.55, 0.5,
        (Math.random() - 0.5) * 0.35, 0.55 + Math.random() * 0.35, 0, 1.0, 0.22);
    }
  }
}

function triggerLaugh(dur = 2.6) {
  audio.purr();
  triggerHappy(dur, true);
}

function triggerBoop() {
  timers.boopUntil = timers.now + 0.85;
  timers.lastActionAt = timers.now;
  activeRig().triggerSquash(-0.42);
  audio.sneeze();
  const m = activeRig().getMouthWorld();
  for (let i = 0; i < 4; i++) {
    particles.spawn('star', m.x + (Math.random() - 0.5) * 0.35, m.y + 0.1, 0.55,
      (Math.random() - 0.5) * 0.9, 0.35 + Math.random() * 0.5, 0.3, 0.65, 0.16);
  }
}

function triggerGrumpy(dur = 2.6) {
  timers.angryUntil = timers.now + dur;
  state.puff = 1.0;
  activeRig().triggerSquash(-0.48);
  audio.wakeGrumpy();
  particles.spawn('anger', 0.48, 1.98, 0.35, 0.08, 0.25, 0, 1.1, 0.26);
}

function triggerDizzy(dur = 3.4) {
  timers.dizzyUntil = timers.now + dur;
  audio.dizzy();
  for (let i = 0; i < 3; i++) {
    particles.spawn('dizzyStar', (i - 1) * 0.32, 2.08, 0.25,
      (Math.random() - 0.5) * 0.3, 0.28, 0, 1.1, 0.22);
  }
}

// ------------------------------------------------------------------ Treat jar & eating
const TREAT_META = {
  rongrong: { kind: 'fish', name: '小鱼干' },
  shiba: { kind: 'bone', name: '骨头饼干' },
  rabbit: { kind: 'gummy', name: '草莓软糖' },
  penguin: { kind: 'fish', name: '小鱼干' },
  xiaozhi: { kind: 'battery', name: '能量电池' },
};
function treatInfo(charId = cfg.character) {
  return TREAT_META[charId] || TREAT_META.rongrong;
}

const EAT_BITES = [0.95, 1.45, 1.95];
const EAT_LEFT = [1.0, 0.74, 0.47, 0.0];
const EAT_TOTAL = 2.6;
const eat = { active: false, start: -9, bitesDone: 0, lastBiteAt: -9, spin: 0 };
const tmpEat = new THREE.Vector3();

function startEating(now) {
  if (eat.active) return;
  treat.setKind(treatInfo().kind);
  eat.active = true;
  eat.start = now;
  eat.bitesDone = 0;
  eat.lastBiteAt = -9;
  eat.spin = (Math.random() - 0.5) * 0.5;
  timers.lastActionAt = now;
  timers.angryUntil = -9;
  timers.curiousUntil = now + 0.9; // eyes go wide as the snack drops in
  treat.group.visible = true;
  audio.chirp();
}

// Returns how far the mouth should open this frame (0..1).
function updateEating(now) {
  if (!eat.active) {
    treat.group.visible = false;
    return 0;
  }
  const e = now - eat.start;
  if (e >= EAT_TOTAL) {
    eat.active = false;
    treat.group.visible = false;
    audio.purr();
    triggerHappy(2.2, true);
    showBadge(`${getPetDisplayName()}：${treatInfo().name}真好吃!`);
    return 0;
  }
  const rig = activeRig();
  rig.getMouthWorld(tmpEat);

  // Bites: crumbs fly, a little nod, the snack gets smaller
  const bites = EAT_BITES.filter((t) => e >= t).length;
  if (bites > eat.bitesDone) {
    eat.bitesDone = bites;
    eat.lastBiteAt = now;
    audio.munch();
    rig.triggerNod(0.2);
    for (let i = 0; i < 5; i++) {
      particles.spawn('crumb', tmpEat.x + (Math.random() - 0.5) * 0.2, tmpEat.y - 0.08, tmpEat.z + 0.22,
        (Math.random() - 0.5) * 0.9, 0.35 + Math.random() * 0.45, 0.25, 0.7, 0.07 + Math.random() * 0.04);
    }
  }

  if (eat.bitesDone > 0) timers.happyUntil = Math.max(timers.happyUntil, eat.start + EAT_TOTAL + 0.4); // ^ ^ while chewing

  // Mouth: opens wide before each bite, snaps shut, then little chews
  let m = 0;
  for (const bt of EAT_BITES) {
    const d = e - (bt - 0.26);
    if (d >= 0 && d < 0.26) m = Math.max(m, Math.sin((d / 0.26) * Math.PI * 0.5) * 0.78);
    else if (d >= 0.26 && d < 0.34) m = Math.max(m, 0.78 * (1 - (d - 0.26) / 0.08));
  }
  if (e > EAT_BITES[0] + 0.1) m = Math.max(m, 0.12 + 0.08 * Math.sin(e * 21));

  // Snack position: drops in from above with a soft bounce, then hovers in front of the mouth
  const u = clamp(e / 0.55, 0, 1);
  const fall = u < 0.75 ? 1 - Math.pow(u / 0.75, 2) : 0;
  const hop = u >= 0.75 ? Math.sin(((u - 0.75) / 0.25) * Math.PI) * 0.05 : 0;
  const pull = eat.bitesDone * 0.03;
  const hx = tmpEat.x;
  // sits a little low, then is lifted up to the open mouth for each bite
  const lift = Math.min(1, m / 0.6);
  const hy = tmpEat.y - 0.1 + lift * 0.045 + Math.sin(e * 5.5) * 0.008 - (now - eat.lastBiteAt < 0.12 ? 0.015 : 0);
  const hz = tmpEat.z + 0.22 - pull;
  treat.group.position.set(hx, hy + fall * 0.95 + hop, hz);
  const squish = Math.exp(-(now - eat.lastBiteAt) * 12);
  const left = EAT_LEFT[eat.bitesDone];
  const grow = (0.55 + 0.45 * Math.min(1, u * 1.6)) * 1.75;
  treat.group.scale.set(left * grow * (1 + squish * 0.18), left * grow * (1 - squish * 0.16), left * grow);

  // Both paws reach up to catch the snack, then hold it while nibbling
  if (u > 0.45) {
    const span = 0.1 + 0.07 * left;
    state.pawTargets[0].set(hx - span, hy - 0.06, hz - 0.02);
    state.pawTargets[1].set(hx + span, hy - 0.06, hz - 0.02);
    state.pawKeyUntil[0] = now + 0.08;
    state.pawKeyUntil[1] = now + 0.08;
  }
  treat.group.rotation.set(0.25, Math.sin(e * 3.0) * 0.25, eat.spin + (1 - u) * 2.6);

  return m;
}

function triggerIdleFidget(now) {
  timers.lastActionAt = now;
  const roll = Math.random();
  if (roll < 0.52) {
    timers.curiousUntil = now + 2.6;
    activeRig().triggerNod(0.32);
    audio.chirp();
    return;
  }
  if (roll < 0.84) {
    activeRig().triggerNod(0.28);
    audio.purr();
    triggerHappy(1.8, true);
    return;
  }
  activeRig().triggerNod(0.42);
  activeRig().triggerSquash(-0.24);
}

function triggerAction(action) {
  timers.lastActionAt = timers.now;
  if (action === 'signature') {
    if (timers.now - timers.signatureAt < 2.2) return;
    timers.happyUntil = timers.laughUntil = timers.dizzyUntil = timers.boopUntil = timers.angryUntil = -9;
    timers.signatureAt = timers.now;
    audio.chirp();
    const m = activeRig().getMouthWorld();
    const pKind = cfg.character === 'xiaozhi' ? 'heart' : 'star';
    for (let i = 0; i < 3; i++) {
      particles.spawn(pKind, m.x + (i - 1) * 0.34, m.y + 0.56 + (i === 1 ? 0.14 : 0), 0.35,
        (i - 1) * 0.16, 0.48, 0, 1.4, 0.20);
    }
  } else if (action === 'laugh') {
    audio.purr();
    triggerHappy(2.6, true);
    showBadge(`${getPetDisplayName()} 好开心!`);
  } else if (action === 'pet' || action === 'happy') {
    audio.purr();
    triggerHappy(2.6, true);
    showBadge(cfg.character === 'rongrong' ? `${getPetDisplayName()} 开心呼噜~` : `${getPetDisplayName()} 很开心`);
  } else if (action === 'boop') {
    triggerBoop();
    showBadge('阿嚏!');
  } else if (action === 'curious') {
    timers.curiousUntil = timers.now + 3.0;
    audio.chirp();
  } else if (action === 'sleep') {
    timers.lastActionAt = timers.now - 60;
    timers.lastKeyAt = -99;
    timers.lastVoiceAt = -99;
  } else if (action === 'dizzy') {
    triggerDizzy(3.2);
  } else if (action === 'angry') {
    triggerGrumpy(2.6);
  } else if (action === 'eat') {
    startEating(timers.now);
  } else if (action === 'treat_earned') {
    const info = treatInfo();
    audio.treatDing();
    activeRig().triggerNod(0.3);
    const a = activeRig().getBubbleAnchorWorld();
    for (let i = 0; i < 5; i++) {
      particles.spawn('glint', a.x + (Math.random() - 0.5) * 0.8, a.y - 0.2 + Math.random() * 0.3, 0.4,
        (Math.random() - 0.5) * 0.3, 0.3 + Math.random() * 0.3, 0, 1.1, 0.16 + Math.random() * 0.08);
    }
    showBadge(`+1 ${info.name}! 右键喂给${getPetDisplayName()}`, 3.0);
  } else if (action === 'greet') {
    activeRig().triggerSquash(-0.4);
    audio.greet();
    triggerHappy(1.8, true);
    showBadge(`${getPetDisplayName()} 回来啦~`);
  } else if (action === 'bye') {
    timers.byeUntil = timers.now + 1.1;
    audio.chirp();
    showBadge(cfg.hotkey ? '拜拜~ Ctrl+Alt+P 叫我回来' : '拜拜~', 1.1);
  }
}

function handlePointerSample(nx, ny, globalNx, globalNy) {
  // Always update global eye gaze
  const gx = clamp((globalNx - 0.5) * 2.0, -1, 1);
  const gy = clamp((0.5 - globalNy) * 2.0, -1, 1);
  state.lookX = approach(state.lookX, gx, 12, 0.033);
  state.lookY = approach(state.lookY, gy, 12, 0.033);

  // Detect rapid pointer shake -> laser pointer curious stars!
  const t = timers.now;
  pointerTrail.push({ x: globalNx, y: globalNy, t });
  while (pointerTrail.length && t - pointerTrail[0].t > 0.24) pointerTrail.shift();
  if (pointerTrail.length >= 4) {
    let dist = 0;
    for (let i = 1; i < pointerTrail.length; i++) {
      dist += Math.hypot(pointerTrail[i].x - pointerTrail[i - 1].x, pointerTrail[i].y - pointerTrail[i - 1].y);
    }
    if (dist > 0.55 && t > timers.curiousUntil + 0.5) {
      timers.curiousUntil = t + 2.8;
      timers.lastActionAt = t;
      audio.chirp();
    }
  }

  const inWin = nx >= 0 && nx <= 1 && ny >= 0 && ny <= 1;
  const hit = inWin ? raycastPet(nx, ny) : null;
  const overPet = Boolean(hit);

  if (overPet !== timers.hoverOverPet) {
    timers.hoverOverPet = overPet;
    syncHitThrough();
    if (overPet && !demoScene && !badgeEl.classList.contains('show')) {
      showBadge(getPetDisplayName(), 1.2);
    }
  }

  // Hover-rub petting on head/chin!
  if (hit && (hit.zone === 'head' || hit.zone === 'chin') && !state.dragging) {
    const dx = Math.abs(nx - lastRubX);
    if (t - lastRubTime < 0.25 && dx > 0.012 && dx < 0.2) {
      rubScore += dx * 8.5;
      if (rubScore >= 1.0) {
        rubScore = 0;
        timers.lastActionAt = t;
        audio.purr();
        triggerHappy(2.0, true);
      }
    } else if (t - lastRubTime > 0.35) {
      rubScore = 0;
    }
    lastRubTime = t;
    lastRubX = nx;
  }
}

function syncHitThrough() {
  const interactive = (timers.menuOpen || timers.hoverOverPet) && (!cfg.click_through || timers.altHeld);
  postHost({ type: 'hit', over: interactive });
}

// Mouse clicks & drag inside the window (when interactive)
canvas.addEventListener('pointerdown', (ev) => {
  audio.unlock();
  if (ev.button === 2) return;
  if (ev.button === 0) {
    closeCtxMenu();
    const nx = ev.clientX / Math.max(1, window.innerWidth);
    const ny = ev.clientY / Math.max(1, window.innerHeight);
    const hit = raycastPet(nx, ny);
    if (hit) {
      dragOffset = { active: true, downX: ev.clientX, downY: ev.clientY, moved: false, zone: hit.zone };
      postHost({ type: 'drag_start' });
    }
  }
});

window.addEventListener('pointermove', (ev) => {
  if (dragOffset.active) {
    if (Math.hypot(ev.clientX - dragOffset.downX, ev.clientY - dragOffset.downY) > 5) {
      dragOffset.moved = true;
    }
    return;
  }
  if (!hasHost) {
    const nx = ev.clientX / Math.max(1, window.innerWidth);
    const ny = ev.clientY / Math.max(1, window.innerHeight);
    handlePointerSample(nx, ny, nx, ny);
  }
});

window.addEventListener('pointerup', () => {
  if (dragOffset.active && !dragOffset.moved) {
    const z = dragOffset.zone;
    timers.lastActionAt = timers.now;
    if (z === 'nose') triggerBoop();
    else if (z === 'belly') triggerLaugh(3.2);
    else if (z === 'tail') triggerGrumpy(2.2);
    else if (z === 'head' || z === 'chin') {
      audio.purr();
      triggerHappy(2.2, true);
    } else {
      audio.boop();
      activeRig().triggerNod(0.45);
    }
  }
  dragOffset.active = false;
});

// ------------------------------------------------------------------ Context Menu
const ctxMenu = document.getElementById('ctxMenu');
function closeCtxMenu() {
  if (timers.menuOpen) {
    timers.menuOpen = false;
    ctxMenu.classList.remove('open');
    syncHitThrough();
  }
}

function buildCtxMenu() {
  const modeLabel = cfg.display_mode === 'always' ? '常驻' : cfg.display_mode === 'peek' ? '贴边偷看' : '仅互动';
  const curName = getPetDisplayName();
  const meta = CHARACTER_META[cfg.character] || CHARACTER_META.rongrong;
  const curSkin = getActiveSkin();
  const skinInfo = meta.skins.find((s) => s.id === curSkin) || meta.skins[0];
  const tInfo = treatInfo();
  const tCount = Math.max(0, Number(cfg.treats || 0));
  ctxMenu.innerHTML = `
    <button class="menu-item" data-act="switch_char">
      <span>切换伙伴</span><span class="menu-tag" id="menuPetName"></span>
    </button>
    <button class="menu-item" data-act="cycle_skin">
      <span>外观</span><span class="menu-tag">${skinInfo.label}</span>
    </button>
    <button class="menu-item" data-act="signature">
      <span>${meta.signature}</span><span class="menu-tag">${meta.role}</span>
    </button>
    <button class="menu-item" data-act="cycle_mode">
      <span>出现方式</span><span class="menu-tag">${modeLabel}</span>
    </button>
    <button class="menu-item" data-act="pet_now">
      <span>摸摸头</span><span class="menu-tag">♥</span>
    </button>
    <button class="menu-item" data-act="feed">
      <span>喂${tInfo.name}</span><span class="menu-tag">${tCount > 0 ? `剩 ${tCount} 份` : `还差 ${timers.treatLeft} 键`}</span>
    </button>
    <button class="menu-item" data-act="nap_now">
      <span>让它打个盹</span><span class="menu-tag">Zzz</span>
    </button>
    <div class="menu-sep"></div>
    <button class="menu-item" data-act="toggle_idle">
      <span>闲时小动作</span><span class="menu-tag">${cfg.idle_fidgets ? '开' : '关'}</span>
    </button>
    <button class="menu-item" data-act="toggle_sound">
      <span>互动音效</span><span class="menu-tag">${cfg.sound ? '开' : '关'}</span>
    </button>
    <button class="menu-item" data-act="toggle_ct">
      <span>锁定鼠标穿透</span><span class="menu-tag">${cfg.click_through ? '开' : '关'}</span>
    </button>
    <button class="menu-item" data-act="reset_pos">
      <span>回到屏幕角落</span><span class="menu-tag">↺</span>
    </button>
    <div class="menu-sep"></div>
    <button class="menu-item" data-act="hide_pet">
      <span>隐藏桌宠</span><span class="menu-tag">${cfg.hotkey ? 'Ctrl+Alt+P' : '×'}</span>
    </button>
  `;
  ctxMenu.querySelector('#menuPetName').textContent = curName;
  ctxMenu.querySelectorAll('.menu-item').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      const act = btn.dataset.act;
      if (act === 'switch_char') {
        const next = CHARACTER_ORDER[(CHARACTER_ORDER.indexOf(cfg.character) + 1) % CHARACTER_ORDER.length];
        applyConfigPatch({ character: next }, true);
        audio.switchPop();
      } else if (act === 'cycle_skin') {
        const list = meta.skins;
        const curIdx = list.findIndex((s) => s.id === getActiveSkin());
        const nextSkin = list[(curIdx + 1) % list.length].id;
        applyConfigPatch({ skin: nextSkin }, true);
        audio.switchPop();
      } else if (act === 'cycle_mode') {
        const order = ['always', 'peek', 'smart'];
        const next = order[(order.indexOf(cfg.display_mode) + 1) % order.length];
        applyConfigPatch({ display_mode: next }, true);
      } else if (act === 'signature') {
        if (hasHost) postHost({ type: 'signature' });
        else triggerAction('signature');
      } else if (act === 'pet_now') {
        triggerAction('pet');
      } else if (act === 'laugh_now') {
        triggerAction('laugh');
      } else if (act === 'feed') {
        if (eat.active) {
          showBadge(`${getPetDisplayName()} 还在吃呢~`);
        } else if (tCount > 0) {
          if (hasHost) postHost({ type: 'feed' });
          else {
            cfg.treats = tCount - 1;
            startEating(timers.now);
          }
        } else {
          showBadge(`再敲 ${timers.treatLeft} 下键盘就能攒到${tInfo.name}`, 2.6);
        }
      } else if (act === 'nap_now') {
        triggerAction('sleep');
      } else if (act === 'toggle_idle') {
        applyConfigPatch({ idle_fidgets: !cfg.idle_fidgets }, true);
      } else if (act === 'toggle_sound') {
        applyConfigPatch({ sound: !cfg.sound }, true);
      } else if (act === 'toggle_ct') {
        applyConfigPatch({ click_through: !cfg.click_through }, true);
      } else if (act === 'reset_pos') {
        postHost({ type: 'action', patch: { custom_pos: null } });
      } else if (act === 'hide_pet') {
        applyConfigPatch({ enabled: false }, true);
      }
      closeCtxMenu();
    });
  });
}

window.addEventListener('contextmenu', (ev) => {
  ev.preventDefault();
  audio.unlock();
  buildCtxMenu();
  timers.menuOpen = true;
  ctxMenu.classList.add('open');
  const mw = Math.max(172, ctxMenu.offsetWidth);
  const mh = Math.max(180, ctxMenu.offsetHeight);
  ctxMenu.style.left = `${clamp(ev.clientX, 8, Math.max(8, window.innerWidth - mw - 8))}px`;
  ctxMenu.style.top = `${clamp(ev.clientY - mh * 0.5, 8, Math.max(8, window.innerHeight - mh - 8))}px`;
  syncHitThrough();
});

window.addEventListener('pointerdown', (ev) => {
  if (timers.menuOpen && !ctxMenu.contains(ev.target)) {
    closeCtxMenu();
  }
});

// ------------------------------------------------------------------ Host Messaging
function applyConfigPatch(patch, notifyHost = false) {
  if (!patch || typeof patch !== 'object') return;
  const prevChar = cfg.character;
  const prevSkin = getActiveSkin(prevChar);
  const prevName = getPetDisplayName(prevChar);

  const nextSkins = { ...(cfg.skins || {}) };
  const nextNames = { ...(cfg.pet_names || {}) };
  if (patch.skins && typeof patch.skins === 'object') {
    Object.assign(nextSkins, patch.skins);
  }
  if (patch.cat_skin) {
    nextSkins.rongrong = patch.cat_skin;
  }
  if (patch.pet_names && typeof patch.pet_names === 'object') {
    Object.assign(nextNames, patch.pet_names);
  }

  Object.assign(cfg, patch);
  if (!CHARACTER_ORDER.includes(cfg.character)) cfg.character = 'rongrong';
  cfg.skins = nextSkins;
  cfg.pet_names = nextNames;
  if (patch.skin) {
    cfg.skins[cfg.character] = patch.skin;
  }
  if (typeof patch.pet_name === 'string') {
    const clean = patch.pet_name.trim();
    if (clean) cfg.pet_names[cfg.character] = clean;
    else delete cfg.pet_names[cfg.character];
  }
  cfg.cat_skin = getActiveSkin('rongrong');
  if (!cfg.enabled || !cfg.on_typing) releaseKeyboard();

  audio.setEnabled(cfg.sound);
  audio.setCharacter(cfg.character);

  const curSkin = getActiveSkin(cfg.character);
  if (cfg.character !== prevChar || curSkin !== prevSkin) activeRig().setSkin(curSkin);
  desk.setTheme(cfg.character, curSkin);
  const curName = getPetDisplayName(cfg.character);
  if (cfg.character !== prevChar) {
    if (rigs.has(prevChar)) rigs.get(prevChar).root.visible = false;
    activeRig().root.visible = true;
    timers.signatureAt = -9;
    attachAccessoriesToActive();
desk.setTheme(cfg.character, getActiveSkin());
    activeRig().triggerSquash(-0.45);
    showBadge(`已切换：${curName}`);
  } else if (curSkin !== prevSkin) {
    const meta = CHARACTER_META[cfg.character];
    const sObj = meta.skins.find((s) => s.id === curSkin);
    showBadge(`${curName} · ${sObj ? sObj.label : curSkin}`);
  } else if (curName !== prevName && !demoScene) {
    showBadge(`已改名：${curName}`);
  }

  if (notifyHost) {
    postHost({ type: 'action', patch });
  }
  syncHitThrough();
}

function strikeKey(paw, info) {
  timers.signatureAt = -9;
  timers.lastKeyAt = timers.now;
  timers.lastActionAt = timers.now;
  pawKeys[paw] = info;
  const worldPos = desk.getKeyWorldPos(info, state.pawTargets[paw]);
  state.pawKeyUntil[paw] = timers.now + 0.30;
  activeRig().strikePaw(paw, worldPos);
  particles.spawn('spark', worldPos.x, worldPos.y + 0.05, worldPos.z,
    (Math.random() - 0.5) * 0.40, 0.42 + Math.random() * 0.30, 0.1, 0.36, 0.11);
  audio.keyClick();
}

function popKeyGlyph(label, worldPos, side) {
  const point = projectWorldToCss(worldPos);
  const glyph = document.createElement('span');
  glyph.textContent = label;
  glyph.style.left = `${point.x}px`;
  glyph.style.top = `${point.y}px`;
  glyph.style.setProperty('--drift', side === 0 ? '-0.65em' : '0.65em');
  glyph.addEventListener('animationend', () => glyph.remove(), { once: true });
  if (glyphLayer.childElementCount >= 8) glyphLayer.firstElementChild.remove();
  glyphLayer.appendChild(glyph);
}

function triggerPhysicalKey(event, suppressGlyphs) {
  const vk = Number(event.vk);
  const down = Boolean(event.down);
  const info = desk.setKeyDown(vk, down);
  if (!down || !info) return;
  if (state.mode === 'sleep') triggerGrumpy(2.4);
  const paw = info.isSpace ? (timers.pawTurn ^= 1) : info.side;
  strikeKey(paw, info);
  if (!suppressGlyphs && !event.shortcut) {
    const label = keyLegend(vk, Boolean(event.shift), Boolean(event.caps));
    if (label) popKeyGlyph(label, state.pawTargets[paw], paw);
  }
}

function handleHostMessage(msg) {
  if (!msg || typeof msg !== 'object') return;
  const t = timers.now;
  if (msg.type === 'config') {
    applyConfigPatch(msg.config, false);
  } else if (msg.type === 'state') {
    if (msg.config) applyConfigPatch(msg.config, false);
    const vActive = Boolean(msg.voice_active);
    const vLevel = Number(msg.voice_level || 0);
    if (vActive) {
      timers.signatureAt = -9;
      if (t - timers.lastVoiceAt > 1.5 && state.mode === 'sleep') {
        triggerGrumpy(2.4);
      }
      timers.lastVoiceAt = t;
      timers.lastActionAt = t;
    }
    state.targetLevel = vActive ? clamp(vLevel, 0, 1) : 0;

    const priv = Boolean(msg.privacy) && cfg.privacy_guard !== false;
    if (priv && !timers.privacyOn) {
      timers.signatureAt = -9;
      releaseKeyboard();
      showBadge('在输密码 · 我捂住眼睛不看~', 2.2);
    }
    if (msg.suppress_glyphs) glyphLayer.replaceChildren();
    const acceptKeys = cfg.enabled && cfg.on_typing && !priv && !document.hidden;
    if (acceptKeys && Array.isArray(msg.keys) && msg.keys.length) {
      for (const kev of msg.keys) {
        triggerPhysicalKey(kev, msg.suppress_glyphs);
      }
    } else if (acceptKeys && typeof msg.key_pulse === 'number' && msg.key_pulse > 0) {
      for (let k = 0; k < Math.min(3, msg.key_pulse); k++) {
        const paw = timers.pawTurn;
        timers.pawTurn ^= 1;
        const info = desk.pressRandomForPaw(paw, Math.random() < 0.14);
        strikeKey(paw, info);
      }
    }

    if (msg.hw_mode && cfg.hardware_sync) {
      if (msg.hw_mode === 'online_greet' && state.hwMode !== 'online_greet') {
        triggerHappy(2.0, true);
        showBadge(`${getPetDisplayName()} · AI Passport 已连接`);
      }
      state.hwMode = msg.hw_mode === 'online_greet' ? 'normal' : msg.hw_mode;
    } else if (!cfg.hardware_sync) {
      state.hwMode = 'normal';
    }
    timers.privacyOn = priv;
    state.privacy = priv ? 1.0 : 0.0;
    if (typeof msg.treat_left === 'number') timers.treatLeft = Math.max(1, Math.round(msg.treat_left));
  } else if (msg.type === 'cursor') {
    timers.altHeld = Boolean(msg.alt);
    const gx = Number(msg.gx ?? 0.5);
    const gy = Number(msg.gy ?? 0.5);
    const lbtn = Boolean(msg.lbtn);
    const rbtn = Boolean(msg.rbtn);
    const moved = Math.hypot(gx - timers.lastGlobalGx, gy - timers.lastGlobalGy) > 0.002;
    timers.lastGlobalGx = gx;
    timers.lastGlobalGy = gy;
    if (moved || lbtn || rbtn) {
      timers.lastMouseAt = t;
      timers.lastActionAt = t;
    }
    desk.setMouseState(gx, gy, lbtn, rbtn);
    state.lbtn = lbtn;
    state.rbtn = rbtn;
    handlePointerSample(msg.nx, msg.ny, gx, gy);
  } else if (msg.type === 'drag') {
    state.dragging = Boolean(msg.active);
    if (state.dragging) timers.signatureAt = -9;
    state.dragVx = Number(msg.vx || 0);
    state.dragVy = Number(msg.vy || 0);
    if (state.dragging) {
      timers.lastActionAt = t;
      if (Math.abs(state.dragVx) > 2.2) {
        const sign = state.dragVx > 0 ? 1 : -1;
        if (sign !== shakeDetector.lastDirX) {
          shakeDetector.lastDirX = sign;
          shakeDetector.reversals.push(t);
          shakeDetector.reversals = shakeDetector.reversals.filter((x) => t - x < 0.8);
          if (shakeDetector.reversals.length >= 4) {
            shakeDetector.reversals = [];
            triggerDizzy(3.5);
          }
        }
      }
    } else {
      shakeDetector.reversals = [];
    }
  } else if (msg.type === 'action') {
    triggerAction(msg.action);
  }
}

if (hasHost) {
  window.chrome.webview.addEventListener('message', (ev) => {
    handleHostMessage(ev.data);
  });
}

// ------------------------------------------------------------------ Demo / Inspection URL Mode
const params = new URLSearchParams(window.location.search);
const demoScene = params.get('demo');
const demoChar = params.get('char');
const demoSkin = params.get('skin');
const demoName = params.get('name');
const demoT = parseFloat(params.get('t') ?? ''); // freeze a timed demo (eat / yawn) at t seconds
if (CHARACTER_ORDER.includes(demoChar)) {
  if (rigs.has(cfg.character)) rigs.get(cfg.character).root.visible = false;
  cfg.character = demoChar;
  audio.setCharacter(demoChar);
  activeRig().root.visible = true;
  attachAccessoriesToActive();
desk.setTheme(cfg.character, getActiveSkin());
}
if (demoSkin) {
  cfg.skins[cfg.character] = demoSkin;
  if (cfg.character === 'rongrong') cfg.cat_skin = demoSkin;
  const r = activeRig();
  if (r && typeof r.setSkin === 'function') r.setSkin(getActiveSkin());
}
desk.setTheme(cfg.character, getActiveSkin());
if (demoName) {
  cfg.pet_names[cfg.character] = demoName.trim().slice(0, 16);
}
if (demoScene) {
  badgeEl.classList.remove('show');
  timers.badgeUntil = -9;
  timers.nextBlinkAt = 1e9;
  const bg = params.get('bg');
  if (bg === 'dark') document.body.style.setProperty('background', '#181C24', 'important');
  else if (bg === 'light') document.body.style.setProperty('background', '#F1F5F9', 'important');

  if (demoScene === 'talk') {
    timers.lastVoiceAt = timers.now + 99;
    state.targetLevel = 0.72;
    state.level = 0.72;
    state.listenBlend = 1;
    for (let i = 0; i < 6; i++) {
      spawnWordCapsule(timers.now - (6 - i) * 0.15);
    }
    for (let i = 0; i < bubbleState.words.length; i++) {
      bubbleState.words[i].freshUntil = i >= bubbleState.words.length - 2 ? timers.now + 99 : -1;
    }
    bubbleState.open = 1;
    for (const f of bubbleState.flying) {
      f.targetPill.style.opacity = '1';
      f.el.remove();
    }
    bubbleState.flying = [];
  } else if (demoScene === 'type') {
    timers.lastKeyAt = timers.now + 99;
    state.typingBlend = 1;
    const kF = desk.setKeyDown(0x46, true); // F
    const kJ = desk.setKeyDown(0x4A, true); // J
    pawKeys[kF.side] = kF;
    pawKeys[kJ.side] = kJ;
    state.pawTargets[kF.side].copy(desk.getKeyWorldPos(kF));
    state.pawTargets[kJ.side].copy(desk.getKeyWorldPos(kJ));
    state.pawKeyUntil[0] = timers.now + 99;
    state.pawKeyUntil[1] = timers.now + 99;
  } else if (demoScene === 'mouse') {
    timers.lastMouseAt = timers.now + 99;
    desk.setMouseState(0.26, 0.36, true, false);
    desk.mousePos.copy(desk.mouseTarget);
    state.mousing = true;
    state.lbtn = true;
    state.lookX = -0.5;
    state.lookY = -0.35;
  } else if (demoScene === 'music') {
    state.hwMode = 'media';
    particles.spawn('note', -0.78, 1.88, 0.3, 0, 0.04, 0, 99, 0.24, 0.3);
    particles.spawn('note', 0.76, 2.02, 0.3, 0, 0.04, 0, 99, 0.22, 0.3);
  } else if (demoScene === 'pomodoro') {
    state.hwMode = 'pomodoro';
  } else if (demoScene === 'laugh') {
    timers.laughUntil = timers.now + 99;
    state.laugh = 1;
    particles.spawn('ha', -0.46, 2.02, 0.35, 0, 0.03, 0, 99, 0.25, 0.3);
    particles.spawn('ha', 0.48, 2.12, 0.35, 0, 0.03, 0, 99, 0.23, 0.3);
  } else if (demoScene === 'happy') {
    timers.happyUntil = timers.now + 99;
    state.happy = 1;
    particles.spawn('heart', -0.52, 2.05, 0.3, 0, 0.05, 0, 99, 0.26, 0.3);
    particles.spawn('heart', 0.54, 2.15, 0.3, 0, 0.05, 0, 99, 0.22, 0.3);
  } else if (demoScene === 'dizzy') {
    timers.dizzyUntil = timers.now + 99;
    state.dizzy = 1;
    particles.spawn('dizzyStar', -0.40, 2.18, 0.3, 0, 0.02, 0, 99, 0.24, 0.3);
    particles.spawn('dizzyStar', 0.40, 2.18, 0.3, 0, 0.02, 0, 99, 0.24, 0.3);
  } else if (demoScene === 'sleep') {
    timers.lastActionAt = timers.now - 100;
    state.mode = 'sleep';
    particles.spawn('zzz', 0.55, 1.98, 0.3, 0, 0.02, 0, 99, 0.26, 0.3);
    particles.spawn('zzz', 0.75, 2.22, 0.3, 0, 0.02, 0, 99, 0.20, 0.3);
  } else if (demoScene === 'eat') {
    eat.start = -99;
  } else if (demoScene === 'yawn') {
    timers.lastActionAt = timers.now - 100;
    state.mode = 'sleep';
  } else if (demoScene === 'privacy') {
    state.privacy = 1;
  } else if (demoScene === 'bye') {
    timers.byeUntil = timers.now + 999;
  } else if (demoScene === 'signature') {
    timers.signatureAt = timers.now - (Number.isFinite(demoT) ? demoT : 0.9);
    const pKind = cfg.character === 'xiaozhi' ? 'heart' : 'star';
    for (let i = 0; i < 3; i++) {
      particles.spawn(pKind, (i - 1) * 0.42, 1.98 + (i === 1 ? 0.16 : 0), 0.35, 0, 0.03, 0, 99, 0.21, 0.3);
    }
  } else if (demoScene === 'angry') {
    timers.angryUntil = timers.now + 99;
    state.angry = 1;
    state.puff = 1;
    particles.spawn('anger', 0.56, 2.04, 0.3, 0, 0.02, 0, 99, 0.28, 0.3);
  }
}

// ------------------------------------------------------------------ Resize & Main Loop
window.addEventListener('resize', () => {
  const w = Math.max(1, window.innerWidth);
  const h = Math.max(1, window.innerHeight);
  updateCameraFrame();
  renderer.setSize(w, h, false);
});

let lastFrameDraw = performance.now() / 1000 - 1 / 60;
document.addEventListener('visibilitychange', () => {
  if (document.hidden) releaseKeyboard();
});

function tick() {
  requestAnimationFrame(tick);
  const now = performance.now() / 1000;
  timers.now = now;

  // Determine frame pacing tier (60fps active -> 30fps idle -> 15fps sleep)
  if (demoScene === 'signature' && Number.isFinite(demoT)) {
    timers.signatureAt = now - demoT;
  }
  const elapsed = now - timers.signatureAt;
  state.signatureTime = elapsed < 2.2 ? elapsed : -1;
  // A requested trick can use the paws as soon as the current key or syllable ends.
  const performing = state.signatureTime >= 0;
  const isTalking = demoScene === 'talk' || (now - timers.lastVoiceAt < (performing ? 0.18 : 1.2));
  const isTyping = demoScene === 'type' || (now - timers.lastKeyAt < (performing ? 0.18 : 3.2));
  const canFidget = !demoScene && cfg.enabled && cfg.idle_fidgets !== false && cfg.display_mode !== 'smart'
    && !isTalking && !isTyping && !performing && !state.dragging && !timers.menuOpen
    && state.hwMode !== 'low_battery' && now - timers.lastActionAt < 44.0;
  if (canFidget && now >= timers.nextIdleFidgetAt) {
    triggerIdleFidget(now);
    scheduleIdleFidget(now);
  }
  if (demoScene === 'eat' && !eat.active && (Number.isFinite(demoT) || now - eat.start > EAT_TOTAL + 0.8)) startEating(now);
  if (demoScene === 'eat' && Number.isFinite(demoT)) eat.start = now - demoT; // frozen pose for screenshots
  if (demoScene === 'yawn') {
    if (Number.isFinite(demoT)) timers.yawnAt = now - demoT;
    else if (now - timers.yawnAt > 2.6) timers.yawnAt = now;
  }
  const isInteracting = state.dragging || eat.active || performing || now < timers.happyUntil || now < timers.laughUntil || now < timers.angryUntil
    || now < timers.dizzyUntil || now < timers.boopUntil || now < timers.curiousUntil || now < timers.byeUntil;
  const isSleeping = demoScene === 'sleep' || demoScene === 'yawn'
    || (!isTalking && !isTyping && !isInteracting && (now - timers.lastActionAt > 45.0));

  // Falling asleep -> a big yawn; waking up (not grumpily) -> a little stretch
  if (isSleeping && !timers.wasSleeping && !demoScene) {
    timers.yawnAt = now;
    audio.yawn();
  } else if (!isSleeping && timers.wasSleeping && now >= timers.angryUntil) {
    activeRig().triggerSquash(-0.32);
    activeRig().triggerNod(0.3);
  }
  timers.wasSleeping = isSleeping;
  const yawning = now - timers.yawnAt < 1.9;

  const usingMouse = !eat.active && !performing && (demoScene === 'mouse' || now - timers.lastMouseAt < 0.75);
  const minStep = (isTalking || isTyping || usingMouse || isInteracting || yawning) ? 0.0 : isSleeping ? 0.066 : 0.032;
  if (minStep > 0 && now - lastFrameDraw < minStep && !demoScene) {
    return;
  }
  const frameDt = clamp(now - lastFrameDraw, 0.001, 0.08);
  lastFrameDraw = now;

  // Mode transitions
  if (isTalking) state.mode = 'listen';
  else if (isTyping) state.mode = 'type';
  else if (isSleeping) state.mode = 'sleep';
  else if (cfg.display_mode === 'peek' && !timers.hoverOverPet && !isInteracting) state.mode = 'peek';
  else state.mode = 'idle';

  const wantListen = state.mode === 'listen';
  const wantType = state.mode === 'type';
  state.listenBlend = approach(state.listenBlend, wantListen ? 1 : 0, 10, frameDt);
  state.typingBlend = approach(state.typingBlend, wantType ? 1 : 0, 10, frameDt);

  // Voice envelope & syllable onset -> word capsule + nod
  const tgtLvl = demoScene === 'talk'
    ? 0.45 + 0.45 * Math.max(0, Math.sin(now * 6.5))
    : (wantListen ? (state.targetLevel || 0) : 0);
  state.level = approach(state.level, tgtLvl, tgtLvl > state.level ? 26 : 14, frameDt);
  state.slowLevel = approach(state.slowLevel, state.level, 3.0, frameDt);
  const talkingNow = state.level > 0.14;
  if (wantListen && !demoScene) {
    const onset = state.level - state.slowLevel > 0.10 && state.level > 0.20 && now - timers.lastOnsetAt > 0.18;
    if (onset) {
      timers.lastOnsetAt = now;
      activeRig().triggerNod(0.28);
    }
    if ((onset || (talkingNow && now - timers.lastWordAt > 0.48)) && now - timers.lastWordAt > 0.14) {
      timers.lastWordAt = now;
      spawnWordCapsule(now);
    }
    timers.quietFor = talkingNow ? 0 : timers.quietFor + frameDt;
  } else {
    timers.quietFor = 0;
  }
  timers.loudFor = state.level > 0.82 ? timers.loudFor + frameDt : 0;

  // Emotion blends
  state.happy = approach(state.happy, now < timers.happyUntil ? 1 : 0, 10, frameDt);
  state.laugh = approach(state.laugh, now < timers.laughUntil ? 1 : 0, 12, frameDt);
  state.angry = approach(state.angry, now < timers.angryUntil ? 1 : 0, 10, frameDt);
  state.curious = approach(state.curious, now < timers.curiousUntil ? 1 : 0, 10, frameDt);
  state.dizzy = approach(state.dizzy, now < timers.dizzyUntil ? 1 : 0, 10, frameDt);
  if (state.dizzy > 0.05) state.dizzyPhase += frameDt * 12.5;
  state.boop = approach(state.boop, now < timers.boopUntil ? 1 : 0, 18, frameDt);
  state.puff = approach(state.puff, (timers.loudFor > 0.25 || state.angry > 0.3) ? 1 : 0, 8, frameDt);
  state.byeWave = approach(state.byeWave, now < timers.byeUntil ? 1 : 0, 10, frameDt);

  // Extra mouth opening: chewing a treat or a slow sleepy yawn
  const chewOpen = updateEating(now);
  state.eating = eat.active;
  let yawnOpen = 0;
  if (yawning) {
    const yu = (now - timers.yawnAt) / 1.9;
    yawnOpen = Math.pow(Math.sin(yu * Math.PI), 1.4) * 0.92;
  }
  state.mouthExtra = Math.max(chewOpen, yawnOpen);

  // Locked click-through: turn see-through while the cursor rests on the pet so it never hides content
  const wantFade = cfg.click_through && timers.hoverOverPet && !timers.altHeld && !timers.menuOpen && !state.dragging;
  const prevFade = timers.fade;
  timers.fade = approach(timers.fade, wantFade ? 1 : 0, 9, frameDt);
  if (Math.abs(timers.fade - prevFade) > 0.001 || (timers.fade === 0 && prevFade !== 0)) {
    const op = String(1 - 0.72 * timers.fade);
    canvas.style.opacity = op;
    bubbleLayer.style.opacity = op;
  }

  // Natural blinking
  if (now >= timers.nextBlinkAt) {
    timers.blinkStartAt = now;
    timers.nextBlinkAt = now + 2.4 + Math.random() * 3.2;
  }
  const bt = now - timers.blinkStartAt;
  state.blink = bt >= 0 && bt < 0.16 ? Math.sin((bt / 0.16) * Math.PI) : 0;

  // Ambient hardware / sleep particles
  if (!demoScene && now >= timers.nextParticleAt) {
    if (state.mode === 'sleep') {
      particles.spawn('zzz', 0.45, 1.95, 0.3, 0.12, 0.42, 0, 1.4, 0.22);
      timers.nextParticleAt = now + 1.1;
    } else if (state.hwMode === 'media') {
      particles.spawn('note', (Math.random() > 0.5 ? 1 : -1) * 0.65, 1.85, 0.2,
        (Math.random() - 0.5) * 0.25, 0.55, 0, 1.2, 0.22);
      timers.nextParticleAt = now + 1.0;
    } else if (state.hwMode === 'charging') {
      particles.spawn('bolt', 0.45, 1.55, 0.35, 0.05, 0.45, 0, 0.9, 0.18);
      timers.nextParticleAt = now + 1.8;
    } else if (state.dizzy > 0.4) {
      particles.spawn('dizzyStar', (Math.random() - 0.5) * 0.6, 2.05, 0.25,
        (Math.random() - 0.5) * 0.4, 0.25, 0, 0.85, 0.18);
      timers.nextParticleAt = now + 0.45;
    }
  }

  // Peek edge slide offset + mirror orientation
  const peekOffset = state.mode === 'peek' ? (cfg.corner === 'left' ? -0.92 : 0.92) : 0.0;
  stageGroup.position.x = approach(stageGroup.position.x, peekOffset, 8, frameDt);

  // Update props & characters
  const isBot = cfg.character === 'xiaozhi';
  desk.update(frameDt);
  for (let paw = 0; paw < pawKeys.length; paw++) {
    const key = pawKeys[paw];
    state.pawKeyActive[paw] = now < state.pawKeyUntil[paw] || Boolean(isTyping && key?.holds);
    if (!eat.active && key && state.pawKeyActive[paw]) desk.getKeyWorldPos(key, state.pawTargets[paw]);
  }
  state.mousing = usingMouse && (!state.pawKeyActive[1] || state.lbtn || state.rbtn);
  desk.getMouseTopWorld(state.mouseTopWorld);
  mic.update(!isBot ? state.listenBlend : 0, state.level, frameDt);
  if (!isBot) {
    mic.getHoldPoint(state.micHoldWorld);
  }
  state.demoScene = demoScene;
  accessories.update(state.hwMode, now, isBot);
  activeRig().update(state, frameDt, now);
  particles.update(frameDt);
  updateBubble(now, frameDt, wantListen);

  if (now > timers.badgeUntil && badgeEl.classList.contains('show')) {
    badgeEl.classList.remove('show');
  }

  renderer.render(scene, camera);
}

tick();
postHost({ type: 'ready' });
