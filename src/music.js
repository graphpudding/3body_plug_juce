// ─────────────────────────────────────────────────────────────────────────────
// Музыкальный слой: лады (взяты из voronoy_synt_bitwig), отображение колец в
// ноты и выдача MIDI в реальном времени.
//
// Механика: орбитальные тела (orbiter) задают кольца по радиусу — каждое кольцо
// это нота лада (внутреннее = ниже, внешнее = выше). Извлекающие тела (extractor)
// при попадании радиусом в полосу кольца выдают note-on соответствующей ноты.
// ─────────────────────────────────────────────────────────────────────────────

// Лады как интервалы в полутонах от корня (12-TET). Источник — конфиг вороного.
export const SCALE_PATTERNS = {
  Chromatic: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11],
  Major: [0, 2, 4, 5, 7, 9, 11],
  'Natural Minor': [0, 2, 3, 5, 7, 8, 10],
  'Harmonic Minor': [0, 2, 3, 5, 7, 8, 11],
  'Minor Pentatonic': [0, 3, 5, 7, 10],
  'Major Pentatonic': [0, 2, 4, 7, 9],
  'Whole Tone': [0, 2, 4, 6, 8, 10],
  Hirajoshi: [0, 2, 3, 7, 8],
  Blues: [0, 3, 5, 6, 7, 10],
  Dorian: [0, 2, 3, 5, 7, 9, 10],
  Phrygian: [0, 1, 3, 5, 7, 8, 10],
  Lydian: [0, 2, 4, 6, 7, 9, 11],
  Mixolydian: [0, 2, 4, 5, 7, 9, 10],
};

export const SCALE_NAMES = Object.keys(SCALE_PATTERNS);

const MIN_MIDI = 21; // A0
const MAX_MIDI = 108; // C8

// Ширина кольца (полосы одной ноты) вокруг носителя. Тяжелее тело — шире полосы
// и «растянутее» ноты по радиусу. Масштаб ~ cbrt(mass) (как радиус Хилла).
export function bandWidth(mass, scale = 1) {
  return 0.5 * scale * Math.cbrt(Math.max(mass, 1e-6));
}

// Индекс кольца (0 = внутреннее) → MIDI-нота в заданном ладу от корня.
export function ringToMidi(ringIndex, root, scaleName) {
  const pat = SCALE_PATTERNS[scaleName] ?? SCALE_PATTERNS.Major;
  const deg = ((ringIndex % pat.length) + pat.length) % pat.length;
  const oct = Math.floor(ringIndex / pat.length);
  const midi = root + oct * 12 + pat[deg];
  return Math.max(MIN_MIDI, Math.min(MAX_MIDI, midi));
}

// MIDI-нота → цвет (HSL по высоте), чтобы кольца/ноты читались визуально.
export function midiToColor(midi) {
  const t = (midi - MIN_MIDI) / (MAX_MIDI - MIN_MIDI); // 0..1
  const hue = (1 - t) * 260; // низкие — синие, высокие — красные
  return hslToRgb(hue / 360, 0.7, 0.6);
}

function hslToRgb(h, s, l) {
  const k = (n) => (n + h * 12) % 12;
  const a = s * Math.min(l, 1 - l);
  const f = (n) => l - a * Math.max(-1, Math.min(k(n) - 3, Math.min(9 - k(n), 1)));
  return [f(0), f(8), f(4)];
}

// ─────────────────────────────────────────────────────────────────────────────
// MIDI-движок реального времени. Два бэкенда:
//   • внутри JUCE-плагина — note-on/off идут прямо в хост (Bitwig) через мост;
//   • в обычном браузере — через Web MIDI (в Bitwig на Linux по ALSA/JACK).
// Каждый extractor держит один активный голос; при смене кольца старая нота
// гасится, новая берётся.
// ─────────────────────────────────────────────────────────────────────────────

import {
  inPlugin, pluginNoteOn, pluginNoteOff, pluginPitchBend, pluginCC, pluginAllNotesOff,
} from './pluginBridge.js';

export class MidiEngine {
  constructor() {
    this.output = null;
    this.outputs = [];
    this.access = null;
    this.enabled = inPlugin; // в плагине шлём всегда; в браузере — по галочке
    this.inPlugin = inPlugin;
    this.velocity = 100;
    // Диапазон pitch-bend (полутонов). Должен совпадать с настройкой инструмента
    // в Bitwig. Чем шире — тем дальше glide уезжает без перезапуска ноты.
    this.pbRange = 12;
    // Голоса полифоничны: ключ = "извлекатель:источник" (носитель или void).
    // Каждому голосу выдаётся свой MIDI-канал из пула (MPE-подобно), чтобы
    // pitch-bend был независимым. voices: key -> {note, ch, bend}.
    this.voices = new Map();
    this.freeChannels = Array.from({ length: 16 }, (_, i) => i);
    this.onLog = null; // колбэк для UI-лога последней ноты
  }

  _allocCh() {
    return this.freeChannels.length ? this.freeChannels.shift() : 0;
  }

  _freeCh(ch) {
    if (!this.freeChannels.includes(ch) && this.freeChannels.length < 16) this.freeChannels.push(ch);
  }

  async initWebMidi() {
    if (inPlugin) return []; // в плагине Web MIDI не нужен — идём через хост
    if (typeof navigator === 'undefined' || !navigator.requestMIDIAccess) {
      console.warn('[MIDI] Web MIDI API недоступен в этом браузере');
      return [];
    }
    try {
      this.access = await navigator.requestMIDIAccess({ sysex: false });
      this.refreshOutputs();
      this.access.onstatechange = () => this.refreshOutputs();
      return this.outputs;
    } catch (e) {
      console.warn('[MIDI] Доступ к Web MIDI отклонён:', e);
      return [];
    }
  }

  refreshOutputs() {
    this.outputs = this.access ? [...this.access.outputs.values()] : [];
    if (!this.output && this.outputs.length) this.output = this.outputs[0];
  }

  selectOutput(id) {
    this.output = this.outputs.find((o) => o.id === id) ?? null;
  }

  _noteOn(ch, midi) {
    if (inPlugin) { pluginNoteOn(midi, this.velocity, ch); return; }
    if (this.enabled && this.output) this.output.send([0x90 | (ch & 0x0f), midi, this.velocity]);
  }

  _noteOff(ch, midi) {
    if (inPlugin) { pluginNoteOff(midi, ch); return; }
    if (this.enabled && this.output) this.output.send([0x80 | (ch & 0x0f), midi, 0]);
  }

  _cc(ch, cc, val) {
    if (inPlugin) { pluginCC(cc, val, ch); return; }
    if (this.enabled && this.output) this.output.send([0xb0 | (ch & 0x0f), cc, val]);
  }

  // Сообщаем инструменту диапазон pitch-bend через RPN 0,0 (semitones), чтобы
  // glide звучал в правильной высоте без ручной настройки синта.
  _sendBendRange(ch) {
    const semis = Math.min(127, Math.max(1, Math.round(this.pbRange)));
    this._cc(ch, 101, 0); this._cc(ch, 100, 0); // выбрать RPN 0,0
    this._cc(ch, 6, semis); this._cc(ch, 38, 0); // data entry = полутоны
    this._cc(ch, 101, 127); this._cc(ch, 100, 127); // RPN null (закрыть)
  }

  // semis — смещение в полутонах, маппим на 14-битный bend относительно pbRange.
  _pitchBend(ch, semis) {
    const v = Math.max(0, Math.min(16383, Math.round(8192 + (semis / this.pbRange) * 8192)));
    if (inPlugin) { pluginPitchBend(v, ch); return; }
    if (this.enabled && this.output) this.output.send([0xe0 | (ch & 0x0f), v & 0x7f, (v >> 7) & 0x7f]);
  }

  _startVoice(key, base, withBendRange) {
    const ch = this._allocCh();
    if (withBendRange) this._sendBendRange(ch);
    this._noteOn(ch, base);
    const v = { note: base, ch, bend: null };
    this.voices.set(key, v);
    if (this.onLog) this.onLog(base);
    return v;
  }

  // Дискретный режим: ступенчатая нота. Смена → note-off/note-on (перезапуск —
  // здесь он желателен как «нажатие клавиши» на новой полосе).
  noteVoice(key, note) {
    let v = this.voices.get(key);
    if (!v) { v = this._startVoice(key, note, false); this._pitchBend(v.ch, 0); v.bend = 0; return; }
    if (v.note !== note) {
      this._noteOff(v.ch, v.note);
      this._noteOn(v.ch, note);
      v.note = note;
      if (this.onLog) this.onLog(note);
    }
  }

  // Плавный режим: непрерывная высота одной нотой через pitch-bend. Перезапуск
  // только при выходе за pbRange (редко).
  glideVoice(key, pitch) {
    let v = this.voices.get(key);
    if (!v) v = this._startVoice(key, Math.round(pitch), true);
    let bend = pitch - v.note;
    if (Math.abs(bend) > this.pbRange) {
      this._noteOff(v.ch, v.note);
      const base = Math.round(pitch);
      this._noteOn(v.ch, base);
      v.note = base; v.bend = null;
      bend = pitch - base;
      if (this.onLog) this.onLog(base);
    }
    if (v.bend === null || Math.abs(v.bend - bend) > 0.0008) { this._pitchBend(v.ch, bend); v.bend = bend; }
  }

  // Волна: непрерывная высота БЕЗ единого перезапуска. Якорь при старте, дальше
  // только pitch-bend, на краях диапазона высота насыщается.
  waveVoice(key, pitch) {
    let v = this.voices.get(key);
    if (!v) v = this._startVoice(key, Math.round(pitch), true);
    let bend = pitch - v.note;
    if (bend > this.pbRange) bend = this.pbRange;
    else if (bend < -this.pbRange) bend = -this.pbRange;
    if (v.bend === null || Math.abs(v.bend - bend) > 0.0008) { this._pitchBend(v.ch, bend); v.bend = bend; }
  }

  // Погасить один голос по ключу.
  clearVoice(key) {
    const v = this.voices.get(key);
    if (!v) return;
    this._noteOff(v.ch, v.note);
    this._freeCh(v.ch);
    this.voices.delete(key);
  }

  // Оставить только голоса из activeKeys, остальные погасить.
  retain(activeKeys) {
    for (const k of [...this.voices.keys()]) if (!activeKeys.has(k)) this.clearVoice(k);
  }

  // Погасить все активные ноты (при сбросе/паузе).
  allNotesOff() {
    if (inPlugin) pluginAllNotesOff();
    else for (const [, v] of this.voices) this._noteOff(v.ch, v.note);
    this.voices.clear();
    this.freeChannels = Array.from({ length: 16 }, (_, i) => i);
  }
}
