#pragma once

// Гравитация n тел (порт physics.js). Все тела равноправны, сила попарная.
// Интегратор velocity Verlet (kick-drift-kick, симплектический), смягчение
// Пламмера r² → r² + ε² против взрыва на близких пролётах.
//
// Сценарий может задать свою физику (BodySystem): смягчение, масштаб времени,
// точный режим (RK4 с подшагами по ближайшему сближению — для периодических
// фигур 3 тел) и петлю: каждый период — назад в начальное состояние.
// Закреплённое тело (Body::pinned) тянет остальных, но само не движется.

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

    // Правка массы/скорости ломает периодическую фигуру — петля больше не нужна.
    void disableLoop() { sys.loopPeriod = 0; }
    bool looping() const { return sys.loopPeriod > 0; }

    BodySystem& system()             { return sys; }
    const BodySystem& system() const { return sys; }
    double time() const              { return simTime; }

private:
    void computeAccelerations();
    void verlet (double h);
    void rk4 (double h);
    double safeStep() const; // шаг точного режима: доля времени сближения ближайшей пары

    BodySystem sys;
    BodySystem initial;      // для петли
    double G = SimConstants::G;
    double soft2 = SimConstants::softening * SimConstants::softening;
    double simTime = 0;
    double loopTime = 0;
};

} // namespace tb
