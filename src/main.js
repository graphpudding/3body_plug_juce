// ─────────────────────────────────────────────────────────────────────────────
// Точка входа: связывает физику (Simulation), визуал (Babylon), музыкальный слой
// (кольца → ноты → MIDI) и панель управления.
//
// Физика идёт фиксированным шагом dt (стабильность не зависит от FPS), слайдер
// "скорость времени" меняет число шагов за кадр. Музыка: орбитальные тела задают
// кольца по радиусу (каждое = нота лада), извлекающие тела при пересечении кольца
// выдают MIDI-ноту в реальном времени.
// ─────────────────────────────────────────────────────────────────────────────

import { Color3 } from '@babylonjs/core/Maths/math';
import { Simulation } from './physics.js';
import { SIM, SCENARIO_LABELS, buildScenario } from './config.js';
import { createEngineAndScene, createBodyVisuals, createRing } from './scene.js';
import { MidiEngine, ringToMidi, midiToColor, bandWidth, SCALE_NAMES } from './music.js';
import { inPlugin } from './pluginBridge.js';

const canvas = document.getElementById('renderCanvas');
const { engine, scene, camera, glow, grid } = createEngineAndScene(canvas);

const BANDS_DRAWN = 7; // сколько колец рисуем вокруг каждого носителя (визуальный гид)

let sim = null;
let visuals = [];
let rings = []; // пул колец-орбит (переиспользуется между сценариями)
let baseState = []; // исходные масса/скорость каждого тела — база для слайдеров
let scenarioName = SIM.defaultScenario;
let playing = true;
let timeScale = SIM.timeScale;
let trailLength = SIM.trailLength;
let randomize = false;
let energy0 = 0;

// музыка
let defaultScale = 'Minor Pentatonic'; // лад по умолчанию для новых носителей
let root = 48; // C3
let bandScale = 1; // множитель ширины колец (глобальный)
let noteMode = 'quantized'; // 'quantized' | 'glide' | 'wave'
let fieldRadius = 40; // максимальный радиус поля носителя; за ним — пустота
let voidNote = 36; // глобальная нота пустоты (C2)
let lastNoteName = '—';
const midi = new MidiEngine();

const mag3 = (p) => Math.hypot(p.x, p.y, p.z);
const speedMag = (v) => Math.hypot(v.x, v.y, v.z);
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const midiName = (m) => NOTE_NAMES[((m % 12) + 12) % 12] + (Math.floor(m / 12) - 1);

// ── пересборка системы ────────────────────────────────────────────────────────

// Полная пересборка под текущий сценарий (новые тела, роли, параметры).
function rebuild() {
  midi.allNotesOff();
  disposeVisuals();

  const bodies = buildScenario(scenarioName, { randomize });
  if (sim) sim.setBodies(bodies);
  else sim = new Simulation(bodies, { G: SIM.G, softening: SIM.softening });

  // каждому носителю — лад по умолчанию (если сценарий не задал свой)
  for (const b of sim.bodies) if (b.role === 'carrier' && !b.scale) b.scale = defaultScale;

  createVisuals();

  baseState = sim.bodies.map((b) => {
    const s = speedMag(b.velocity);
    const dir = s > 1e-9
      ? { x: b.velocity.x / s, y: b.velocity.y / s, z: b.velocity.z / s }
      : { x: 0, y: 0, z: 1 };
    return { mass0: b.mass, speed0: s, dir0: dir };
  });

  energy0 = sim.totalEnergy();
  buildBodyPanel();
}

function disposeVisuals() {
  for (const v of visuals) { v.trail.dispose(); v.light.dispose(); v.mesh.dispose(); }
  visuals = [];
}

// Создаёт визуалы под текущий trailLength; вызывается при пересборке и смене следа.
function createVisuals() {
  visuals = createBodyVisuals(scene, glow, sim.bodies, Math.max(2, trailLength));
  applyTrailsVisibility();
}

// Пересоздать только визуалы (для смены длины следа) — физика и состояние живут.
function rebuildVisualsOnly() {
  const positionsOk = sim && sim.bodies.length;
  if (!positionsOk) return;
  disposeVisuals();
  createVisuals();
}

// Устанавливает модуль скорости тела, сохраняя направление движения.
function setBodySpeed(i, newSpeed) {
  const b = sim.bodies[i];
  const s = speedMag(b.velocity);
  const dir = s > 1e-9
    ? { x: b.velocity.x / s, y: b.velocity.y / s, z: b.velocity.z / s }
    : baseState[i].dir0;
  b.velocity.x = dir.x * newSpeed;
  b.velocity.y = dir.y * newSpeed;
  b.velocity.z = dir.z * newSpeed;
  energy0 = sim.totalEnergy();
}

function syncVisuals() {
  for (let i = 0; i < visuals.length; i++) {
    const p = sim.bodies[i].position;
    visuals[i].mesh.position.set(p.x, p.y, p.z);
  }
}

function setGlow(i, factor) {
  const c = sim.bodies[i].color;
  visuals[i].mesh.material.emissiveColor.set(c[0] * factor, c[1] * factor, c[2] * factor);
}

// ── музыкальный апдейт ─────────────────────────────────────────────────────────
// Каждый носитель (carrier) окружён сплошным полем концентрических колец: полоса
// радиусом [k·w, (k+1)·w] = нота k его лада, ширина w растёт с массой. Извлекатель
// играет ноту той полосы ближайшего носителя, в которой находится.
//   • quantized — нота держится на всю полосу (ступени);
//   • glide     — чистая нота на кольце, между кольцами портаменто (pitch-bend).
// emit=false — только визуал (на паузе), без нот.
function dist3(a, b) {
  return Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

// Выдаёт голос key к целевой ноте/высоте согласно текущему режиму.
function emitVoice(key, noteInt, pitchFloat) {
  if (noteMode === 'quantized') midi.noteVoice(key, noteInt);
  else if (noteMode === 'wave') midi.waveVoice(key, pitchFloat);
  else midi.glideVoice(key, pitchFloat);
}

function updateMusic(emit) {
  const carriers = [];
  for (const b of sim.bodies) if (b.role === 'carrier') carriers.push(b);

  const info = carriers.map(() => ({ maxK: 0, active: new Set() }));
  const activeKeys = new Set();

  for (let i = 0; i < sim.bodies.length; i++) {
    const b = sim.bodies[i];
    if (b.role !== 'extractor') { setGlow(i, 0.85); continue; }

    // все носители, в чьём поле (d ≤ fieldRadius) находится извлекатель —
    // каждый добавляет свою ноту (2 носителя → интервал, 2 ноты сразу)
    let played = 0;
    for (let c = 0; c < carriers.length; c++) {
      const carrier = carriers[c];
      const d = dist3(b.position, carrier.position);
      if (d > fieldRadius) continue;

      const w = bandWidth(carrier.mass, bandScale);
      const k = Math.floor(d / w);
      const f = d / w - k;
      const scale = carrier.scale || defaultScale;
      const nK = ringToMidi(k, root, scale);
      const nK1 = ringToMidi(k + 1, root, scale);
      const pitch = nK + f * (nK1 - nK);

      const key = `${i}:${c}`;
      activeKeys.add(key);
      if (emit) emitVoice(key, nK, pitch);

      info[c].maxK = Math.max(info[c].maxK, k + 1);
      info[c].active.add(k);
      if (noteMode !== 'quantized') info[c].active.add(k + 1);
      played++;
    }

    // вне всех полей — пустота играет глобальную ноту
    if (played === 0) {
      const key = `${i}:void`;
      activeKeys.add(key);
      if (emit) emitVoice(key, voidNote, voidNote);
    }

    setGlow(i, 1.8);
  }

  if (emit) midi.retain(activeKeys);
  else if (midi.voices.size) midi.allNotesOff();

  drawRings(carriers, info);
}

// Рисует кольца-ноты вокруг каждого носителя (радиусы k·w), цвет по ноте, только
// в пределах поля (k·w ≤ fieldRadius). Плюс серое граничное кольцо на радиусе
// поля — за ним пустота (глобальная нота).
const MAX_BANDS = 60;
function drawRings(carriers, info) {
  // сколько нот-колец у каждого носителя (ограничено радиусом поля)
  const counts = carriers.map((_, c) => {
    const w = bandWidth(carriers[c].mass, bandScale);
    return Math.min(MAX_BANDS, Math.floor(fieldRadius / w));
  });
  const need = counts.reduce((a, b) => a + b, 0) + carriers.length; // +граница на носитель
  while (rings.length < need) rings.push(createRing(scene));

  let idx = 0;
  for (let c = 0; c < carriers.length; c++) {
    const carrier = carriers[c];
    const w = bandWidth(carrier.mass, bandScale);
    const scale = carrier.scale || defaultScale;
    const p = carrier.position;

    for (let k = 1; k <= counts[c]; k++) {
      const ring = rings[idx++];
      ring.setEnabled(true);
      ring.position.set(p.x, p.y, p.z);
      ring.scaling.set(k * w, 1, k * w);
      const col = midiToColor(ringToMidi(k, root, scale));
      ring.color.set(col[0], col[1], col[2]);
      ring.alpha = info[c].active.has(k) ? 1.0 : 0.22;
    }

    // граница поля
    const edge = rings[idx++];
    edge.setEnabled(true);
    edge.position.set(p.x, p.y, p.z);
    edge.scaling.set(fieldRadius, 1, fieldRadius);
    edge.color.set(0.45, 0.45, 0.5);
    edge.alpha = 0.5;
  }
  for (; idx < rings.length; idx++) rings[idx].setEnabled(false);
}

// ── панель управления ────────────────────────────────────────────────────────

const el = (id) => document.getElementById(id);
const bodiesBox = el('bodies');
const readout = el('readout');
const rgb = (c) => `rgb(${(c[0] * 255) | 0}, ${(c[1] * 255) | 0}, ${(c[2] * 255) | 0})`;

const ROLE_LABELS = { carrier: 'carrier', extractor: 'extractor', mute: 'mute' };

// Карточки тел: масса, скорость (live) и роль в музыкальной механике.
function buildBodyPanel() {
  bodiesBox.innerHTML = '';
  sim.bodies.forEach((b, i) => {
    const { mass0, speed0 } = baseState[i];
    const massMax = Math.max(mass0 * 4, 1);
    const speedMax = Math.max(speed0 * 3, 5);

    const roleOpts = Object.entries(ROLE_LABELS)
      .map(([v, l]) => `<option value="${v}"${b.role === v ? ' selected' : ''}>${l}</option>`)
      .join('');

    // строка выбора лада — только для носителей
    const scaleOpts = SCALE_NAMES
      .map((n) => `<option value="${n}"${b.scale === n ? ' selected' : ''}>${n}</option>`)
      .join('');
    const scaleRow = b.role === 'carrier'
      ? `<div class="ctrl"><span class="lbl">♪</span><select class="cscale">${scaleOpts}</select><span class="val"></span></div>`
      : '';

    const card = document.createElement('div');
    card.className = 'body-card';
    card.innerHTML = `
      <div class="name"><span class="dot" style="color:${rgb(b.color)};background:${rgb(b.color)}"></span>${b.name}</div>
      <div class="ctrl">
        <span class="lbl">M</span>
        <input class="mass" type="range" min="${(mass0 * 0.05).toFixed(3)}" max="${massMax.toFixed(3)}" step="${(massMax / 200).toFixed(4)}" value="${mass0}">
        <span class="val massVal">${mass0.toFixed(1)}</span>
      </div>
      <div class="ctrl">
        <span class="lbl">V</span>
        <input class="speed" type="range" min="0" max="${speedMax.toFixed(3)}" step="${(speedMax / 200).toFixed(4)}" value="${speed0}">
        <span class="val speedVal">${speed0.toFixed(2)}</span>
      </div>
      <div class="ctrl">
        <span class="lbl">R</span>
        <select class="role">${roleOpts}</select>
        <span class="val"></span>
      </div>
      ${scaleRow}`;

    const massInput = card.querySelector('.mass');
    const massVal = card.querySelector('.massVal');
    massInput.addEventListener('input', () => {
      const m = parseFloat(massInput.value);
      sim.bodies[i].mass = m;
      massVal.textContent = m.toFixed(1);
      energy0 = sim.totalEnergy();
    });

    const speedInput = card.querySelector('.speed');
    const speedValEl = card.querySelector('.speedVal');
    speedInput.addEventListener('input', () => {
      const v = parseFloat(speedInput.value);
      setBodySpeed(i, v);
      speedValEl.textContent = v.toFixed(2);
    });

    const roleSel = card.querySelector('.role');
    roleSel.addEventListener('change', () => {
      const b2 = sim.bodies[i];
      b2.role = roleSel.value;
      if (roleSel.value === 'carrier' && !b2.scale) b2.scale = defaultScale;
      if (roleSel.value !== 'extractor') setGlow(i, 0.85); // голоса погасит retain()
      buildBodyPanel(); // показать/скрыть строку лада
    });

    const cscaleSel = card.querySelector('.cscale');
    if (cscaleSel) {
      cscaleSel.addEventListener('change', () => { sim.bodies[i].scale = cscaleSel.value; });
    }

    bodiesBox.appendChild(card);
  });
}

// заполняем селекты
for (const [key, label] of Object.entries(SCENARIO_LABELS)) {
  const opt = document.createElement('option');
  opt.value = key; opt.textContent = label;
  el('scenario').appendChild(opt);
}
el('scenario').value = scenarioName;

for (const name of SCALE_NAMES) {
  const opt = document.createElement('option');
  opt.value = name; opt.textContent = name;
  el('scale').appendChild(opt);
}
el('scale').value = defaultScale;

// обработчики
el('scenario').addEventListener('change', (e) => { scenarioName = e.target.value; rebuild(); });
el('btnReset').addEventListener('click', rebuild);

el('btnPlay').addEventListener('click', (e) => {
  playing = !playing;
  e.target.textContent = playing ? '⏸ Pause' : '▶ Play';
});

el('speed').addEventListener('input', (e) => {
  timeScale = parseFloat(e.target.value);
  el('speedVal').textContent = `${timeScale.toFixed(1)}×`;
});

const trailsChk = el('trails');
function applyTrailsVisibility() {
  for (const v of visuals) v.trail.setEnabled(trailsChk.checked && trailLength > 0);
}
trailsChk.addEventListener('change', applyTrailsVisibility);

el('trailLen').addEventListener('input', (e) => {
  trailLength = parseInt(e.target.value, 10);
  el('trailVal').textContent = trailLength;
  rebuildVisualsOnly();
});

el('randomize').addEventListener('change', (e) => { randomize = e.target.checked; rebuild(); });
el('grid').addEventListener('change', (e) => grid.setEnabled(e.target.checked));

// смена лада по умолчанию — применяем ко всем носителям и обновляем карточки
el('scale').addEventListener('change', (e) => {
  defaultScale = e.target.value;
  for (const b of sim.bodies) if (b.role === 'carrier') b.scale = defaultScale;
  buildBodyPanel();
});
el('root').addEventListener('input', (e) => {
  root = parseInt(e.target.value, 10);
  el('rootVal').textContent = midiName(root);
});
el('rootVal').textContent = midiName(root);

el('mode').addEventListener('change', (e) => {
  noteMode = e.target.value;
  midi.allNotesOff(); // сброс висящих нот/бендов при смене режима
});

el('pbRange').addEventListener('input', (e) => {
  midi.pbRange = parseInt(e.target.value, 10);
  el('pbVal').textContent = midi.pbRange;
});

el('band').addEventListener('input', (e) => {
  bandScale = parseFloat(e.target.value);
  el('bandVal').textContent = `${bandScale.toFixed(2)}×`;
});

el('field').addEventListener('input', (e) => {
  fieldRadius = parseInt(e.target.value, 10);
  el('fieldVal').textContent = fieldRadius;
});

el('void').addEventListener('input', (e) => {
  voidNote = parseInt(e.target.value, 10);
  el('voidVal').textContent = midiName(voidNote);
});
el('voidVal').textContent = midiName(voidNote);

el('midiOn').addEventListener('change', (e) => {
  midi.enabled = e.target.checked;
  if (!midi.enabled) midi.allNotesOff();
});
el('midiOut').addEventListener('change', (e) => midi.selectOutput(e.target.value));

midi.onLog = (m) => { lastNoteName = midiName(m); };

// В плагине MIDI идёт прямо в хост — Web MIDI-контролы не нужны.
if (inPlugin) {
  el('midiOn').checked = true;
  el('midiOn').disabled = true;
  el('midiOut').innerHTML = '<option>→ host (Bitwig)</option>';
  el('midiOut').disabled = true;
} else {
  // инициализация Web MIDI (выходы в Bitwig на Linux — через ALSA/JACK)
  midi.initWebMidi().then((outputs) => {
    const sel = el('midiOut');
    sel.innerHTML = '';
    if (!outputs.length) {
      sel.innerHTML = '<option>no outputs</option>';
      return;
    }
    for (const o of outputs) {
      const opt = document.createElement('option');
      opt.value = o.id; opt.textContent = o.name;
      sel.appendChild(opt);
    }
    if (midi.output) sel.value = midi.output.id;
  });
}

// ── запуск ───────────────────────────────────────────────────────────────────

rebuild();

let frame = 0;
scene.onBeforeRenderObservable.add(() => {
  const emit = playing && timeScale > 0;
  if (emit) {
    const steps = Math.max(1, Math.round(SIM.substeps * timeScale));
    for (let s = 0; s < steps; s++) sim.step(SIM.dt);
    syncVisuals();
  }
  updateMusic(emit);

  if ((frame++ & 15) === 0) {
    const drift = energy0 ? ((sim.totalEnergy() - energy0) / Math.abs(energy0)) * 100 : 0;
    readout.textContent =
      `bodies:  ${sim.bodies.length}\n` +
      `t:       ${sim.time.toFixed(1)}\n` +
      `note:    ${lastNoteName}\n` +
      `voices:  ${midi.voices.size}\n` +
      `E drift: ${drift >= 0 ? '+' : ''}${drift.toFixed(3)}%\n` +
      `FPS:     ${engine.getFps().toFixed(0)}`;
  }
});

engine.runRenderLoop(() => scene.render());
window.addEventListener('resize', () => engine.resize());
