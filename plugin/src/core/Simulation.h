#pragma once

// Гравитация n тел (порт physics.js). Все тела равноправны, сила попарная.
// Интегратор velocity Verlet (kick-drift-kick, симплектический), смягчение
// Пламмера r² → r² + ε² против взрыва на близких пролётах.

#include "Body.h"

namespace tb {

struct SimConstants
{
    static constexpr double G = 1.0;
    static constexpr double softening = 0.6;
    static constexpr double dt = 0.003;
    // 6 подшагов × 60 FPS в веб-версии → такая же скорость «времени» на ×1.
    static constexpr double stepsPerSecond = 360.0;
};

class Simulation
{
public:
    Simulation() = default;

    // Ставит систему и сразу считает ускорения (в JS-версии конструктор этого
    // не делал — первый полушаг был нулевым).
    void setSystem (const BodySystem& s);

    void step (double dt);
    double totalEnergy() const;
    void recomputeAccelerations() { computeAccelerations(); }

    // Модуль скорости тела, направление сохраняется.
    void setSpeed (int i, double speed);

    BodySystem& system()             { return sys; }
    const BodySystem& system() const { return sys; }
    double time() const              { return simTime; }

private:
    void computeAccelerations();

    BodySystem sys;
    double G = SimConstants::G;
    double soft2 = SimConstants::softening * SimConstants::softening;
    double simTime = 0;
};

} // namespace tb
