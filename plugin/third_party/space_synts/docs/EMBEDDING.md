# Встраивание движков Space Synts в 3Body

Документ для тех, кто подключает синт к 3Body (или к другому JUCE-плагину) и
не видел этот репозиторий. Сейчас встраивается **Space Noise**. Space VA и Relax
подключатся тем же способом позже.

Идея: в 3Body появляется плагин-инструмент (рабочее имя **3Body Synth**). Он
использует ту же симуляцию и те же ноты, что 3Body MIDI, но не шлёт MIDI наружу,
а сам звучит встроенным Space Noise. Вдобавок каждый голос слышит физику
своего тела: скорость, ускорение, близость других тел, положение на сцене.

## Что получаете

| Что | Где |
|---|---|
| Движок без JUCE: голоса, эффекты, громкость | `synths/space_noise/dsp/include/space_noise/NoiseEngine.h` |
| Кадр физики, который заполняет 3Body | `core/dsp/include/space/link/PhysicsFrame.h` |
| Анализатор: сырая физика → «быстро / резко / близко / где» | `core/dsp/include/space/link/PhysicsAnalyzer.h` |
| JUCE-обвязка: ручки в APVTS хоста с префиксом, 17 пресетов, движок | `synths/space_noise/embed/SpaceNoiseEmbedded.h` |
| Рабочий пример хоста (минимальный «3Body Synth») | `tools/embed_demo/ExampleHost.h` |
| Записанные полёты 3Body для проверки | `tests/fixtures/3body/` |

Физику в звук превращает этот репозиторий. 3Body только копирует числа
из `tb::BodySystem` в `PhysicsFrame`. Нормировку и подбор звука можно менять
здесь, не трогая код 3Body.

## 1. Подключение (CMake)

```cmake
# После add_subdirectory(${JUCE_DIR} ...) — нужен ваш JUCE, наш не тянется.
set(SPACE_SYNTS_DIR $ENV{HOME}/Documents/work/music_software/space_synts)  # или -DSPACE_SYNTS_DIR=...
add_subdirectory(${SPACE_SYNTS_DIR}/embed ${CMAKE_BINARY_DIR}/space_synts)

target_link_libraries(ThreeBodySynth PRIVATE
    SpaceSynts::Noise              # движок + обвязка + пресеты
    juce::juce_audio_processors)   # у цели уже есть — SpaceSynts::Noise его не линкует сам
```

- `embed/CMakeLists.txt` не создаёт плагинов, тестов и целей JUCE. Он объявляет
  только две INTERFACE-библиотеки: `SpaceSynts::DSP` (заголовки без JUCE) и
  `SpaceSynts::Noise`. Три `.cpp` этой обвязки компилируются внутри вашей цели,
  с вашим JUCE и вашими флагами.
- **Стандарт: C++17 или новее.** Проверено на JUCE 9 из `~/JUCE` с gcc C++17,
  а также с clang и libc++ (как в 3D-сборке).
- Если у проекта нет `project(... VERSION ...)`, то `juce_add_*` потребует VERSION:
  это требование JUCE, а не наше.
- **glibc.** Мы добавляем только заголовки и libm, без новых библиотек. После
  сборки всё равно проверьте потолок glibc (Flatpak Bitwig ≤ 2.42), как это
  делает `build-plugin.sh`.

## 2. Классы и потоки

```cpp
#include "SpaceNoiseEmbedded.h"   // тянет NoiseEngine.h, PhysicsFrame.h, PhysicsAnalyzer.h
using space::noise_plugin::SpaceNoiseEmbedded;
using space::link::PhysicsFrame;
```

| Вызов | Поток | Когда |
|---|---|---|
| `SpaceNoiseEmbedded::addParameters(layout, "sn_")` | любой | при сборке `ParameterLayout`, до создания APVTS |
| `noise.attach(apvts, "sn_")` | message | один раз, после создания APVTS (в конструкторе процессора) |
| `noise.applyPreset(i)`, `getNumPresets()`, `getPresetName(i)` | message | выбор пресета в UI |
| `noise.prepare(sampleRate, maxBlock)` | — | `prepareToPlay` |
| `noise.beginBlock(&frame)` | audio | раз в блок, до любого рендера |
| `noise.engine().noteOn(note, vel, body)` / `noteOff(note, body)` | audio | по событиям нот |
| `noise.engine().setBodyPitch(body, semitones)` | audio | подтяжка ноты (сейчас это бенд 3Body MIDI). Действует сразу на звучащие ноты тела и на следующие его ноты; отпущенные хвосты не гнутся |
| `noise.render(l, r, n)` | audio | пишет n сэмплов (не добавляет); n любое |
| `noise.resetAll()` | audio | смена сценария / Reset: отпускает все ноты (хвосты доигрывают без щелчка), забывает состояние тел и привычки анализатора |
| `noise.getTailSeconds()` | любой | для `getTailLengthSeconds()` |

В аудиопотоке нет аллокаций, локов и логов: всё в фиксированных массивах.
`beginBlock` копирует кадр, поэтому хранить его после вызова не нужно.

## 3. Как это выглядит в 3Body Synth

Полный компилируемый пример: `tools/embed_demo/ExampleHost.h`. Ниже то же самое,
но для настоящего цикла 3Body MIDI. Он режет блок на куски по 32 сэмпла
(`kChunk`): в каждом куске шаги симуляции, затем `MidiVoices::update`, затем
события.

```cpp
// --- конструктор ---
ThreeBodySynth::ThreeBodySynth()
    : state(*this, nullptr, "STATE", makeLayout())
{
    noise.attach(state);              // префикс "sn_" по умолчанию
}
static ParameterLayout makeLayout()
{
    ParameterLayout layout;
    addThreeBodyParameters(layout);   // ваши параметры (Params.h / MidiParams.h)
    SpaceNoiseEmbedded::addParameters(layout);
    return layout;
}

// --- prepareToPlay ---
noise.prepare(sampleRate, maxBlock);

// --- processBlock ---
PhysicsFrame frame;
fillFrame(frame, sim.system(), paused, numSamples / sampleRate);   // см. ниже
noise.beginBlock(&frame);

for (int pos = 0; pos < numSamples; pos += kChunk)
{
    const int n = std::min(kChunk, numSamples - pos);
    // ... шаги sim.step() как сейчас ...
    voices.update(sys, params, n / sampleRate, events);   // те же ноты, что у 3Body MIDI
    for (const auto& ev : events)                         // вместо отправки в MidiBuffer:
        sendToEngine(ev);
    noise.render(left + pos, right + pos, n);
}
```

Заполнение кадра (тело i в кадре = тело i в `BodySystem`):

```cpp
void fillFrame(PhysicsFrame& f, const tb::BodySystem& sys, bool paused, double blockSeconds)
{
    f.count = std::min(sys.count, PhysicsFrame::kMaxBodies);
    f.paused = paused;                 // Run off или Stop в DAW
    f.blockSeconds = blockSeconds;     // аудиовремя блока, не время симуляции
    for (int i = 0; i < f.count; ++i)
    {
        const auto& b = sys.bodies[i];
        auto& o = f.bodies[i];
        o.role = static_cast<PhysicsFrame::Role>(static_cast<int>(b.role)); // Carrier 0, Extractor 1, Mute 2
        o.mass = b.mass;
        o.position[0] = b.position.x;     o.position[1] = b.position.y;     o.position[2] = b.position.z;
        o.velocity[0] = b.velocity.x;     o.velocity[1] = b.velocity.y;     o.velocity[2] = b.velocity.z;
        o.acceleration[0] = b.acceleration.x; o.acceleration[1] = b.acceleration.y; o.acceleration[2] = b.acceleration.z;
    }
}
```

### Ноты: каждой нужен номер тела

Движку нужен номер тела, которое играет ноту (метка `body`). По нему голос
следует физике своего тела. Одинаковые ноты разных тел звучат разными голосами,
и одно тело не обрывает ноту другого.

В `MidiEvent` у 3Body номера тела сейчас нет (`MidiVoices::Voice::body` закрыт).
Варианты, от лучшего:

1. **Добавить `int body` в `MidiEvent`** и заполнять его в `MidiVoices` там, где
   событие создаётся. Тогда `sendToEngine` тривиален:
   ```cpp
   switch (ev.type) {
       case MidiEvent::NoteOn:  noise.engine().noteOn(ev.data1, ev.data2 / 127.0f, ev.body); break;
       case MidiEvent::NoteOff: noise.engine().noteOff(ev.data1, ev.body); break;
       case MidiEvent::PitchBend:                      // 0..16383, центр 8192, диапазон ±1 полутон
           noise.engine().setBodyPitch(ev.body, (ev.data1 - 8192) / 8192.0f); break;
       default: break;                                  // RPN / CC движку не нужны
   }
   ```
2. **Режим Channels и `ChannelMap.single`**: канал → тело (без Split это
   однозначно). Так сделаны записи в `tests/fixtures/3body`.

Режим MPE во встроенном синте не нужен: метки тел заменяют каналы.

Порядок событий при смене кольца у 3Body: note-off старой, bend, note-on новой,
всё в одном куске. Движок это поддерживает: новая нота сразу звучит на новой
высоте и с текущими Intensity и панорамой своего тела (проверено тестом при
блоке 4096). Intensity и панорама обновляются раз в блок, в `beginBlock`. В режиме Channels созвучие одного
тела (тело в двух полях) получает общий бенд, и `setBodyPitch` работает так же:
подтяжка общая на все голоса тела.

### Жизненный цикл

| Что происходит в 3Body | Что вызвать |
|---|---|
| Run off (пауза плагина), ноты держатся | `frame.paused = true`. Голоса держат последнее состояние, «привычки» физики не обновляются |
| Stop в DAW | `noise.engine().allNotesOff()` + `frame.paused = true` |
| Play после Stop | обычные кадры, `paused = false` |
| Bypass | `allNotesOff()` |
| Reset, смена сценария, randomize или seed | `noise.resetAll()`: ноты отпускаются, состояние тел и привычки анализатора с нуля |
| Смена ролей или Split | `allNotesOff()` (как сейчас в 3Body MIDI) |
| `prepareToPlay` повторно | `noise.prepare(...)`: тоже сбрасывает анализатор |

## 4. Кадр физики (`PhysicsFrame`, версия 1)

| Поле | Единицы | Откуда в 3Body |
|---|---|---|
| `version` | — | не трогать (= `kVersion`). Чужая версия игнорируется |
| `count` | 0..16 | `sys.count` |
| `paused` | bool | Run off или Stop в DAW |
| `blockSeconds` | секунды **аудио** | `numSamples / sampleRate` |
| `bodies[i].role` | Carrier 0, Sounding 1, Silent 2 | `tb::Role` (Carrier, Extractor, Mute), числа те же |
| `bodies[i].mass` | единицы симуляции | `Body::mass` |
| `bodies[i].position[3]` | единицы симуляции | `Body::position` |
| `bodies[i].velocity[3]` | единицы симуляции | `Body::velocity` |
| `bodies[i].acceleration[3]` | единицы симуляции | `Body::acceleration` |

Единицы симуляции и `timeScale` сценария можно не пересчитывать: анализатор
сравнивает каждую величину с её же обычным значением.

Если структура изменится, увеличим `kVersion`. Тогда старый код 3Body
перестанет управлять голосами (но не сломает звук), пока его не обновят.

## 5. Что синт делает с физикой

`PhysicsAnalyzer` (здесь, не в 3Body) превращает кадр в четыре числа на тело:

| Величина | Как считается | 0.5 значит |
|---|---|---|
| `speed` | log₂(\|v\| / обычная \|v\|) → 0..1 | скорость как обычно для этого тела |
| `accel` | то же для \|a\| | обычное ускорение; ~1 — резкий поворот у тяжёлого тела |
| `closeness` | то же для расстояния до ближайшего тела, наоборот | обычная дистанция; ~1 — сближение |
| `pan` | x / размах сцены по x | −1..1 |

`pan` берётся из координаты x **симуляции** относительно начала координат, а не
из того, что видно на экране. Камера в 3D может вращаться, а комета, например,
почти всё время слева от Солнца (x < 0), поэтому звучит слева. Если нужна
панорама «как на экране», заполняйте `position` в координатах камеры или
уменьшите ручку Position > Pan.

- «Обычное» значение — скользящее геометрическое среднее за ~30 с. Вдвое
  больше обычного даёт ≈0.82, вдвое меньше ≈0.18.
- Так выбрано по реальным траекториям. Скорость меняется в разы (Figure-8:
  0.2–0.5; комета: 1.4–17.5), а ускорение — в тысячи (Butterfly: от 5·10⁻⁴ до 2).
  Деление на среднее упиралось бы в потолок, логарифм — нет.
- Сближение (`closeness` выше 0.85, гистерезис до 0.7) ещё и считается:
  `analyzer().getEncounterCount()`. Пригодится для событий в Relax.

Дальше Space Noise добавляет к ручке **Intensity** каждого голоса

    2 · (Speed·(speed−0.5) + Acceleration·(accel−0.5) + Closeness·(closeness−0.5))

и ставит баланс по `pan`. Intensity — главный «газ» каждого пресета: у Rocket
Engine это рёв и яркость, у Hull Impacts — плотность ударов и т.д. Поэтому
физика сразу работает во всех 17 пресетах. Изменения сглаживаются внутри
голоса (~30 мс), так что размер блока роли не играет.

Четыре ручки встроенного режима (в группе Space Noise):

| ID (с префиксом) | Имя | По умолчанию |
|---|---|---|
| `sn_phys_speed` | Physics: Speed > Intensity | 50 % |
| `sn_phys_accel` | Physics: Acceleration > Intensity | 25 % |
| `sn_phys_close` | Physics: Closeness > Intensity | 35 % |
| `sn_phys_pan` | Physics: Position > Pan | 70 % |

Все на нуле — звук как у обычного Space Noise.

## 6. Параметры, пресеты, состояние

- `addParameters` добавляет группу «Space Noise» со всеми параметрами Space
  Noise (их ~80) и четырьмя ручками физики. ID — наши, с префиксом:
  `sn_noise_level`, `sn_flt_cutoff`, … Полный список — макрос
  `SPACE_NOISE_PARAMS` в `synths/space_noise/src/Parameters.h`.
  **ID не переименовывать**: по ним сохраняется состояние.
- Состояние сохраняется вместе с APVTS хоста (`copyState` / `replaceState`),
  отдельно ничего делать не нужно.
- `applyPreset(i)` сбрасывает параметры Space Noise к значениям по умолчанию
  и ставит значения пресета. Ручки физики и ваши параметры не трогает. Номер
  выбранного пресета храните сами, если он нужен в UI.
- Пресеты: 0 Init, 1 Rocket Engine, 2 Re-entry, 3 Ship Hum / Reactor,
  4 Airlock / Thrusters, 5 Cosmic Radio, 6 Pulsar, 7 Dawn Chorus, 8 Telemetry,
  9 Falling Sand, 10 Black Hole, 11 Solar Wind, 12 Europa Ice, 13 Starfield,
  14 Deep Space Drone, 15 Meteor Shower, 16 Geiger Counter, 17 Hull Impacts.
- Можно подключить и `space::plugin::SynthEditor`-подобный UI, но проще
  показать группу «Space Noise» стандартными средствами вашего UI.

## 7. Проверка интеграции

Эталон: **Rocket Engine (пресет 1), запись `comet_2`, 48 кГц, блок 512, 60 с,
физика с ручками по умолчанию → RMS левого канала −25.9 dB.** Такое же число
дают `tools/embed_demo` в этом репозитории и отдельный проект с JUCE из
`~/JUCE`, собранный gcc C++17 и clang + libc++.

```bash
# в space_synts (после cmake --build build):
build/tools/embed_demo/embed_demo_artefacts/Release/embed_demo \
    tests/fixtures/3body comet_2 /tmp/out 1          # + WAV в /tmp/out
# флаги: --no-physics, --block N, --no-wav; пресеты списком "1,10,17"
```

**Запас по громкости.** С физикой Intensity иногда уходит выше, чем задумано в
пресете, поэтому пики громче. На записях несколько пресетов доходят до
−1.5 dB, а Hull Impacts на Butterfly — до 0 dB. Это мягко скругляет выходной
ограничитель движка (без цифрового перегруза), но запаса нет. Если в 3Body
Synth есть свой выходной гейн, оставьте у него 3–6 dB запаса.

Чтобы сверить свой 3Body Synth, прогоните ту же запись через свой
`processBlock` (как в `tools/embed_demo/Main.cpp`) и сравните RMS.

Что показали записи (корреляция по полусекундам между скоростью кометы и звуком):

| Пресет | С физикой | Без физики |
|---|---|---|
| Rocket Engine: скорость ↔ яркость | 0.86 | 0.04 |
| Hull Impacts: скорость ↔ громкость | 0.66 | 0.05 |

Тесты (`build/tests/space_dsp_tests "[embed]"`) проверяют:
- одинаковые ноты двух тел — два голоса;
- без физики звук побитово как у обычного движка;
- анализатор на реальных полётах (комета даёт сближение, пауза замораживает);
- блок 32 и блок 4096 звучат одинаково (±1.5 dB по секундам);
- смена кольца при блоке 4096: новая нота сразу на новой высоте (±15 центов);
- `resetBodies` (внутри `resetAll`) не щёлкает.

Записи сделаны `tools/tb_dump/tb_dump.cpp`. Он собирает `threebody_core`
из репозитория 3Body (только чтение) и повторяет цикл `processBlock` 3Body MIDI.
Команда сборки — в шапке файла.

## 8. Space VA

Встраивается так же: `SpaceSynts::VA`, класс `space::va_plugin::SpaceVAEmbedded`
(`synths/space_va/embed/SpaceVAEmbedded.h`), движок без JUCE — `space::va::VaEngine`.
Префикс по умолчанию `va_`. Без физики VaEngine звучит бит в бит как цепочка плагина
Space VA (тест `[va]`). Физика в VA: положение тела — панорама (`va_phys_pan`), скорость
и ускорение (резкие повороты) — ярче фильтр (`va_phys_speed`, `va_phys_accel`, ±24 полутона
на всю ручку). Сближения в VA не используются.
`space_va/src` в путь включения не добавляется (там `Parameters.h` / `Presets.h` с теми же
именами, что у Noise) — обвязка VA включает их по относительному пути, оба движка можно
линковать в одну цель.

У обеих обвязок есть `setBodyPhysics(body, amount)` (аудиопоток): доля физики тела,
1 — как ручки инструмента, 0 — тело звук не трогает. Нужна хосту, где один инструмент
играют несколько тел (3Body: синт у поля носителя, у каждого тела своя доля).

## 9. Чего пока нет

- Relax получит тот же `PhysicsFrame` и `PhysicsAnalyzer` и будет использовать счётчик сближений.
- Физика ведёт только Intensity и баланс. Матрицы «любой источник → любой
  параметр» нет. Раскладка по пресетам и общие значения ручек подбирались по
  цифрам, на слух ещё не проверены.
- Один экземпляр движка: все тела звучат одним пресетом. Разные пресеты на
  разные тела — это несколько `SpaceNoiseEmbedded` с разными префиксами
  (`"sn1_"`, `"sn2_"`) и раздачей нот по телам. Работать это должно, но не
  проверялось.
