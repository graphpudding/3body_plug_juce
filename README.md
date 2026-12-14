# 3Body

Плагины на JUCE, в которых гравитация трёх и более тел управляет звуком.

| Плагин | Формат | Что делает |
|---|---|---|
| **3Body Pad** | VST3 + Standalone | аудиоэффект |
| **ThreeBody MIDI** (до 0.3.1 — 3Body MIDI) | VST3 + Standalone | 3D-сцена на Filament, генерирует ноты, встроенные синты; см. [docs/MIDI.md](docs/MIDI.md) |

Документация: [docs/SPEC.md](docs/SPEC.md) (Pad), [docs/MIDI.md](docs/MIDI.md) и
[docs/MIDI_SPEC.md](docs/MIDI_SPEC.md) (MIDI), [docs/CONTROLS.md](docs/CONTROLS.md), [docs/TASKS.md](docs/TASKS.md).

## Что нужно

- CMake 3.22 или новее и clang с libc++ (C++20); на Windows — MSVC.
- **JUCE** в `~/JUCE`. Другое место задаётся через `-DJUCE_DIR=…` или переменную `JUCE_DIR`.
- **Filament ровно 1.81.0** в `~/filament-dl/filament`. Другое место — `-DFILAMENT_DIR=…` или переменная
  `FILAMENT_DIR`. Материалы компилирует `matc` из того же релиза, поэтому другая версия не подойдёт.
  ```bash
  mkdir -p ~/filament-dl && cd ~/filament-dl
  curl -fsSLO https://github.com/google/filament/releases/download/v1.81.0/filament-v1.81.0-linux.tgz
  tar xzf filament-v1.81.0-linux.tgz            # → ~/filament-dl/filament/{bin,include,lib}
  ```

## Сборка

```bash
./build-plugin.sh            # Release; ./build-plugin.sh Debug — отладочная
```

Скрипт собирает оба плагина в `plugin/build-3d/` и прогоняет тесты. На Linux он также печатает
максимальную версию glibc, которую требует плагин: Flatpak-сборке Bitwig нужна не выше 2.42.

Вручную, только ThreeBody MIDI:

```bash
CC=clang CXX=clang++ cmake -S plugin -B plugin/build-3d -DCMAKE_BUILD_TYPE=Release
cmake --build plugin/build-3d -j --target ThreeBodyMidi_VST3 ThreeBodyMidi_Standalone
```

| Что | Где |
|---|---|
| VST3 (ставится сам после сборки) | `~/.vst3/ThreeBody MIDI.vst3`, `~/.vst3/3Body Pad.vst3` |
| Standalone ThreeBody MIDI | `plugin/build-3d/ThreeBodyMidi_artefacts/Release/Standalone/ThreeBody MIDI` |
| Standalone 3Body Pad | `plugin/build-3d/ThreeBodyPad_artefacts/Release/Standalone/3Body Pad` |
| Тесты | `plugin/build-3d/core_tests`, `midi_tests`, `processor_tests`, `midi_processor_tests` |

Если плагины не нужно копировать в `~/.vst3`, добавь `-DCOPY_AFTER_BUILD=OFF`. На macOS VST3
ставится в `~/Library/Audio/Plug-Ins/VST3`. Отладочные хуки (см. ниже) — `-DTHREEBODY_DEV_HOOKS=ON`.

Бэкенд рендера: Vulkan на Linux и Windows, Metal на macOS. Материалы сцены (`plugin/src/ui3d/materials/*.mat`)
при сборке компилируются через `matc` и вшиваются в плагин.

**Bitwig.** Bitwig держит в памяти загруженный `.so`, пока не закрыт полностью. После пересборки его
нужно перезапустить целиком, иначе в проекте останется старая версия.

### Библиотека ассетов Celestial (вид 3D-сцены)

Звёзды, планеты, корабли, окружения и их материалы лежат в `materials/celestial_asset_library/`.
Эта папка **не хранится в git** (`/materials/` в `.gitignore`, около 260 МБ). Пока виды подбираются,
плагин читает ассеты прямо из неё:

- папку указывают в окне **Scene (dev)** кнопкой *Folder…* или переменной `THREEBODY_ASSETS=/путь`;
- если папки нет (например, в сборке из CI), сцена рисуется прежними видами.

**Scene (dev)** — кнопка в панели плагина; работает и в DAW, и в Standalone. В окне:
- окружение текущего сценария;
- у каждого тела — ассет (звезда, планета или корабль), размер и вращение;
- общие ручки вида: свет, bloom, оболочки нот, корабль, след, небо.

Правки сохраняются в `~/.config/3BodyMIDI3D/visuals.json` (на macOS —
`~/Library/Application Support/3BodyMIDI3D/visuals.json`). Кнопка *Copy values* копирует таблицу в JSON;
её вставляют в `kDefaults` в `plugin/src/ui3d/Celestial.cpp`, и она становится видом по умолчанию.

### Standalone и переменные окружения (3D)

У Standalone на Linux обычно не открывается аудиоустройство, и симуляция стоит на месте. Чтобы тела
летали без звуковой карты, нужна сборка с `-DTHREEBODY_DEV_HOOKS=ON`:

```bash
THREEBODY_FAKE_AUDIO=1 "plugin/build-3d/ThreeBodyMidi_artefacts/Release/Standalone/ThreeBody MIDI"
```

| Переменная | Что делает | Нужен DEV_HOOKS |
|---|---|---|
| `THREEBODY_FAKE_AUDIO=1` | крутит processBlock по таймеру: симуляция идёт без аудиоустройства | да |
| `THREEBODY_SCENARIO=n` | открыть сценарий номер `n` (порядок — `enum Scenario` в `core/Scenarios.h`) | да |
| `THREEBODY_SNAPSHOT=/путь/shot.png` | через `THREEBODY_SNAPSHOT_MS` мс (по умолчанию 4000) сохранить снимок окна и панели | да |
| `THREEBODY_SCENE_DEV=n` | открыть Scene (dev) и выбрать телу `n` корабль (для проверок) | да |
| `THREEBODY_ASSETS=/путь` | папка библиотеки Celestial | нет |
| `THREEBODY_GL=1` | OpenGL вместо Vulkan (Linux; только Standalone, в DAW падает) | нет |
| `THREEBODY_FORCE2D=1` | рисовать плоскую схему вместо 3D-сцены | нет |
| `THREEBODY_STATS=1` | печатать в stderr fps и время кадра | нет |

## CI

`.github/workflows/build.yml` запускается на push в `master`, `main` и `test_3d`, на pull request и
вручную. Он собирает установщики ThreeBody MIDI для Windows, macOS (только arm64) и Linux, Filament
скачивает сам. Результаты лежат в Artifacts. Папки `materials/`
в CI нет, поэтому 3D-сборка оттуда рисует прежние виды.
Подробности — в разделе «Сборка в CI» в [docs/MIDI.md](docs/MIDI.md).
