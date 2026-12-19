/**
 * pet_app.js — 3D Desktop Pet Stage, Physics & Interactive State Machine.
 * Runs inside Windows transparent WebView2 overlay (and standalone ?demo= mode for visual inspection).
 */

import * as THREE from '../vendor/three.module.min.js';
import { PetAudio } from './pet_audio.js';
import { PetBehavior } from './pet_behavior.js';
import {
  Accessories3D,
  Desk3D,
  Firefly3D,
  ListenHalo3D,
  ParticlePool3D,
  Treat3D,
  approach,
  clamp,
  keyLegend,
  Spring1D,
  mix,
  smoothstep,
} from './pet_props.js';
import { RongrongCat3D } from './char_cat.js';
import { ShibaDog3D } from './char_shiba.js';
import { LopRabbit3D } from './char_rabbit.js';
import { AuroraPenguin3D } from './char_penguin.js';
import { XiaozhiBot3D } from './char_xiaozhi.js';
import { RedPanda3D } from './char_redpanda.js';
import { CallDuck3D } from './char_duck.js';
import { JellyGhost3D } from './char_ghost.js';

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
let pinnedStageRect = null;
function updateCameraFrame(w = window.innerWidth, h = window.innerHeight) {
  const aspect = Math.max(0.55, w / Math.max(1, h));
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
function resizeStage() {
  const w = Math.max(1, Math.round(pinnedStageRect ? pinnedStageRect.w : window.innerWidth));
  const h = Math.max(1, Math.round(pinnedStageRect ? pinnedStageRect.h : window.innerHeight));
  updateCameraFrame(w, h);
  renderer.setSize(w, h, false);
}
function applyStageRect(rect) {
  if (rect && Number.isFinite(rect.w) && Number.isFinite(rect.h) && rect.w > 0 && rect.h > 0) {
    pinnedStageRect = { x: Number(rect.x || 0), y: Number(rect.y || 0), w: Number(rect.w), h: Number(rect.h) };
    canvas.style.inset = 'auto';
    canvas.style.left = `${pinnedStageRect.x}px`;
    canvas.style.top = `${pinnedStageRect.y}px`;
    canvas.style.width = `${pinnedStageRect.w}px`;
    canvas.style.height = `${pinnedStageRect.h}px`;
  } else {
    pinnedStageRect = null;
    canvas.style.inset = '';
    canvas.style.left = '';
    canvas.style.top = '';
    canvas.style.width = '';
    canvas.style.height = '';
  }
  resizeStage();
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
const listenHalo = new ListenHalo3D();
const accessories = new Accessories3D();
const particles = new ParticlePool3D(stageGroup);
const firefly = new Firefly3D();
propsGroup.add(desk.group, listenHalo.group, accessories.tomato, accessories.lowBat, firefly.group);
const treat = new Treat3D();
scene.add(treat.group);

const rigTypes = {
  rongrong: RongrongCat3D,
  shiba: ShibaDog3D,
  rabbit: LopRabbit3D,
  penguin: AuroraPenguin3D,
  xiaozhi: XiaozhiBot3D,
  redpanda: RedPanda3D,
  duck: CallDuck3D,
  ghost: JellyGhost3D,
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
  double_click_action: 'trick', // 'trick' | 'feed' | 'peek' | 'pet'
};

const state = {
  behavior: new PetBehavior(cfg.character),
  mode: 'idle',      // 'idle' | 'listen' | 'type' | 'sleep' | 'peek'
  visible: true,
  level: 0,
  slowLevel: 0,
  typingBlend: 0,
  listenBlend: 0,
  listenPause: 0,
  listenLoud: 0,
  listenDone: 0,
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
  lift: 0, swing: 0, landing: 0, stroke: 0, nuzzle: 0, chinRub: 0,
  dragVx: 0,
  dragVy: 0,
  byeWave: 0,
  signatureTime: -1,
  trick: '',
  trickTime: -1,
  trickDur: 0,
  typingCombo: 0,
  melt: 0,
  chasePawTarget: new THREE.Vector3(),
  chaseSwat: 0,
  hwMode: 'normal', // 'normal' | 'media' | 'pomodoro' | 'low_battery' | 'charging' | 'offline'
  pawTargets: [new THREE.Vector3(-0.3, 0.14, 0.8), new THREE.Vector3(0.3, 0.14, 0.8)],
  pawKeyActive: [false, false],
  pawKeyUntil: [-9, -9],
  micHoldWorld: new THREE.Vector3(),
};

const CHARACTER_TRICKS = {
  rongrong: [
    { id: 'groom', label: '舔爪洗脸', dur: 2.6 },
    { id: 'stretch', label: '伸大懒腰', dur: 2.5 },
    { id: 'knead', label: '软萌踩奶', dur: 2.8 },
    { id: 'paw_clap', label: '招财拍拍', dur: 2.4 },
    { id: 'pounce_wiggle', label: '伏地摇屁股', dur: 2.5 },
  ],
  shiba: [
    { id: 'shake', label: '甩头抖毛', dur: 2.1 },
    { id: 'trot', label: '元气小碎步', dur: 2.4 },
    { id: 'tilt', label: '歪头杀', dur: 2.4 },
    { id: 'dig_desk', label: '疯狂刨桌', dur: 2.3 },
    { id: 'awoo_howl', label: '仰头嗷呜', dur: 2.5 },
  ],
  rabbit: [
    { id: 'peekaboo', label: '垂耳躲猫猫', dur: 2.6 },
    { id: 'ear_groom', label: '捧耳梳毛', dur: 2.5 },
    { id: 'binky', label: '开心小兔跳', dur: 2.2 },
    { id: 'ear_heli', label: '垂耳螺旋桨', dur: 2.5 },
    { id: 'shy_thump', label: '傲娇跺跺脚', dur: 2.2 },
  ],
  penguin: [
    { id: 'waddle', label: '企鹅摇摆舞', dur: 2.6 },
    { id: 'shiver', label: '抱团呼哈', dur: 2.3 },
    { id: 'belly_drum', label: '拍肚皮奏乐', dur: 2.4 },
    { id: 'belly_slide', label: '冰面滑滑梯', dur: 2.6 },
    { id: 'snow_cheer', label: '抛雪球欢呼', dur: 2.4 },
  ],
  xiaozhi: [
    { id: 'spin360', label: '悬浮转圈', dur: 2.2 },
    { id: 'dj', label: '赛博打碟', dur: 2.7 },
    { id: 'reboot', label: '呆萌重启', dur: 2.6 },
    { id: 'radar_scan', label: '雷达萌扫描', dur: 2.5 },
    { id: 'party_disco', label: '霓虹蹦迪', dur: 2.7 },
  ],
  redpanda: [
    { id: 'threat', label: '举爪卖萌', dur: 2.4 },
    { id: 'hug_tail', label: '抱大尾巴', dur: 2.6 },
    { id: 'munch_leaf', label: '啃小竹叶', dur: 2.5 },
    { id: 'somersault_sway', label: '滚圆不倒翁', dur: 2.5 },
    { id: 'paw_drum_cheer', label: '双爪打节拍', dur: 2.4 },
  ],
  duck: [
    { id: 'wag_butt', label: '扭扭小屁股', dur: 2.4 },
    { id: 'flap_hop', label: '扑腾起飞', dur: 2.0 },
    { id: 'quack_sing', label: '嘎嘎合唱', dur: 2.5 },
    { id: 'bubble_blow', label: '吹彩色泡泡', dur: 2.6 },
    { id: 'splish_splash', label: '扑通踩水花', dur: 2.4 },
  ],
  ghost: [
    { id: 'boo', label: '奶凶吓人', dur: 2.2 },
    { id: 'phase', label: '半透明隐身', dur: 2.7 },
    { id: 'orbit_spin', label: '漂浮转圈圈', dur: 2.3 },
    { id: 'hat_peek', label: '缩进帽帽躲猫猫', dur: 2.6 },
    { id: 'star_juggle', label: '抛接星月魔法', dur: 2.6 },
  ],
};

function trickMeta(charId, trickId) {
  if (trickId === 'typing_wipe') return { id: 'typing_wipe', label: '擦擦汗', dur: 1.05 };
  const list = CHARACTER_TRICKS[charId] || CHARACTER_TRICKS.rongrong;
  return list.find((item) => item.id === trickId) || list[0];
}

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
  trickId: '',
  trickAt: -99,
  trickDur: 0,
  trickIdx: 0,
  trickParticleMark: -1,
  lastTapAt: -9,
  keyBurst: [],
  peakCombo: 0,
  lastWipeAt: -99,
  nextMeltHeartAt: 0,
  nextComboParticleAt: 0,
  nextVoiceParticleAt: 0,
  fireflyAt: -99,
  fireflyDur: 3.8,
  fireflySwatted: false,
  peekUntil: -9,
  nextParticleAt: 0,
  pawTurn: 0,
  altHeld: false,
  hoverOverPet: false,
  hoverOverUi: false,
  menuOpen: false,
  singleTapTimer: null,
  wheelSaveTimer: null,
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

  // Launch flying capsule cleanly above the pet's mouth
  const startWorld = activeRig().getMouthWorld(new THREE.Vector3()).add(new THREE.Vector3(0, 0.46, 0));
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
    activeRig().triggerSquash(-0.24);
    const a = activeRig().getBubbleAnchorWorld();
    for (let i = 0; i < 2; i++) {
      particles.spawn('star', a.x + (i === 0 ? -0.26 : 0.26), a.y + 0.08, 0.42, (i === 0 ? -0.24 : 0.24), 0.52, 0, 0.9, 0.20);
    }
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
let dragOffset = { active: false };
const swing = new Spring1D(0, 1.65, 0.46);
const touch = { last: -9, x: 0, y: 0, distance: 0, direction: 0, until: -9, chin: false, reward: -9 };
let releasedAt = -9;

function pickUp() {
  if (state.dragging) return;
  dragOffset.moved = true;
  if (dragOffset.active && !dragOffset.hostDragStarted) {
    dragOffset.hostDragStarted = true;
    postHost({ type: 'drag_start' });
  }
  state.dragging = true;
  touch.until = timers.signatureAt = timers.happyUntil = timers.angryUntil = timers.curiousUntil = -9;
  timers.trickId = '';
  timers.trickAt = -99;
  timers.fireflyAt = -99;
  timers.lastActionAt = timers.now;
  eat.active = false;
  pointerTrail.length = 0;
}

function putDown() {
  if (state.dragging) {
    releasedAt = timers.now;
    timers.nextBlinkAt = timers.now + 0.075;
    timers.lastMouseAt = -99;
    timers.lastActionAt = timers.now;
    if (timers.dizzyUntil < timers.now) timers.curiousUntil = timers.now + 1.15;
  }
  state.dragging = false;
  state.dragVx = state.dragVy = 0;
  shakeDetector.reversals.length = 0;
  dragOffset.active = false;
}

function updateTouch(now, dt) {
  if (dragOffset.active && now - dragOffset.start >= 0.2) pickUp();
  if (!hasHost) state.dragVx = approach(state.dragVx, 0, 11, dt);
  state.lift = approach(state.lift, state.dragging ? 1 : 0, state.dragging ? 11 : 16, dt);
  state.swing = swing.step(clamp(-state.dragVx * 0.048, -0.32, 0.32), dt);
  const age = now - releasedAt;
  state.landing = !state.dragging && age < 0.58 ? Math.sin(age * 15) * Math.exp(-age * 5) : 0;
  const petting = now < touch.until && !state.dragging && !state.privacy && !eat.active;
  state.stroke = approach(state.stroke, petting ? 1 : 0, petting ? 10 : 5, dt);
  state.nuzzle = approach(state.nuzzle, petting ? touch.direction : 0, 8, dt);
  state.chinRub = approach(state.chinRub, petting && touch.chin ? 1 : 0, 8, dt);
}

function raycastPet(nx, ny) {
  ptrNdc.set(nx * 2 - 1, -(ny * 2 - 1));
  raycaster.setFromCamera(ptrNdc, camera);
  const rig = activeRig();
  const hits = raycaster.intersectObjects(rig.hitMeshes, false);
  if (!hits.length) return null;
  const isObjVisible = (o) => {
    let cur = o;
    while (cur && cur !== rig.root) {
      if (!cur.visible) return false;
      cur = cur.parent;
    }
    return true;
  };
  // Prefer specific sub-zones (nose, head_prop, charm, belly, tail, chin) over general head/body
  const priority = { nose: 5, head_prop: 4, charm: 4, belly: 3, tail: 3, chin: 3, head: 2, body: 1 };
  let best = null;
  let bestP = -1;
  for (const h of hits) {
    if (!isObjVisible(h.object)) continue;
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
  state.behavior.remember('tease', timers.now);
  timers.angryUntil = timers.now + dur;
  state.puff = 1.0;
  activeRig().triggerSquash(-0.48);
  audio.wakeGrumpy();
  particles.spawn('anger', 0.48, 1.98, 0.35, 0.08, 0.25, 0, 1.1, 0.26);
}

function triggerDizzy(dur = 3.4) {
  state.behavior.remember('tease', timers.now);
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
  redpanda: { kind: 'gummy', name: '苹果脆片' },
  duck: { kind: 'fish', name: '小鱼脆饼' },
  ghost: { kind: 'gummy', name: '星星糖果' },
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
    state.behavior.remember('treat', now);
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
    // Support long snacks from below so the ends clear the paws as they turn.
    const kind = treatInfo().kind;
    const support = kind === 'fish' || kind === 'bone';
    const gripY = hy - (support ? 0.107 : 0.06);
    const gripZ = hz - (support ? 0.113 : 0.02);
    state.pawTargets[0].set(hx - span, gripY, gripZ);
    state.pawTargets[1].set(hx + span, gripY, gripZ);
    state.pawKeyUntil[0] = now + 0.08;
    state.pawKeyUntil[1] = now + 0.08;
  }
  treat.group.rotation.set(0.25, Math.sin(e * 3.0) * 0.25, eat.spin + (1 - u) * 2.6);

  return m;
}

function startTrick(trickId, silentBadge = false) {
  const info = trickMeta(cfg.character, trickId);
  timers.signatureAt = -9;
  timers.fireflyAt = -99;
  timers.happyUntil = timers.angryUntil = timers.boopUntil = timers.dizzyUntil = -9;
  timers.trickId = info.id;
  timers.trickDur = info.dur;
  timers.trickAt = timers.now;
  timers.trickParticleMark = -1;
  timers.lastActionAt = timers.now;
  if (info.id === 'paw_clap') audio.bellDing();
  else if (info.id === 'binky' || info.id === 'spin360' || info.id === 'pounce_wiggle') audio.whoosh();
  else if (info.id === 'dig_desk' || info.id === 'shy_thump') audio.drumTap();
  else if (info.id === 'awoo_howl') audio.howl();
  else if (info.id === 'ear_heli' || info.id === 'hat_peek' || info.id === 'star_juggle') audio.magicTwinkle();
  else if (info.id === 'belly_slide') audio.slideWhoosh();
  else if (info.id === 'snow_cheer' || info.id === 'party_disco' || info.id === 'paw_drum_cheer') audio.fanfare();
  else if (info.id === 'radar_scan') audio.scanBeep();
  else if (info.id === 'somersault_sway') audio.boing();
  else if (info.id === 'bubble_blow' || info.id === 'splish_splash') audio.bubblePop();
  else if (info.id === 'reboot') audio.boop();
  else if (info.id === 'typing_wipe') audio.chirp();
  else audio.chirp();
  if (!silentBadge && !demoScene) {
    showBadge(`${getPetDisplayName()} · ${info.label}`, 1.8);
  }
}

function startFireflyChase() {
  timers.signatureAt = -9;
  timers.trickId = '';
  timers.trickAt = -99;
  timers.fireflyAt = timers.now;
  timers.fireflySwatted = false;
  timers.lastActionAt = timers.now;
  audio.chirp();
}

function triggerIdleFidget(now) {
  const roll = Math.random();
  if (roll < 0.65) {
    const list = CHARACTER_TRICKS[cfg.character] || CHARACTER_TRICKS.rongrong;
    const picked = list[Math.floor(Math.random() * list.length)];
    startTrick(picked.id, true);
    return;
  }
  if (roll < 0.90) {
    startFireflyChase();
    return;
  }
  timers.curiousUntil = now + 2.4;
  activeRig().triggerNod(0.32);
  audio.chirp();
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
      particles.spawn(pKind, m.x + (i - 1) * 0.34, Math.min(m.y + 0.56, 1.91) + (i === 1 ? 0.12 : 0), 0.35,
        (i - 1) * 0.16, 0.11, 0, 1.4, 0.20);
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
  } else if (action === 'trick') {
    const list = CHARACTER_TRICKS[cfg.character] || CHARACTER_TRICKS.rongrong;
    const pick = list[timers.trickIdx % list.length];
    timers.trickIdx++;
    startTrick(pick.id);
  } else if (action === 'firefly') {
    startFireflyChase();
  } else if (action === 'flick_peek') {
    showBadge('贴边躲好啦~ 鼠标划过来叫我', 2.2);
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
  if (!state.dragging && t > touch.until && pointerTrail.length >= 4) {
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
  if (!state.privacy && !state.dragging && !timers.menuOpen) {
    state.behavior.pointer(t, (nx - 0.5) * innerWidth / innerHeight, ny - 0.34);
  }
  const hit = inWin ? raycastPet(nx, ny) : null;
  const overPet = Boolean(hit);

  if (overPet !== timers.hoverOverPet) {
    timers.hoverOverPet = overPet;
    syncHitThrough();
    if (overPet && !demoScene && !badgeEl.classList.contains('show')) {
      showBadge(getPetDisplayName(), 1.2);
    }
  }

  // Contextual cursor feedback so interactive zones are immediately discoverable
  if (state.dragging) canvas.style.cursor = 'grabbing';
  else if (!hit) canvas.style.cursor = 'default';
  else if (['head_prop', 'charm', 'nose', 'belly', 'tail'].includes(hit.zone)) canvas.style.cursor = 'pointer';
  else canvas.style.cursor = 'grab';

  if (!hit || !['head', 'chin', 'head_prop'].includes(hit.zone) || dragOffset.active || state.dragging ||
      state.privacy || timers.menuOpen || eat.active || state.signatureTime >= 0 || state.trickTime >= 0 || state.lbtn) {
    touch.last = -9;
    return;
  }
  // Measure travel relative to the pet's height, including slow and vertical strokes.
  const dx = (nx - touch.x) * innerWidth / innerHeight;
  const distance = Math.hypot(dx, ny - touch.y);
  if (t - touch.last > 0.24 || distance > 0.16) touch.distance = 0;
  else if (distance > 0.0005) {
    touch.distance += distance;
    if (touch.distance >= 0.055) {
      touch.until = t + 0.46;
      touch.chin = hit.zone === 'chin';
      touch.direction = clamp((nx - 0.5) * innerWidth / innerHeight * 6, -1, 1);
      state.behavior.stroke(t, touch.direction, distance / Math.max(0.016, t - touch.last));
      timers.lastActionAt = t;
      timers.angryUntil = -9;
      if (touch.distance > 0.24 && t - touch.reward > 2.4) {
        touch.distance = 0;
        touch.reward = t;
        triggerHappy(1.4, true);
        audio.purr();
      }
    }
  }
  touch.x = nx;
  touch.y = ny;
  touch.last = t;
}

function syncHitThrough() {
  const interactive = timers.menuOpen || ((timers.hoverOverPet || timers.hoverOverUi) && (!cfg.click_through || timers.altHeld));
  postHost({ type: 'hit', over: interactive });
}

function feedNow() {
  const tInfo = treatInfo();
  const tCount = Math.max(0, Number(cfg.treats || 0));
  if (eat.active) {
    showBadge(`${getPetDisplayName()} 还在吃呢~`);
    return false;
  }
  if (tCount > 0) {
    if (hasHost) postHost({ type: 'feed' });
    else {
      cfg.treats = tCount - 1;
      startEating(timers.now);
    }
    return true;
  }
  showBadge(`再敲 ${timers.treatLeft} 下键盘就能攒到${tInfo.name}`, 2.6);
  return false;
}

function playNextTrick() {
  const list = CHARACTER_TRICKS[cfg.character] || CHARACTER_TRICKS.rongrong;
  const pick = list[timers.trickIdx % list.length];
  timers.trickIdx++;
  startTrick(pick.id);
  audio.boing();
  const m = activeRig().getMouthWorld();
  for (let i = 0; i < 3; i++) {
    particles.spawn(cfg.character === 'xiaozhi' ? 'heart' : 'star', m.x + (i - 1) * 0.28, m.y + 0.55, 0.38,
      (i - 1) * 0.22, 0.45, 0, 1.0, 0.18);
  }
}

function runDoubleClickAction() {
  const act = cfg.double_click_action || 'trick';
  if (act === 'feed') feedNow();
  else if (act === 'peek') {
    const next = cfg.display_mode === 'peek' ? 'always' : 'peek';
    applyConfigPatch({ display_mode: next }, true);
    showBadge(next === 'peek' ? '贴边躲好啦~ 鼠标划过来叫我' : `${getPetDisplayName()} 回来啦~`, 1.8);
  } else if (act === 'pet') {
    audio.purr();
    triggerHappy(2.4, true);
    showBadge(`${getPetDisplayName()} 好开心~`, 1.6);
  } else {
    playNextTrick();
  }
}

function handleSingleZoneTap(z) {
  if (z === 'head_prop') {
    activeRig().pokeHeadProp?.();
    audio.boing();
    const m = activeRig().getMouthWorld();
    for (let i = 0; i < 3; i++) {
      particles.spawn(cfg.character === 'xiaozhi' ? 'bolt' : 'glint', m.x + (i - 1) * 0.20, m.y + 0.65, 0.35,
        (i - 1) * 0.22, 0.35, 0, 0.85, 0.16);
    }
    const msgMap = {
      rongrong: '小橘子晃悠悠~',
      shiba: '头饰摇一摇~',
      rabbit: '草莓差点滚下去!',
      penguin: '帽子稳稳顶住~',
      xiaozhi: '信号接收满格!',
      redpanda: '小配饰晃悠悠~',
      duck: '头顶稳稳当当!',
      ghost: '魔法帽飞走啦~',
    };
    showBadge(msgMap[cfg.character] || '头饰晃悠悠~', 1.6);
  } else if (z === 'charm') {
    activeRig().pokeCharm?.();
    audio.bellDing();
    const m = activeRig().getMouthWorld();
    for (let i = 0; i < 2; i++) {
      particles.spawn('glint', m.x + (i - 0.5) * 0.24, m.y - 0.18, 0.45,
        (i - 0.5) * 0.28, 0.26, 0, 0.8, 0.15);
    }
  } else if (z === 'nose') triggerBoop();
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
      canvas.setPointerCapture(ev.pointerId);
      dragOffset = {
        active: true, start: timers.now, downX: ev.clientX, downY: ev.clientY,
        moved: false, hostDragStarted: false, zone: hit.zone,
      };
    }
  }
});

window.addEventListener('pointermove', (ev) => {
  if (dragOffset.active) {
    if (Math.hypot(ev.clientX - dragOffset.downX, ev.clientY - dragOffset.downY) > 11) {
      pickUp();
      if (!hasHost) state.dragVx = ev.movementX * 0.3;
    }
    return;
  }
  if (!hasHost) {
    timers.lastActionAt = timers.now;
    const nx = ev.clientX / Math.max(1, window.innerWidth);
    const ny = ev.clientY / Math.max(1, window.innerHeight);
    handlePointerSample(nx, ny, nx, ny);
  }
});

window.addEventListener('pointerup', () => {
  if (dragOffset.active && !dragOffset.moved) {
    const z = dragOffset.zone;
    const now = timers.now;
    timers.lastActionAt = now;
    if (now - timers.lastTapAt < 0.34) {
      timers.lastTapAt = -9;
      if (timers.singleTapTimer) {
        clearTimeout(timers.singleTapTimer);
        timers.singleTapTimer = null;
      }
      runDoubleClickAction();
    } else {
      timers.lastTapAt = now;
      if (timers.singleTapTimer) clearTimeout(timers.singleTapTimer);
      timers.singleTapTimer = setTimeout(() => {
        timers.singleTapTimer = null;
        handleSingleZoneTap(z);
      }, 210);
    }
  }
  putDown();
});
window.addEventListener('pointercancel', putDown);
window.addEventListener('blur', putDown);

// Ctrl + Wheel / Alt + Wheel direct scaling right on the desktop pet
window.addEventListener('wheel', (ev) => {
  if (!(ev.ctrlKey || ev.altKey) || timers.menuOpen || (!timers.hoverOverPet && hasHost)) return;
  ev.preventDefault();
  const delta = ev.deltaY < 0 ? 0.05 : -0.05;
  const nextScale = Math.round(clamp((Number(cfg.scale) || 1.0) + delta, 0.70, 1.40) * 100) / 100;
  if (nextScale !== cfg.scale) {
    cfg.scale = nextScale;
    showBadge(`大小 ${Math.round(nextScale * 100)}%`, 1.1);
    if (timers.wheelSaveTimer) clearTimeout(timers.wheelSaveTimer);
    timers.wheelSaveTimer = setTimeout(() => {
      timers.wheelSaveTimer = null;
      applyConfigPatch({ scale: cfg.scale }, true);
    }, 220);
  } else {
    showBadge(`大小 ${Math.round(nextScale * 100)}%`, 0.9);
  }
}, { passive: false });

// Direct-click floating treat bubble
const treatBubble = document.getElementById('treatBubble');
if (treatBubble) {
  treatBubble.addEventListener('pointerenter', () => {
    timers.hoverOverUi = true;
    syncHitThrough();
  });
  treatBubble.addEventListener('pointerleave', () => {
    timers.hoverOverUi = false;
    syncHitThrough();
  });
  treatBubble.addEventListener('click', (ev) => {
    ev.stopPropagation();
    audio.unlock();
    feedNow();
  });
}

// ------------------------------------------------------------------ Context Menu
const ctxMenu = document.getElementById('ctxMenu');
const MENU_THEMES = {
  rongrong: { accent: '#D97736', soft: 'rgba(217,119,54,0.14)', glow: 'rgba(253,232,211,0.58)', paper: '#DFECE6', treat: '🐟', skins: { calico: '#E58C4E', ginger: '#F0A354', blue: '#8FA6BA', ragdoll: '#C9B7A7' } },
  shiba:    { accent: '#C87A2A', soft: 'rgba(200,122,42,0.14)', glow: 'rgba(252,236,210,0.58)', paper: '#F1E1C8', treat: '🦴', skins: { red: '#D9863B', black: '#3C3836', cream: '#EED9B5', sesame: '#9B7F62' } },
  rabbit:   { accent: '#D4728C', soft: 'rgba(212,114,140,0.14)', glow: 'rgba(252,228,236,0.58)', paper: '#EDE2DC', treat: '🍬', skins: { cream: '#F3EAE0', cocoa: '#A77B5B', mist: '#B4BCC8', peach: '#F2B5BD' } },
  penguin:  { accent: '#3B6FD8', soft: 'rgba(59,111,216,0.14)', glow: 'rgba(220,232,252,0.58)', paper: '#DDE3EF', treat: '🐟', skins: { midnight: '#3A4D6F', ice: '#7EAEE0', plum: '#8E8A98', silver: '#4B5563' } },
  xiaozhi:  { accent: '#0EA5A8', soft: 'rgba(14,165,168,0.14)', glow: 'rgba(212,243,244,0.56)', paper: '#D2E2ED', treat: '🔋', skins: { cyber: '#1F2A33', snow: '#E2E8F0', amber: '#D99B2B', sakura: '#E896B5' } },
  redpanda: { accent: '#C95B32', soft: 'rgba(201,91,50,0.14)', glow: 'rgba(252,226,212,0.58)', paper: '#F2DFD2', treat: '🍬', skins: { maple: '#C95B32', cream: '#D99B62', matcha: '#6E9B6C', berry: '#8B4E4B' } },
  duck:     { accent: '#D99616', soft: 'rgba(217,150,22,0.15)', glow: 'rgba(254,243,199,0.62)', paper: '#F3EBD4', treat: '🐟', skins: { snow: '#F6F1E3', butter: '#F7D454', peach: '#F6BDAD', mallard: '#4C9A7F' } },
  ghost:    { accent: '#7C67DC', soft: 'rgba(124,103,220,0.15)', glow: 'rgba(236,232,255,0.60)', paper: '#E1DFF3', treat: '🍬', skins: { milk: '#E7ECF5', taro: '#B6A3E6', soda: '#83D4CF', peach: '#F5B8C6' } },
};
const DBL_LABELS = { trick: '小表演', feed: '喂零食', peek: '贴边', pet: '摸摸头' };

function closeCtxMenu(notifyHost = true) {
  if (timers.menuOpen) {
    timers.menuOpen = false;
    ctxMenu.classList.remove('open');
    applyStageRect(null);
    if (notifyHost) postHost({ type: 'menu', open: false });
    syncHitThrough();
  }
}

function fitCtxMenu(anchorX, anchorY) {
  ctxMenu.style.setProperty('--menu-fit', '1');
  const natW = ctxMenu.offsetWidth || 376;
  const natH = ctxMenu.offsetHeight || 372;
  const pad = (window.innerWidth >= natW + 32 && window.innerHeight >= natH + 32) ? 24 : 12;
  const fit = Math.min(1, Math.max(0.55, Math.min((window.innerWidth - pad * 2) / natW, (window.innerHeight - pad * 2) / natH)));
  ctxMenu.style.setProperty('--menu-fit', fit < 0.995 ? fit.toFixed(3) : '1');
  const mw = natW * fit;
  const mh = natH * fit;
  const nearFit = window.innerWidth <= mw + pad * 2 + 80 || window.innerHeight <= mh + pad * 2 + 80;
  if (nearFit) {
    ctxMenu.style.left = `${Math.max(pad, Math.round((window.innerWidth - mw) * 0.5))}px`;
    ctxMenu.style.top = `${Math.max(pad, Math.round((window.innerHeight - mh) * 0.5))}px`;
  } else {
    ctxMenu.style.left = `${Math.round(clamp(anchorX, pad, Math.max(pad, window.innerWidth - mw - pad)))}px`;
    ctxMenu.style.top = `${Math.round(clamp(anchorY - mh * 0.5, pad, Math.max(pad, window.innerHeight - mh - pad)))}px`;
  }
}

function buildCtxMenu() {
  const modeLabel = cfg.display_mode === 'always' ? '常驻' : cfg.display_mode === 'peek' ? '贴边' : '仅互动';
  const curName = getPetDisplayName();
  const meta = CHARACTER_META[cfg.character] || CHARACTER_META.rongrong;
  const theme = MENU_THEMES[cfg.character] || MENU_THEMES.rongrong;
  const curSkin = getActiveSkin();
  const tInfo = treatInfo();
  const tCount = Math.max(0, Number(cfg.treats || 0));
  const dblLabel = DBL_LABELS[cfg.double_click_action || 'trick'] || '小表演';
  const colMax = Math.max(1, CHARACTER_ORDER.length - 1);

  ctxMenu.style.setProperty('--m-accent', theme.accent);
  ctxMenu.style.setProperty('--m-soft', theme.soft);
  ctxMenu.style.setProperty('--m-glow', theme.glow);

  const charBtns = CHARACTER_ORDER.map((id, col) => {
    const m = CHARACTER_META[id];
    const th = MENU_THEMES[id] || MENU_THEMES.rongrong;
    const sk = getActiveSkin(id);
    const row = Math.max(0, m.skins.findIndex((s) => s.id === sk));
    const nm = (cfg.pet_names && cfg.pet_names[id]) || m.defaultName;
    return `<button class="menu-char-btn${id === cfg.character ? ' active' : ''}" data-char="${id}" title="${nm} · ${m.role}">
      <span class="menu-char-pic" style="--mp-bg:${th.paper};--mp-x:${(col * 100) / colMax}%;--mp-y:${(row * 100) / 3}%;"></span>
      <span>${nm.slice(0, 3)}</span>
    </button>`;
  }).join('');

  const skinBtns = meta.skins.map((s) => {
    const dot = theme.skins[s.id] || theme.accent;
    return `<button class="menu-skin-btn${s.id === curSkin ? ' active' : ''}" data-skin="${s.id}" title="${s.label}"><span class="skin-dot" style="background:${dot}"></span><span>${s.label}</span></button>`;
  }).join('');

  ctxMenu.innerHTML = `
    <div class="menu-header">
      <span class="menu-title-badge">
        <span class="menu-title-dot"></span>
        <span id="menuPetName">${curName}</span>
        <span class="menu-title-role">${meta.role}</span>
      </span>
      <button class="menu-close-btn" data-act="close_menu" title="关闭菜单（右键 / Esc / 点击外部）" aria-label="关闭菜单">✕</button>
    </div>
    <div class="menu-quick-bar">
      <button class="menu-qbtn${tCount > 0 ? ' has-dot' : ''}" data-act="feed" title="${tCount > 0 ? `喂${tInfo.name}（剩 ${tCount}）` : `再敲 ${timers.treatLeft} 键攒零食`}">
        <span class="q-ico">${theme.treat}</span><span>${tCount > 0 ? `×${tCount}` : '喂食'}</span>
      </button>
      <button class="menu-qbtn" data-act="play_trick" title="播放专属小表演">
        <span class="q-ico">✨</span><span>表演</span>
      </button>
      <button class="menu-qbtn" data-act="chase_fly" title="逗小萤火虫">
        <span class="q-ico">✦</span><span>萤火</span>
      </button>
      <button class="menu-qbtn" data-act="nap_now" title="让它打个盹">
        <span class="q-ico">🌙</span><span>打盹</span>
      </button>
      <button class="menu-qbtn${cfg.sound ? '' : ' muted'}" data-act="toggle_sound" title="开关互动音效">
        <span class="q-ico">${cfg.sound ? '🔊' : '🔇'}</span><span>${cfg.sound ? '音效' : '静音'}</span>
      </button>
    </div>
    <div class="menu-sep"></div>
    <div class="menu-char-grid">${charBtns}</div>
    <div class="menu-skin-row">${skinBtns}</div>
    <div class="menu-sep"></div>
    <div class="menu-param-grid">
      <button class="menu-chip" data-act="cycle_mode" title="切换出现方式">
        <span>显示</span><span class="menu-tag">${modeLabel}</span>
      </button>
      <button class="menu-chip" data-act="cycle_dbl" title="切换双击快捷动作">
        <span>双击</span><span class="menu-tag">${dblLabel}</span>
      </button>
      <button class="menu-chip${cfg.click_through ? ' on' : ''}" data-act="toggle_ct" title="锁定鼠标穿透（按住 Alt 可拖动）">
        <span>穿透</span><span class="menu-tag">${cfg.click_through ? '已开' : '关'}</span>
      </button>
      <button class="menu-chip" data-act="open_settings" title="打开 Studio 桌面宠物完整设置">
        <span>设置</span><span class="menu-tag">完整 ↗</span>
      </button>
    </div>
    <div class="menu-split">
      <button class="menu-item" data-act="reset_pos"><span>↺ 回角落</span></button>
      <button class="menu-item" data-act="hide_pet"><span>隐藏</span></button>
    </div>
  `;

  ctxMenu.querySelectorAll('.menu-char-btn').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      const targetChar = btn.dataset.char;
      if (targetChar && targetChar !== cfg.character) {
        applyConfigPatch({ character: targetChar }, true);
        audio.switchPop();
      }
      buildCtxMenu();
    });
  });

  ctxMenu.querySelectorAll('.menu-skin-btn').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      const sk = btn.dataset.skin;
      if (sk && sk !== getActiveSkin()) {
        applyConfigPatch({ skin: sk }, true);
        audio.switchPop();
      }
      buildCtxMenu();
    });
  });

  ctxMenu.querySelectorAll('[data-act]').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      const act = btn.dataset.act;
      if (act === 'cycle_mode') {
        const order = ['always', 'peek', 'smart'];
        const next = order[(order.indexOf(cfg.display_mode) + 1) % order.length];
        applyConfigPatch({ display_mode: next }, true);
      } else if (act === 'cycle_dbl') {
        const order = ['trick', 'feed', 'peek', 'pet'];
        const next = order[(order.indexOf(cfg.double_click_action || 'trick') + 1) % order.length];
        applyConfigPatch({ double_click_action: next }, true);
        showBadge(`双击动作：${DBL_LABELS[next]}`, 1.5);
      } else if (act === 'play_trick') {
        playNextTrick();
      } else if (act === 'chase_fly') {
        startFireflyChase();
      } else if (act === 'feed') {
        feedNow();
      } else if (act === 'nap_now') {
        triggerAction('sleep');
      } else if (act === 'toggle_sound') {
        applyConfigPatch({ sound: !cfg.sound }, true);
      } else if (act === 'toggle_ct') {
        applyConfigPatch({ click_through: !cfg.click_through }, true);
      } else if (act === 'open_settings') {
        postHost({ type: 'open_settings' });
        showBadge('已打开 Studio 设置', 1.4);
      } else if (act === 'reset_pos') {
        postHost({ type: 'action', patch: { custom_pos: null } });
      } else if (act === 'close_menu') {
        // Closed below
      } else if (act === 'hide_pet') {
        applyConfigPatch({ enabled: false }, true);
      }
      closeCtxMenu();
    });
  });

  if (timers.menuOpen && timers.menuAnchor) {
    fitCtxMenu(timers.menuAnchor.x, timers.menuAnchor.y);
  }
}

window.addEventListener('contextmenu', (ev) => {
  ev.preventDefault();
  audio.unlock();
  if (timers.menuOpen) {
    closeCtxMenu();
    return;
  }
  timers.menuAnchor = { x: ev.clientX, y: ev.clientY };
  buildCtxMenu();
  timers.menuOpen = true;
  ctxMenu.classList.add('open');
  fitCtxMenu(ev.clientX, ev.clientY);
  postHost({ type: 'menu', open: true });
  syncHitThrough();
});

window.addEventListener('pointerdown', (ev) => {
  if (timers.menuOpen && ev.button !== 2 && !ctxMenu.contains(ev.target)) {
    closeCtxMenu();
  }
});

window.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape' && timers.menuOpen) {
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
    state.behavior = new PetBehavior(cfg.character);
    timers.lastActionAt = timers.now;
    touch.last = touch.until = timers.happyUntil = timers.angryUntil = timers.dizzyUntil = -9;
    touch.distance = 0;
    if (rigs.has(prevChar)) rigs.get(prevChar).root.visible = false;
    activeRig().root.visible = true;
    timers.signatureAt = -9;
    timers.trickId = '';
    timers.trickAt = -99;
    timers.fireflyAt = -99;
    timers.keyBurst.length = 0;
    timers.peakCombo = 0;
    attachAccessoriesToActive();
desk.setTheme(cfg.character, getActiveSkin());
    activeRig().triggerSquash(-0.36);
    activeRig().triggerNod(0.28);
    const greetMap = {
      rongrong: `${curName}：呼噜~`,
      shiba: `${curName}：汪！来啦`,
      rabbit: `${curName}：软绵绵报到`,
      penguin: `${curName}：拍拍小翅~`,
      xiaozhi: `${curName}：在线待命`,
      redpanda: `${curName}：举爪卖萌！`,
      duck: `${curName}：嘎嘎~`,
      ghost: `${curName}：浮上来啦`,
    };
    showBadge(greetMap[cfg.character] || `已切换：${curName}`, 1.8);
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
  timers.trickId = '';
  timers.trickAt = -99;
  timers.fireflyAt = -99;
  timers.lastKeyAt = timers.now;
  timers.lastActionAt = timers.now;
  timers.keyBurst.push(timers.now);
  while (timers.keyBurst.length && timers.now - timers.keyBurst[0] > 3.0) timers.keyBurst.shift();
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
  const t = performance.now() / 1000;
  timers.now = t;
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
    if (!msg.active) {
      if (state.dragging || dragOffset.moved) putDown();
      return;
    }
    if (!dragOffset.active || Math.hypot(msg.vx || 0, msg.vy || 0) > 0.6) pickUp();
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
  } else if (msg.type === 'menu_bounds') {
    if (msg.open && msg.petRect && timers.menuOpen) {
      applyStageRect(msg.petRect);
      fitCtxMenu(window.innerWidth * 0.5, window.innerHeight * 0.5);
    } else if (!msg.open) {
      applyStageRect(null);
    }
  } else if (msg.type === 'close_menu') {
    closeCtxMenu(false);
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
const demoPhase = params.get('phase') || '';
const demoChar = params.get('char');
const demoSkin = params.get('skin');
const demoName = params.get('name');
const demoT = parseFloat(params.get('t') ?? ''); // freeze a timed demo (eat / yawn) at t seconds
if (CHARACTER_ORDER.includes(demoChar)) {
  if (rigs.has(cfg.character)) rigs.get(cfg.character).root.visible = false;
  cfg.character = demoChar;
  state.behavior = new PetBehavior(cfg.character);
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
    if (demoPhase === 'done') {
      timers.lastVoiceAt = -99;
      state.targetLevel = 0.0;
      state.level = 0.0;
      state.listenBlend = 0.35;
      state.listenDone = 1;
      state.happy = 1;
      timers.happyUntil = timers.now + 99;
      particles.spawn('star', -0.44, 2.04, 0.38, 0, 0.02, 0, 99, 0.22, 0.3);
      particles.spawn('star', 0.44, 2.12, 0.38, 0, 0.02, 0, 99, 0.20, 0.3);
    } else if (demoPhase === 'pause') {
      timers.lastVoiceAt = timers.now + 99;
      state.targetLevel = 0.04;
      state.level = 0.04;
      state.listenBlend = 1;
      state.listenPause = 1;
    } else if (demoPhase === 'loud') {
      timers.lastVoiceAt = timers.now + 99;
      state.targetLevel = 0.94;
      state.level = 0.94;
      state.listenBlend = 1;
      state.listenLoud = 1;
      particles.spawn('note', -0.52, 1.98, 0.38, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('glint', 0.50, 2.08, 0.38, 0, 0.02, 0, 99, 0.22, 0.3);
    } else {
      timers.lastVoiceAt = timers.now + 99;
      state.targetLevel = 0.55;
      state.level = 0.55;
      state.listenBlend = 1;
    }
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
  } else if (demoScene === 'trick') {
    const info = trickMeta(cfg.character, params.get('trick'));
    const freezeT = Number.isFinite(demoT) ? demoT : info.dur * 0.45;
    timers.trickId = info.id;
    timers.trickDur = info.dur;
    timers.trickAt = timers.now - freezeT;
    if (info.id === 'shake') {
      particles.spawn('drop', -0.62, 1.72, 0.28, 0, 0.02, 0, 99, 0.22, 0.3);
      particles.spawn('drop', 0.62, 1.78, 0.28, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'typing_wipe') {
      particles.spawn('sweat', 0.48, 1.84, 0.36, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'shiver') {
      particles.spawn('frost', 0.18, 1.38, 0.64, 0, 0.02, 0, 99, 0.20, 0.3);
    } else if (info.id === 'belly_drum' || info.id === 'dj') {
      particles.spawn('note', -0.58, 1.88, 0.3, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('note', 0.58, 1.96, 0.3, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'knead' || info.id === 'binky') {
      particles.spawn('heart', -0.45, 1.95, 0.35, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('heart', 0.45, 2.04, 0.35, 0, 0.02, 0, 99, 0.20, 0.3);
    } else if (info.id === 'peekaboo' || info.id === 'spin360') {
      particles.spawn('star', -0.48, 1.98, 0.35, 0, 0.02, 0, 99, 0.22, 0.3);
      particles.spawn('star', 0.48, 2.04, 0.35, 0, 0.02, 0, 99, 0.20, 0.3);
    } else if (info.id === 'paw_clap' || info.id === 'party_disco' || info.id === 'paw_drum_cheer') {
      particles.spawn('confetti', -0.54, 1.94, 0.35, 0, 0.02, 0, 99, 0.26, 0.3);
      particles.spawn('confetti', 0.56, 2.02, 0.35, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn(info.id === 'party_disco' ? 'note' : 'star', 0.0, 2.18, 0.35, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'pounce_wiggle') {
      particles.spawn('spark', -0.56, 1.56, 0.38, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('star', 0.52, 1.98, 0.35, 0, 0.02, 0, 99, 0.24, 0.3);
    } else if (info.id === 'dig_desk') {
      particles.spawn('crumb', -0.34, 0.68, 0.74, 0, 0.02, 0, 99, 0.16, 0.3);
      particles.spawn('crumb', 0.30, 0.76, 0.74, 0, 0.02, 0, 99, 0.15, 0.3);
      particles.spawn('spark', 0.02, 0.74, 0.76, 0, 0.02, 0, 99, 0.24, 0.3);
    } else if (info.id === 'awoo_howl') {
      particles.spawn('note', -0.38, 2.06, 0.35, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('heart', 0.36, 2.16, 0.35, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'ear_heli' || info.id === 'star_juggle') {
      particles.spawn('glint', -0.58, 1.92, 0.38, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('star', 0.56, 2.04, 0.38, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'shy_thump') {
      particles.spawn('anger', 0.50, 1.96, 0.36, 0, 0.02, 0, 99, 0.26, 0.3);
      particles.spawn('spark', -0.36, 0.26, 0.52, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'belly_slide') {
      particles.spawn('frost', -0.56, 0.88, 0.30, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('spark', 0.54, 0.66, 0.34, 0, 0.02, 0, 99, 0.24, 0.3);
    } else if (info.id === 'snow_cheer') {
      particles.spawn('snowball', -0.46, 2.04, 0.38, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('frost', 0.48, 1.98, 0.38, 0, 0.02, 0, 99, 0.22, 0.3);
      particles.spawn('star', 0.0, 2.22, 0.36, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'radar_scan') {
      particles.spawn('glint', -0.72, 1.24, 0.48, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('spark', 0.72, 1.28, 0.48, 0, 0.02, 0, 99, 0.24, 0.3);
    } else if (info.id === 'somersault_sway') {
      particles.spawn('heart', -0.52, 1.92, 0.36, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('star', 0.50, 2.00, 0.36, 0, 0.02, 0, 99, 0.22, 0.3);
    } else if (info.id === 'bubble_blow') {
      particles.spawn('bubble', 0.22, 1.48, 0.62, 0, 0.02, 0, 99, 0.20, 0.3);
      particles.spawn('bubble', 0.40, 1.72, 0.58, 0, 0.02, 0, 99, 0.26, 0.3);
      particles.spawn('bubble', 0.52, 1.96, 0.52, 0, 0.02, 0, 99, 0.18, 0.3);
    } else if (info.id === 'splish_splash') {
      particles.spawn('drop', -0.62, 0.74, 0.46, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('drop', 0.62, 0.82, 0.46, 0, 0.02, 0, 99, 0.24, 0.3);
      particles.spawn('bubble', -0.48, 1.12, 0.48, 0, 0.02, 0, 99, 0.20, 0.3);
    } else if (info.id === 'hat_peek') {
      particles.spawn('star', -0.44, 2.08, 0.36, 0, 0.02, 0, 99, 0.22, 0.3);
      particles.spawn('confetti', 0.42, 2.12, 0.36, 0, 0.02, 0, 99, 0.24, 0.3);
    }
  } else if (demoScene === 'chase_fly') {
    timers.fireflyAt = timers.now - (Number.isFinite(demoT) ? demoT : 1.96);
    particles.spawn('glint', 0.62, 1.52, 0.68, 0, 0.02, 0, 99, 0.20, 0.3);
  } else if (demoScene === 'flow') {
    timers.lastKeyAt = timers.now + 99;
    state.typingBlend = 1;
    state.typingCombo = 1;
    const kF = desk.setKeyDown(0x46, true);
    const kJ = desk.setKeyDown(0x4A, true);
    pawKeys[kF.side] = kF;
    pawKeys[kJ.side] = kJ;
    state.pawTargets[kF.side].copy(desk.getKeyWorldPos(kF));
    state.pawTargets[kJ.side].copy(desk.getKeyWorldPos(kJ));
    state.pawKeyUntil[0] = timers.now + 99;
    state.pawKeyUntil[1] = timers.now + 99;
    particles.spawn('sweat', 0.60, 1.76, 0.32, 0, 0.02, 0, 99, 0.20, 0.3);
    particles.spawn('spark', 0.0, 0.32, 0.85, 0, 0.02, 0, 99, 0.26, 0.3);
  } else if (demoScene === 'melt') {
    touch.until = timers.now + 99;
    state.stroke = 1;
    state.melt = 1;
    state.happy = 1;
    particles.spawn('heart', -0.44, 1.88, 0.35, 0, 0.02, 0, 99, 0.24, 0.3);
    particles.spawn('heart', 0.44, 1.98, 0.35, 0, 0.02, 0, 99, 0.22, 0.3);
  } else if (demoScene === 'angry') {
    timers.angryUntil = timers.now + 99;
    state.angry = 1;
    state.puff = 1;
    particles.spawn('anger', 0.56, 2.04, 0.3, 0, 0.02, 0, 99, 0.28, 0.3);
  }
}

// ------------------------------------------------------------------ Resize & Main Loop
window.addEventListener('resize', () => {
  resizeStage();
  if (timers.menuOpen) {
    fitCtxMenu(window.innerWidth * 0.5, window.innerHeight * 0.5);
  }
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

  if (demoScene === 'trick' && timers.trickId) {
    timers.trickAt = now - (Number.isFinite(demoT) ? demoT : timers.trickDur * 0.45);
  }
  if (demoScene === 'chase_fly') {
    timers.fireflyAt = now - (Number.isFinite(demoT) ? demoT : 1.96);
  }

  const trickElapsed = now - timers.trickAt;
  const trickActive = Boolean(timers.trickId) && trickElapsed >= 0 && trickElapsed < timers.trickDur;
  if (!trickActive && timers.trickId) {
    timers.trickId = '';
    timers.trickAt = -99;
  }
  state.trick = trickActive ? timers.trickId : '';
  state.trickTime = trickActive ? trickElapsed : -1;
  state.trickDur = trickActive ? timers.trickDur : 0;

  // A requested trick can use the paws as soon as the current key or syllable ends.
  const performing = state.signatureTime >= 0 || trickActive;
  const isTalking = demoScene === 'talk' || (now - timers.lastVoiceAt < (performing ? 0.18 : 1.2));
  const isTyping = demoScene === 'type' || demoScene === 'flow' || (now - timers.lastKeyAt < (performing ? 0.18 : 3.2));
  const b = state.behavior;
  const idle = now - timers.lastActionAt;
  const occupied = !cfg.enabled || document.hidden || state.privacy || state.dragging || dragOffset.active
    || timers.menuOpen || eat.active || performing || isTalking || isTyping
    || now < Math.max(timers.dizzyUntil, timers.byeUntil, timers.angryUntil, timers.boopUntil);
  const allowBreak = (!demoScene || demoScene === 'idle') && cfg.idle_fidgets !== false
    && cfg.display_mode === 'always' && (state.hwMode === 'normal' || state.hwMode === 'offline');
  const canFidget = !demoScene && cfg.enabled && cfg.idle_fidgets !== false && cfg.display_mode !== 'smart'
    && !isTalking && !isTyping && !performing && !state.dragging && !timers.menuOpen
    && state.hwMode !== 'low_battery' && now - timers.lastActionAt < 44.0;
  if (canFidget && !occupied && !b.loafing && now >= timers.nextIdleFidgetAt) {
    triggerIdleFidget(now);
    scheduleIdleFidget(now);
  }
  if (demoScene === 'eat' && !eat.active && (Number.isFinite(demoT) || now - eat.start > EAT_TOTAL + 0.8)) startEating(now);
  if (demoScene === 'eat' && Number.isFinite(demoT)) eat.start = now - demoT; // frozen pose for screenshots
  if (demoScene === 'yawn') {
    if (Number.isFinite(demoT)) timers.yawnAt = now - demoT;
    else if (now - timers.yawnAt > 2.6) timers.yawnAt = now;
  }
  const fireflyElapsed = now - timers.fireflyAt;
  const fireflyActive = fireflyElapsed >= 0 && fireflyElapsed < timers.fireflyDur && !isTalking && !isTyping && !state.privacy && !state.dragging && !eat.active;
  const isInteracting = state.dragging || eat.active || performing || fireflyActive || now < timers.happyUntil || now < timers.laughUntil || now < timers.angryUntil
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

  const usingMouse = !eat.active && !performing && !dragOffset.active && !state.dragging
    && now > touch.until && (demoScene === 'mouse' || now - timers.lastMouseAt < 0.75);
  const minStep = (isTalking || isTyping || usingMouse || isInteracting || yawning) ? 0.0 : isSleeping ? 0.066 : 0.032;
  if (minStep > 0 && now - lastFrameDraw < minStep && !demoScene) {
    return;
  }
  const frameDt = clamp(now - lastFrameDraw, 0.001, 0.08);
  lastFrameDraw = now;
  updateTouch(now, frameDt);
  b.update(now, frameDt, idle, allowBreak, occupied || isSleeping, cfg.on_typing);

  // Mode transitions
  if (isTalking) state.mode = 'listen';
  else if (isTyping) state.mode = 'type';
  else if (isSleeping) state.mode = 'sleep';
  else if (cfg.display_mode === 'peek' && !timers.hoverOverPet && !isInteracting) state.mode = 'peek';
  else state.mode = 'idle';

  const wantListen = state.mode === 'listen' && !(demoScene === 'talk' && demoPhase === 'done');
  const wantType = state.mode === 'type' || Boolean(b.busy);
  state.listenBlend = approach(state.listenBlend, demoScene === 'talk' ? (demoPhase === 'done' ? 0.35 : 1) : (wantListen ? 1 : 0), 10, frameDt);
  state.typingBlend = approach(state.typingBlend, wantType ? 1 : 0, 10, frameDt);

  // Typing flow combo & post-burst forehead wipe
  if (demoScene === 'flow') {
    state.typingCombo = 1.0;
  } else {
    while (timers.keyBurst.length && now - timers.keyBurst[0] > 3.0) timers.keyBurst.shift();
    const comboTarget = isTyping ? clamp((timers.keyBurst.length - 6) / 10, 0, 1) : 0;
    state.typingCombo = approach(state.typingCombo, comboTarget, isTyping ? 5 : 3.5, frameDt);
    if (state.typingCombo > timers.peakCombo) timers.peakCombo = state.typingCombo;
    if (state.typingCombo > 0.65 && !demoScene && now >= timers.nextComboParticleAt) {
      timers.nextComboParticleAt = now + 0.72;
      const m = activeRig().getMouthWorld();
      particles.spawn('sweat', m.x + 0.44, m.y + 0.36, 0.25, 0.14, 0.28, 0, 0.85, 0.17);
    }
    if (!isTyping && timers.peakCombo >= 0.72 && !performing && !state.dragging && !state.privacy && now - timers.lastWipeAt > 25) {
      timers.peakCombo = 0;
      timers.lastWipeAt = now;
      startTrick('typing_wipe', true);
      showBadge('手速起飞~ 擦擦汗!', 1.8);
    }
    if (!isTyping && now - timers.lastKeyAt > 4.0) timers.peakCombo = 0;
  }

  // Voice envelope & syllable onset -> word capsule + nod
  const tgtLvl = demoScene === 'talk'
    ? (demoPhase === 'pause' ? 0.04 : demoPhase === 'loud' ? 0.94 : demoPhase === 'done' ? 0.0 : 0.45 + 0.35 * Math.max(0, Math.sin(now * 6.5)))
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

  const listenPauseTarget = demoScene === 'talk' ? (demoPhase === 'pause' ? 1 : 0) : (wantListen && timers.quietFor > 0.55 ? 1 : 0);
  const listenLoudTarget = demoScene === 'talk' ? (demoPhase === 'loud' ? 1 : 0) : (wantListen && (state.level > 0.74 || timers.loudFor > 0.14) ? 1 : 0);
  const listenDoneTarget = demoScene === 'talk'
    ? (demoPhase === 'done' ? 1 : 0)
    : (bubbleState.sendingAt >= 0 && now - bubbleState.sendingAt < 0.65 ? Math.sin(clamp((now - bubbleState.sendingAt) / 0.65, 0, 1) * Math.PI) : 0);
  state.listenPause = approach(state.listenPause, listenPauseTarget, 7, frameDt);
  state.listenLoud = approach(state.listenLoud, listenLoudTarget, 12, frameDt);
  state.listenDone = approach(state.listenDone, listenDoneTarget, 16, frameDt);
  if (state.listenLoud > 0.6 && !demoScene && now >= timers.nextVoiceParticleAt) {
    timers.nextVoiceParticleAt = now + 0.82;
    const m = activeRig().getMouthWorld();
    particles.spawn(Math.random() > 0.45 ? 'note' : 'glint', m.x + (Math.random() - 0.5) * 0.72, m.y + 0.58, 0.42, (Math.random() - 0.5) * 0.30, 0.52, 0, 0.95, 0.21);
  }

  // Emotion blends & deep petting melt
  state.happy = approach(state.happy, now < timers.happyUntil ? 1 : state.stroke * 0.85, 10, frameDt);
  state.laugh = approach(state.laugh, now < timers.laughUntil ? 1 : 0, 12, frameDt);
  state.angry = approach(state.angry, now < timers.angryUntil ? 1 : 0, 10, frameDt);
  state.curious = approach(state.curious, now < timers.curiousUntil ? 1 : Math.max(b.request, b.seek, b.surprise, fireflyActive ? 0.9 : 0), 10, frameDt);
  state.dizzy = approach(state.dizzy, now < timers.dizzyUntil ? 1 : 0, 10, frameDt);
  if (state.dizzy > 0.05) state.dizzyPhase += frameDt * 12.5;
  state.boop = approach(state.boop, now < timers.boopUntil ? 1 : 0, 18, frameDt);
  state.puff = approach(state.puff, (timers.loudFor > 0.25 || state.angry > 0.3) ? 1 : 0, 8, frameDt);
  state.byeWave = approach(state.byeWave, now < timers.byeUntil ? 1 : 0, 10, frameDt);
  if (demoScene === 'melt') {
    state.melt = 1.0;
  } else {
    const wantMelt = state.stroke > 0.5 && b.relax > 0.45 ? smoothstep(0.45, 0.95, b.relax) : 0;
    state.melt = approach(state.melt, wantMelt, 4, frameDt);
    if (state.melt > 0.55 && !demoScene && now >= timers.nextMeltHeartAt) {
      timers.nextMeltHeartAt = now + 0.95;
      const m = activeRig().getMouthWorld();
      particles.spawn('heart', m.x + (Math.random() - 0.5) * 0.45, m.y + 0.55, 0.42, (Math.random() - 0.5) * 0.25, 0.48, 0, 1.0, 0.20);
    }
  }

  // Firefly chase update + swat at peak dip + mid-trick atmospheric particles
  if (fireflyActive) {
    firefly.group.visible = true;
    firefly.update(fireflyElapsed, timers.fireflyDur, now);
    firefly.getWorldPos(state.chasePawTarget);
    const fu = fireflyElapsed / timers.fireflyDur;
    state.lookX = approach(state.lookX, clamp(state.chasePawTarget.x * 1.15, -1, 1), 16, frameDt);
    state.lookY = approach(state.lookY, clamp((state.chasePawTarget.y - 1.50) * 1.4, -1, 1), 16, frameDt);
    state.chaseSwat = fu >= 0.44 && fu <= 0.64 ? Math.sin(((fu - 0.44) / 0.20) * Math.PI) * 0.86 : 0;
    if (fu >= 0.50 && !timers.fireflySwatted) {
      timers.fireflySwatted = true;
      if (!demoScene) {
        audio.whoosh();
        particles.spawn('glint', state.chasePawTarget.x, state.chasePawTarget.y, state.chasePawTarget.z, 0.15, 0.25, 0, 0.7, 0.18);
      }
    }
  } else {
    firefly.group.visible = false;
    state.chaseSwat = 0;
  }

  if (trickActive && !demoScene) {
    const tu = trickElapsed / Math.max(0.1, timers.trickDur);
    if (tu >= 0.25 && timers.trickParticleMark < 1) {
      timers.trickParticleMark = 1;
      if (timers.trickId === 'shake') {
        for (const s of [-1, 1]) particles.spawn('drop', s * 0.56, 1.66, 0.28, s * 0.75, 0.55, 0.1, 0.65, 0.16);
      } else if (timers.trickId === 'knead' || timers.trickId === 'belly_drum') {
        particles.spawn(timers.trickId === 'knead' ? 'heart' : 'note', -0.42, 1.92, 0.35, -0.15, 0.45, 0, 1.0, 0.22);
      } else if (timers.trickId === 'dj') {
        particles.spawn('note', -0.58, 1.92, 0.35, -0.15, 0.45, 0, 1.0, 0.22);
      } else if (timers.trickId === 'threat' || timers.trickId === 'boo') {
        for (const s of [-1, 1]) particles.spawn('spark', s * 0.46, 1.88, 0.35, s * 0.28, 0.46, 0, 0.8, 0.16);
      } else if (timers.trickId === 'quack_sing' || timers.trickId === 'wag_butt') {
        particles.spawn('note', 0.42, 1.88, 0.35, 0.16, 0.46, 0, 1.0, 0.22);
      } else if (timers.trickId === 'hug_tail' || timers.trickId === 'munch_leaf') {
        particles.spawn('heart', -0.34, 1.86, 0.38, -0.12, 0.42, 0, 1.0, 0.20);
      } else if (timers.trickId === 'phase') {
        particles.spawn('glint', 0.0, 1.56, 0.45, 0.0, 0.32, 0, 1.0, 0.22);
      } else if (timers.trickId === 'paw_clap' || timers.trickId === 'paw_drum_cheer') {
        particles.spawn('confetti', -0.46, 1.88, 0.36, -0.22, 0.52, 0, 1.05, 0.24);
      } else if (timers.trickId === 'pounce_wiggle') {
        for (const s of [-1, 1]) particles.spawn('spark', s * 0.42, 0.72, 0.42, s * 0.28, 0.28, 0, 0.75, 0.18);
      } else if (timers.trickId === 'dig_desk') {
        for (let i = 0; i < 3; i++) {
          particles.spawn('crumb', (i - 1) * 0.26, 0.66, 0.74, (i - 1) * 0.38, 0.52 + Math.random() * 0.2, 0.18, 0.7, 0.14);
        }
      } else if (timers.trickId === 'awoo_howl') {
        particles.spawn('note', -0.32, 2.00, 0.35, -0.14, 0.46, 0, 1.05, 0.22);
      } else if (timers.trickId === 'ear_heli') {
        particles.spawn('glint', -0.56, 1.86, 0.38, -0.20, 0.42, 0, 0.9, 0.20);
      } else if (timers.trickId === 'shy_thump') {
        particles.spawn('anger', 0.48, 1.94, 0.36, 0.06, 0.24, 0, 1.0, 0.24);
      } else if (timers.trickId === 'belly_slide') {
        particles.spawn('frost', -0.48, 0.72, 0.32, -0.35, 0.30, 0, 0.95, 0.22);
      } else if (timers.trickId === 'snow_cheer') {
        particles.spawn('snowball', -0.38, 1.32, 0.56, -0.22, 0.76, 0, 0.95, 0.22);
      } else if (timers.trickId === 'radar_scan') {
        for (const s of [-1, 1]) particles.spawn('glint', s * 0.68, 1.24, 0.46, s * 0.18, 0.18, 0, 0.85, 0.20);
      } else if (timers.trickId === 'party_disco') {
        particles.spawn('confetti', -0.50, 1.92, 0.36, -0.26, 0.56, 0, 1.0, 0.24);
      } else if (timers.trickId === 'somersault_sway') {
        particles.spawn('heart', -0.44, 1.88, 0.36, -0.18, 0.42, 0, 1.0, 0.22);
      } else if (timers.trickId === 'bubble_blow') {
        particles.spawn('bubble', 0.18, 1.44, 0.62, 0.22, 0.46, 0.08, 1.15, 0.20);
      } else if (timers.trickId === 'splish_splash') {
        for (const s of [-1, 1]) particles.spawn('drop', s * 0.46, 0.46, 0.44, s * 0.58, 0.52, 0.12, 0.75, 0.18);
      } else if (timers.trickId === 'hat_peek') {
        particles.spawn('glint', 0.0, 1.72, 0.42, 0.0, 0.24, 0, 0.8, 0.20);
      } else if (timers.trickId === 'star_juggle') {
        particles.spawn('glint', -0.52, 1.86, 0.44, -0.15, 0.38, 0, 0.9, 0.20);
      }
    }
    if (tu >= 0.55 && timers.trickParticleMark < 2) {
      timers.trickParticleMark = 2;
      if (timers.trickId === 'shiver') {
        const m = activeRig().getMouthWorld();
        particles.spawn('frost', m.x + 0.16, m.y - 0.08, m.z + 0.20, 0.16, 0.26, 0.24, 0.95, 0.20);
      } else if (timers.trickId === 'peekaboo' || timers.trickId === 'spin360' || timers.trickId === 'reboot' || timers.trickId === 'orbit_spin') {
        for (const s of [-1, 1]) particles.spawn('star', s * 0.44, 1.96, 0.35, s * 0.25, 0.42, 0, 0.9, 0.18);
      } else if (timers.trickId === 'binky' || timers.trickId === 'flap_hop') {
        particles.spawn('heart', 0.0, 2.10, 0.35, 0, 0.48, 0, 1.0, 0.22);
      } else if (timers.trickId === 'dj' || timers.trickId === 'quack_sing') {
        particles.spawn('note', 0.58, 1.98, 0.35, 0.15, 0.45, 0, 1.0, 0.20);
      } else if (timers.trickId === 'threat' || timers.trickId === 'boo') {
        particles.spawn('star', 0.0, 2.12, 0.35, 0.0, 0.48, 0, 0.95, 0.20);
      } else if (timers.trickId === 'paw_clap' || timers.trickId === 'paw_drum_cheer') {
        particles.spawn('star', 0.48, 1.96, 0.36, 0.22, 0.46, 0, 0.95, 0.20);
      } else if (timers.trickId === 'dig_desk') {
        particles.spawn('spark', 0.0, 0.56, 0.72, 0.0, 0.40, 0.12, 0.75, 0.20);
      } else if (timers.trickId === 'awoo_howl') {
        particles.spawn('heart', 0.34, 2.10, 0.35, 0.14, 0.48, 0, 1.0, 0.22);
      } else if (timers.trickId === 'ear_heli' || timers.trickId === 'star_juggle') {
        particles.spawn('star', 0.54, 1.98, 0.38, 0.22, 0.44, 0, 0.95, 0.20);
      } else if (timers.trickId === 'shy_thump') {
        for (const s of [-1, 1]) particles.spawn('spark', s * 0.36, 0.26, 0.48, s * 0.28, 0.28, 0, 0.7, 0.18);
      } else if (timers.trickId === 'belly_slide') {
        particles.spawn('spark', 0.52, 0.64, 0.36, 0.32, 0.32, 0, 0.85, 0.20);
      } else if (timers.trickId === 'bubble_blow') {
        particles.spawn('bubble', 0.36, 1.66, 0.58, 0.26, 0.52, 0.05, 1.15, 0.24);
      } else if (timers.trickId === 'splish_splash') {
        particles.spawn('bubble', -0.40, 0.96, 0.48, -0.18, 0.46, 0, 1.0, 0.18);
      } else if (timers.trickId === 'somersault_sway') {
        particles.spawn('star', 0.46, 1.96, 0.36, 0.22, 0.44, 0, 0.95, 0.20);
      } else if (timers.trickId === 'radar_scan') {
        particles.spawn('spark', 0.0, 1.92, 0.42, 0.0, 0.42, 0, 0.9, 0.20);
      }
    }
    if (tu >= 0.72 && timers.trickParticleMark < 3) {
      timers.trickParticleMark = 3;
      if (timers.trickId === 'pounce_wiggle') {
        particles.spawn('star', 0.0, 2.08, 0.36, 0.0, 0.54, 0, 0.95, 0.22);
      } else if (timers.trickId === 'hat_peek') {
        particles.spawn('confetti', 0.38, 2.08, 0.36, 0.24, 0.56, 0, 1.05, 0.24);
        particles.spawn('star', -0.40, 2.04, 0.36, -0.22, 0.50, 0, 0.95, 0.22);
      } else if (timers.trickId === 'bubble_blow') {
        particles.spawn('bubble', 0.48, 1.88, 0.52, 0.18, 0.58, 0, 1.15, 0.18);
      } else if (timers.trickId === 'snow_cheer') {
        particles.spawn('snowball', 0.40, 1.98, 0.38, 0.22, 0.64, 0, 0.95, 0.22);
        particles.spawn('frost', -0.44, 2.02, 0.38, -0.20, 0.48, 0, 0.95, 0.22);
      } else if (timers.trickId === 'party_disco') {
        particles.spawn('note', 0.52, 2.04, 0.36, 0.20, 0.52, 0, 1.0, 0.22);
        particles.spawn('confetti', 0.0, 2.16, 0.36, 0.0, 0.52, 0, 1.0, 0.24);
      }
    }
  }

  // Extra mouth opening: chewing a treat or a slow sleepy yawn
  const chewOpen = updateEating(now);
  state.eating = eat.active;
  let yawnOpen = 0;
  if (yawning) {
    const yu = (now - timers.yawnAt) / 1.9;
    yawnOpen = Math.pow(Math.sin(yu * Math.PI), 1.4) * 0.92;
  }
  state.mouthExtra = Math.max(chewOpen, yawnOpen, state.lift * 0.81);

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
  // Keep pretend typing separate from actual key holds, glyphs and treats.
  const tap = b.nextTap(now);
  if (tap >= 0) b.taps[tap] = { key: desk.pressRandomForPaw(tap), until: now + b.trait.interval * 1.45 };
  desk.update(frameDt);
  for (let paw = 0; paw < pawKeys.length; paw++) {
    const key = pawKeys[paw];
    state.pawKeyActive[paw] = now < state.pawKeyUntil[paw] || Boolean(isTyping && key?.holds);
    if (!eat.active && key && state.pawKeyActive[paw]) desk.getKeyWorldPos(key, state.pawTargets[paw]);
    if (b.busy && b.taps[paw]?.until > now) {
      desk.getKeyWorldPos(b.taps[paw].key, state.pawTargets[paw]);
      state.pawKeyActive[paw] = true;
    }
  }
  state.mousing = !b.busy && !b.surprise && !b.near && state.stroke < 0.08 && state.lift < 0.08
    && usingMouse && (!state.pawKeyActive[1] || state.lbtn || state.rbtn);
  desk.getMouseTopWorld(state.mouseTopWorld);
  listenHalo.update(state.listenBlend, state.level, state.listenLoud, frameDt, now);
  state.demoScene = demoScene;
  accessories.update(state.hwMode, now, isBot);
  const rig = activeRig();
  rig.root.position.y = 0.16 * state.lift - 0.045 * state.landing + 0.095 * b.surprise + b.pounce;
  rig.shadow.visible = state.lift < 0.12;
  desk.group.scale.setScalar(Math.max(0.001, 1 - state.lift * 2));
  desk.group.visible = state.lift < 0.49;
  rig.update(state, frameDt, now);
  particles.update(frameDt);
  updateBubble(now, frameDt, wantListen);

  if (now > timers.badgeUntil && badgeEl.classList.contains('show')) {
    badgeEl.classList.remove('show');
  }

  if (treatBubble) {
    const tCount = Math.max(0, Number(cfg.treats || 0));
    const showTb = tCount > 0 && !eat.active && !state.dragging && !state.privacy
      && !timers.menuOpen && !cfg.click_through && !demoScene && state.mode !== 'peek';
    if (showTb !== treatBubble.classList.contains('show')) {
      treatBubble.classList.toggle('show', showTb);
      if (!showTb && timers.hoverOverUi) {
        timers.hoverOverUi = false;
        syncHitThrough();
      }
    }
    if (showTb) {
      const iconMap = { fish: '🐟', bone: '🦴', gummy: '🍬', battery: '🔋' };
      const label = `${iconMap[treatInfo().kind] || '🍪'} ×${tCount}`;
      if (treatBubble.textContent !== label) treatBubble.textContent = label;
    }
  }

  renderer.render(scene, camera);
}

tick();
postHost({ type: 'ready' });
