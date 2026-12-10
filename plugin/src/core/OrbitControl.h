#pragma once

// 3Body MIDI: ручки орбиты. Ручка меняет не гравитацию и не массы, а форму орбиты
// тела: Size — размер (полуось a), Shape — вытянутость (эксцентриситет e). Дальше
// физику считает движок, как обычно.
//
// Орбита меряется относительно центра, который задал сценарий (Body::orbitAround —
// маска тел: одна звезда, тесная пара, все закреплённые звёзды):
//   E = ½|v − v_ц|² + Φ_центра(r),  μ = G·Σm,  a = −μ / 2E,
//   L = |(r − r_ц) × (v − v_ц)|,     e = √(1 − L² / μa).
// Для одной звезды это обычный эллипс Кеплера. Между звёздами эллипса нет, но смысл
// тот же: Size — энергия (как далеко тело уходит от звёзд), Shape — закрутка вокруг
// центра (малое e — кружит вокруг всей системы, большое — ныряет между звёздами).
//
// Переход — разовый: ручку повернули → тело за долю витка мелкими поправками скорости
// (в той точке, где оно сейчас) переводится на новую орбиту, и контроль отпускает.
// Темп — во времени симуляции: на паузе переход стоит, на ×20 идёт так же по витку.
// Пределы (Body::orbitPeriMin / orbitApoMax) не дают уронить тело на центр или увести
// за предел устойчивости — улететь ручкой нельзя.

#include "Body.h"

namespace tb {

struct OrbitShape
{
    bool valid = false;  // тело с ручками орбиты и связанной орбитой (E < 0)
    double a = 0, e = 0; // полуось и эксцентриситет
    double E = 0, L = 0; // удельные энергия и момент
    double mu = 0;       // G·масса центра
    Vec3 centre;         // центр масс центра орбиты (фокус эллипса)
    Vec3 normal;         // ось плоскости орбиты
    Vec3 periDir;        // направление на перицентр (при e ≈ 0 — на тело)
};

// Центр орбиты для тел, которым сценарий его не задал: то, вокруг чего тело реально
// летает. Самое сильное притяжение + всё, что ближе к этому центру, чем само тело;
// у самого тяжёлого тела — все остальные. Закреплённые тела — без ручек.
void assignOrbitCentres (BodySystem& sys);

// Текущая орбита тела i вокруг его центра.
OrbitShape measureOrbit (const BodySystem& sys, int i);

// Пределы орбиты тела i: перицентр не ближе peri, апоцентр не дальше apo.
// scenePeri — перицентр орбиты сценария: предел «3 радиуса центра» не дальше него (крупные тела).
void orbitLimits (const BodySystem& sys, int i, double& periMin, double& apoMax, double scenePeri = 1e300);

// Подогнать цель (a, e) под пределы: сначала уменьшается вытянутость, потом размер.
void clampOrbit (double periMin, double apoMax, double& a, double& e, bool loose = false);

constexpr double kOrbitShapeMax = 0.95;
constexpr double kOrbitSizeMin = 0.25, kOrbitSizeMax = 4.0;

class OrbitControl
{
public:
    // После сборки системы: номинальные орбиты (то, что задал сценарий) — от них
    // считаются ручки; все переходы сброшены.
    void reset (const BodySystem& sys);

    bool controllable (int i) const { return i >= 0 && i < kMaxBodies && nominal[(size_t) i].valid; }
    const OrbitShape& nominalOrbit (int i) const { return nominal[(size_t) i]; }

    // Ручки тела: shape — e (абсолютное), size — множитель номинальной полуоси (ручка × опора сцены).
    // Переход начинается, только если ручки повернули (цель — с пределами на этот момент).
    void setKnobs (const BodySystem& sys, int i, double shape, double size);

    // Шаг переходов после физики: dtSim — сколько прошло времени симуляции.
    // true — скорости правились (энергия системы изменилась).
    bool update (BodySystem& sys, double dtSim);

    bool transferring (int i) const { return active[(size_t) i]; }
    double targetA_ (int i) const { return targetA[(size_t) i]; }
    double targetE_ (int i) const { return targetE[(size_t) i]; }
    // цель упёрлась в предел: 0 — нет, 1 — край полей / устойчивость (дальняя точка), 2 — ближняя точка
    int limited (int i) const { return limit[(size_t) i]; }

private:
    std::array<OrbitShape, kMaxBodies> nominal {};
    std::array<double, kMaxBodies> targetA {}, targetE {}, elapsed {}, knobShape {}, knobSize {};
    std::array<bool, kMaxBodies> active {}, shapeMoved {}, sizeMoved {};
    std::array<int, kMaxBodies> limit {};
    std::array<Vec3, kMaxBodies> normal {}; // плоскость орбиты на старте перехода
};

} // namespace tb
