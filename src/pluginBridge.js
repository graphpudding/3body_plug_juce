// ─────────────────────────────────────────────────────────────────────────────
// Мост в JUCE-плагин (Bitwig). Когда UI открыт внутри плагина, window.__JUCE__
// присутствует, и мы шлём note-on/off нативным функциям в реальном времени
// (см. plugin/src/PluginEditor.h). В обычном браузере всё вырождается в no-op,
// а звук идёт через Web MIDI — так одно и то же приложение работает и там, и там.
// ─────────────────────────────────────────────────────────────────────────────

export const inPlugin =
  typeof window !== 'undefined' && window.__JUCE__ !== undefined;

let nextResultId = 0;

function callNative(name, ...params) {
  if (!inPlugin) return;
  try {
    window.__JUCE__.backend.emitEvent('__juce__invoke', {
      name,
      params,
      resultId: nextResultId++,
    });
  } catch (e) {
    console.warn(`[pluginBridge] ${name} error:`, e);
  }
}

export function pluginNoteOn(midi, velocity, channel = 0) {
  callNative('noteOn', midi, velocity, channel);
}

export function pluginNoteOff(midi, channel = 0) {
  callNative('noteOff', midi, channel);
}

export function pluginPitchBend(value14, channel = 0) {
  callNative('pitchBend', value14, channel);
}

export function pluginCC(cc, value, channel = 0) {
  callNative('cc', cc, value, channel);
}

export function pluginAllNotesOff() {
  callNative('allNotesOff');
}

export function saveState(json) {
  callNative('saveState', json);
}

export function requestStateRestore() {
  callNative('requestState');
}

// Подписка на транспорт хоста (bpm/isPlaying/ppq). Пригодится для квантизации.
export function onTransportUpdate(callback) {
  if (!inPlugin) return () => {};
  try {
    const juce = window.__JUCE__;
    const id = juce.backend.addEventListener('transportUpdate', (d) =>
      callback({
        bpm: d?.bpm ?? 120,
        isPlaying: d?.isPlaying ?? false,
        ppqPosition: d?.ppqPosition ?? 0,
      }),
    );
    return () => { try { juce.backend.removeEventListener(id); } catch (_) {} };
  } catch (e) {
    console.warn('[pluginBridge] onTransportUpdate error:', e);
    return () => {};
  }
}

export function onStateRestore(callback) {
  if (!inPlugin) return () => {};
  try {
    const juce = window.__JUCE__;
    const id = juce.backend.addEventListener('stateRestore', (d) => {
      const json = d?.json;
      callback(typeof json === 'string' && json.length > 0 ? json : null);
    });
    return () => { try { juce.backend.removeEventListener(id); } catch (_) {} };
  } catch (e) {
    console.warn('[pluginBridge] onStateRestore error:', e);
    return () => {};
  }
}
