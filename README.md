# 3Body

Плагины на JUCE, в которых гравитация трёх и более тел управляет звуком.

| Плагин | Формат | Что делает |
|---|---|---|
| **3Body Pad** | VST3 + Standalone | аудиоэффект |
| **3Body MIDI** | VST3 + Standalone | генерирует ноты; см. [docs/MIDI.md](docs/MIDI.md) |
| **3Body MIDI CLAP** | CLAP | 3Body MIDI с подстройкой каждой ноты (note expression) |
| **3Body MIDI 3D** | VST3 + Standalone | 3Body MIDI с 3D-сценой на Filament (ветка `test_3d`) |

Документация: [docs/SPEC.md](docs/SPEC.md) (Pad), [docs/MIDI.md](docs/MIDI.md) и
[docs/MIDI_SPEC.md](docs/MIDI_SPEC.md) (MIDI), [docs/CONTROLS.md](docs/CONTROLS.md), [docs/TASKS.md](docs/TASKS.md).

## Что нужно

- CMake 3.22 или новее и компилятор C++17. Обычная сборка — GCC; 3D-сборке нужен clang.
- **JUCE** в `~/JUCE`. Другое место задаётся через `-DJUCE_DIR=…` или переменную `JUCE_DIR`.
- Только для CLAP: [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions) в
  `~/clap-juce-extensions` (или `-DCLAP_JUCE_DIR=…`). Если её нет, CLAP просто не собирается.
- Только для 3D: Filament **1.81.0** и clang с libc++ (см. ниже).

## Обычная сборка (Pad, MIDI, CLAP)

```bash
./build-plugin.sh            # Release; ./build-plugin.sh Debug — отладочная
```

Скрипт настраивает и собирает проект в `plugin/build/`, затем запускает `core_tests` и `midi_tests`.
На Linux он также печатает максимальную версию glibc, которую требует плагин: Flatpak-сборке Bitwig
нужна не выше 2.42.

Вручную:

```bash
cmake -S plugin -B plugin/build -DCMAKE_BUILD_TYPE=Release
cmake --build plugin/build -j
```

### Куда что попадает

| Что | Где |
|---|---|
| VST3 (ставится сам после сборки) | `~/.vst3/3Body Pad.vst3`, `~/.vst3/3Body MIDI.vst3` |
| CLAP | `~/.clap/3Body MIDI CLAP.clap` |
| Standalone 3Body MIDI | `plugin/build/ThreeBodyMidi_artefacts/Release/Standalone/3Body MIDI` |
| Standalone 3Body Pad | `plugin/build/ThreeBodyPad_artefacts/Release/Standalone/3Body Pad` |
| Тесты | `plugin/build/core_tests`, `midi_tests`, `processor_tests`, `midi_processor_tests` |

Если плагины не нужно копировать в `~/.vst3`, добавь `-DCOPY_AFTER_BUILD=OFF`. На macOS VST3
ставится в `~/Library/Audio/Plug-Ins/VST3`.

## 3D-сборка (3Body MIDI 3D, ветка `test_3d`)

Это отдельная сборка в своей папке `plugin/build-3d/`, обычная сборка от неё не меняется. Готовый
Filament для Linux собран clang + libc++, поэтому и плагин в этой сборке собирается clang + libc++ (C++20).

1. Скачать Filament 1.81.0 и распаковать в `~/filament-dl/filament`. Другое место задаётся через
   `-DFILAMENT_DIR=…`.
   ```bash
   mkdir -p ~/filament-dl && cd ~/filament-dl
   curl -fsSLO https://github.com/google/filament/releases/download/v1.81.0/filament-v1.81.0-linux.tgz
   tar xzf filament-v1.81.0-linux.tgz            # → ~/filament-dl/filament/{bin,include,lib}
   ```
   Версия должна быть **ровно 1.81.0**: материалы компилирует `matc` из того же релиза, а ассеты
   библиотеки рассчитаны на неё.
2. Настроить и собрать:
   ```bash
   cd plugin
   CC=clang CXX=clang++ cmake -B build-3d -DTHREEBODY_FILAMENT=ON -DCMAKE_BUILD_TYPE=Release
   cmake --build build-3d -j --target ThreeBodyMidi_VST3 ThreeBodyMidi_Standalone
   ```
   Отладочные хуки (см. ниже) включаются флагом `-DTHREEBODY_DEV_HOOKS=ON`.

| Что | Где |
|---|---|
| VST3 (ставится сам) | `~/.vst3/3Body MIDI 3D.vst3`; в DAW стоит рядом с обычным 3Body MIDI |
| Standalone | `plugin/build-3d/ThreeBodyMidi_artefacts/Release/Standalone/3Body MIDI 3D` |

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
THREEBODY_FAKE_AUDIO=1 "plugin/build-3d/ThreeBodyMidi_artefacts/Release/Standalone/3Body MIDI 3D"
```

| Переменная | Что делает | Нужен DEV_HOOKS |
|---|---|---|
| `THREEBODY_FAKE_AUDIO=1` | крутит processBlock по таймеру: симуляция идёт без аудиоустройства | да |
| `THREEBODY_SCENARIO=n` | открыть сценарий номер `n` (порядок — `enum Scenario` в `core/Scenarios.h`) | да |
| `THREEBODY_SNAPSHOT=/путь/shot.png` | через `THREEBODY_SNAPSHOT_MS` мс (по умолчанию 4000) сохранить снимок окна и панели | да |
| `THREEBODY_SCENE_DEV=n` | открыть Scene (dev) и выбрать телу `n` корабль (для проверок) | да |
| `THREEBODY_ASSETS=/путь` | папка библиотеки Celestial | нет |
| `THREEBODY_GL=1` | OpenGL вместо Vulkan (Linux; только Standalone, в DAW падает) | нет |
| `THREEBODY_FORCE2D=1` | рисовать 2D-сцену вместо 3D | нет |
| `THREEBODY_STATS=1` | печатать в stderr fps и время кадра | нет |

## CI

`.github/workflows/build.yml` запускается на push в `master`, `main` и `test_3d`, на pull request и
вручную. Он собирает установщики 3Body MIDI для Windows, macOS и Linux и отдельно 3Body MIDI 3D под
macOS (Metal, только arm64), Filament скачивает сам. Результаты лежат в Artifacts. Папки `materials/`
в CI нет, поэтому 3D-сборка оттуда рисует прежние виды.
Подробности — в разделе «Сборка в CI» в [docs/MIDI.md](docs/MIDI.md).
