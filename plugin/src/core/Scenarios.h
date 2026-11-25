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
    NumScenarios
};

constexpr int kNumScenarios = (int) Scenario::NumScenarios;

const char* scenarioLabel (Scenario s);

// randomize: масса ×0.4…×2.2 и разброс позиций; seed задаёт вариант (1, 2, …).
// Центр масс сдвигается в начало координат, суммарный импульс обнуляется.
BodySystem buildScenario (Scenario s, bool randomize = false, std::uint32_t seed = 1);

// Детерминированный ГПСЧ mulberry32 (как в JS), строго на uint32_t.
struct Mulberry32
{
    explicit Mulberry32 (std::uint32_t seed) : a (seed) {}
    double next();
    std::uint32_t a;
};

} // namespace tb
