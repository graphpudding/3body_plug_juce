#pragma once

// Сценарии начальных условий (порт config.js). Детерминированы: одинаковые
// аргументы → одинаковая система, поэтому их можно собирать и в аудиопотоке
// (без аллокаций), и в UI (для базовых значений слайдеров).

#include "Body.h"

namespace tb {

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

    // ── 3Body MIDI: тело между звёздами (звёзды закреплены — тело вечно петляет между ними) ──
    BtwTwoStar8,
    BtwWeave,
    BtwSwing,
    BtwTriangle,
    BtwLine,
    BtwThreeKeys,
    BtwTwoBodies,
    BtwBinaryWanderer,

    NumScenarios
};

constexpr int kNumScenarios = (int) Scenario::NumScenarios;
constexpr int kNumPadScenarios = (int) Scenario::Swarm + 1; // 3Body Pad видит только классические
constexpr int kFirstFigure = (int) Scenario::FigFigure8;
constexpr int kFirstMusic = (int) Scenario::MusComet;
constexpr int kFirstBetween = (int) Scenario::BtwTwoStar8;

const char* scenarioLabel (Scenario s);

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
