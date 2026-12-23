#pragma once

// Сценарии начальных условий (порт config.js). Детерминированы: одинаковые
// аргументы → одинаковая система, поэтому их можно собирать и в аудиопотоке
// (без аллокаций), и в UI (для базовых значений слайдеров).

#include "Body.h"

namespace tb {

// Номер сценария сохраняется в проектах DAW (ThreeBody MIDI, "System/scenario"):
// новые сценарии — только в конец (перед NumScenarios), существующие не переставлять и не удалять.
enum class Scenario : int
{
    Figure8 = 0,
    BinaryPulsar,
    DoubleBinary,
    StarPlanets,
    SolarSystem,
    Swarm,

    // ── 3Body MIDI: фигуры 3 тел (равные массы, точная гравитация, петля по периоду) ──
    FigFigure8,
    FigLagrange,
    FigEuler,
    FigButterfly1,
    FigButterfly2,
    FigButterfly3,
    FigMoth1,
    FigMoth2,
    FigMoth3,
    FigBumblebee,
    FigDragonfly,
    FigGoggles,
    FigYinYang1,
    FigYinYang2,
    FigYarn,

    // ── 3Body MIDI: музыкальные системы (вытянутые орбиты под ноты) ──
    MusComet,
    MusResonance21,
    MusResonance32,
    MusCanon,
    MusMoon,
    MusTwoKeys,
    MusChords,
    MusPendulum,
    MusBreathing,
    MusEnsemble,

    // ── 3Body MIDI: тело между звёздами (звёзды крутятся жёсткой фигурой, странник — на периодической орбите) ──
    BtwTwoStar8,
    BtwWeave,
    BtwSwing,
    BtwTriangle,
    BtwLine,
    BtwThreeKeys,
    BtwTwoBodies,
    BtwBinaryWanderer,

    // ── 3Body MIDI: космические фигуры — вольные версии фигур 3 тел с крупными телами: планета и луны на
    // настоящих (кеплеровских, лагранжевых, периодических) орбитах, тела не проходят друг сквозь друга ──
    CosFigure8,
    CosLagrange,
    CosEuler,
    CosButterfly1,
    CosButterfly2,
    CosButterfly3,
    CosMoth1,
    CosMoth2,
    CosMoth3,
    CosBumblebee,
    CosDragonfly,
    CosGoggles,
    CosYinYang1,
    CosYinYang2,
    CosYarn,

    NumScenarios
};

constexpr int kNumScenarios = (int) Scenario::NumScenarios;
constexpr int kNumPadScenarios = (int) Scenario::Swarm + 1; // 3Body Pad видит только классические
constexpr int kFirstFigure = (int) Scenario::FigFigure8;
constexpr int kFirstMusic = (int) Scenario::MusComet;
constexpr int kFirstBetween = (int) Scenario::BtwTwoStar8;
constexpr int kFirstCosmic = (int) Scenario::CosFigure8;

const char* scenarioLabel (Scenario s);

// 3Body MIDI: гармония системы по умолчанию — лад (индекс) и тоника (MIDI-нота). При выборе сцены
// MidiProcessor::loadScenario ставит их в параметры Scale и Root; тела без своего лада и тоники берут их из
// ручек, так что ручки показывают то, что звучит, и меняют всю систему. В тела гармония не вшивается
// (до 2026-12-23 вшивалась, и ручки ничего не меняли — docs/MIDI.md, «Гармония системы»).
struct SystemHarmony { int scale = 4; int root = 48; }; // по умолчанию — значения параметров по умолчанию
SystemHarmony systemHarmony (Scenario s);

// randomize: масса ×0.4…×2.2 и разброс позиций; seed задаёт вариант (1, 2, …).
// Центр масс сдвигается в начало координат, суммарный импульс обнуляется.
// forMidi — раскладка 3Body MIDI: тела не сближаются критично (классика — лёгкие планеты и т. п.).
// 3Body Pad строит классические сценарии без неё — как всегда.
BodySystem buildScenario (Scenario s, bool randomize = false, std::uint32_t seed = 1, bool forMidi = false);

// Детерминированный ГПСЧ mulberry32 (как в JS), строго на uint32_t.
struct Mulberry32
{
    explicit Mulberry32 (std::uint32_t seed) : a (seed) {}
    double next();
    std::uint32_t a;
};

} // namespace tb
