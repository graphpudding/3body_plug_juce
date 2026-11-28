#include "Simulation.h"

#include <algorithm>

namespace tb {

void Simulation::setSystem (const BodySystem& s)
{
    sys = s;
    for (int i = 0; i < sys.count; ++i)
    {
        sys[i].acceleration = {};
        if (sys[i].pinned) sys[i].velocity = {};
    }
    soft2 = sys.softening * sys.softening;
    simTime = 0;
    loopTime = 0;
    computeAccelerations();
    initial = sys;
}

void Simulation::computeAccelerations()
{
    const int n = sys.count;
    for (int i = 0; i < n; ++i)
        sys[i].acceleration = {};

    for (int i = 0; i < n; ++i)
    {
        for (int j = i + 1; j < n; ++j)
        {
            Body& a = sys[i];
            Body& b = sys[j];
            const double dx = b.position.x - a.position.x;
            const double dy = b.position.y - a.position.y;
            const double dz = b.position.z - a.position.z;
            const double r2 = dx * dx + dy * dy + dz * dz + soft2;
            // порядок операций как в physics.js — чтобы сверка с JS была точной
            const double invR = 1.0 / std::sqrt (r2);
            const double g = G * (invR / r2); // G / r³
            a.acceleration.x += g * b.mass * dx;
            a.acceleration.y += g * b.mass * dy;
            a.acceleration.z += g * b.mass * dz;
            b.acceleration.x -= g * a.mass * dx;
            b.acceleration.y -= g * a.mass * dy;
            b.acceleration.z -= g * a.mass * dz;
        }
    }
    for (int i = 0; i < n; ++i)
        if (sys[i].pinned) sys[i].acceleration = {}; // закреплённое тело не сдвинуть
}

void Simulation::verlet (double h)
{
    const double half = 0.5 * h;
    const int n = sys.count;

    for (int i = 0; i < n; ++i)
    {
        Body& b = sys[i];
        b.velocity += b.acceleration * half;
        b.position += b.velocity * h;
    }

    computeAccelerations();

    for (int i = 0; i < n; ++i)
        sys[i].velocity += sys[i].acceleration * half;
}

double Simulation::safeStep() const
{
    // 0.003 · √(r³ / G(m₁+m₂)) по самой тесной паре: на сближениях шаг мельчает
    double best = 1e300;
    for (int i = 0; i < sys.count; ++i)
        for (int j = i + 1; j < sys.count; ++j)
        {
            const Vec3 d = sys[i].position - sys[j].position;
            const double r = std::sqrt (d.x * d.x + d.y * d.y + d.z * d.z + soft2);
            const double m = std::max (sys[i].mass + sys[j].mass, 1e-9);
            best = std::min (best, std::sqrt (r * r * r / (G * m)));
        }
    return 0.003 * best;
}

void Simulation::rk4 (double h)
{
    const int n = sys.count;
    std::array<Vec3, kMaxBodies> x0, v0, kx[4], kv[4];
    for (int i = 0; i < n; ++i) { x0[(size_t) i] = sys[i].position; v0[(size_t) i] = sys[i].velocity; }

    const double c[4] { 0.0, 0.5, 0.5, 1.0 };
    for (int k = 0; k < 4; ++k)
    {
        if (k > 0)
        {
            for (int i = 0; i < n; ++i)
            {
                sys[i].position = x0[(size_t) i] + kx[k - 1][(size_t) i] * (h * c[k]);
                sys[i].velocity = v0[(size_t) i] + kv[k - 1][(size_t) i] * (h * c[k]);
            }
            computeAccelerations();
        }
        for (int i = 0; i < n; ++i)
        {
            kx[k][(size_t) i] = sys[i].velocity;
            kv[k][(size_t) i] = sys[i].acceleration;
        }
    }
    for (int i = 0; i < n; ++i)
    {
        const size_t u = (size_t) i;
        sys[i].position = x0[u] + (kx[0][u] + kx[1][u] * 2.0 + kx[2][u] * 2.0 + kx[3][u]) * (h / 6.0);
        sys[i].velocity = v0[u] + (kv[0][u] + kv[1][u] * 2.0 + kv[2][u] * 2.0 + kv[3][u]) * (h / 6.0);
    }
    computeAccelerations();
}

void Simulation::step (double dt)
{
    double h = dt * sys.timeScale;

    if (! sys.precise)
        verlet (h);
    else
    {
        // подшаги RK4; в начале шага ускорения уже посчитаны
        for (double left = h; left > 0;)
        {
            const double sub = std::min (left, std::max (safeStep(), 1e-9));
            rk4 (sub);
            left -= sub;
        }
    }

    simTime += h;

    if (sys.loopPeriod > 0 && (loopTime += h) >= sys.loopPeriod)
    {
        // фигура периодическая: через период система там же, где начинала, — убрать накопленную ошибку
        loopTime -= sys.loopPeriod;
        for (int i = 0; i < sys.count; ++i)
        {
            sys[i].position = initial[i].position;
            sys[i].velocity = initial[i].velocity;
        }
        computeAccelerations();
    }
}

double Simulation::totalEnergy() const
{
    double ke = 0, pe = 0;
    const int n = sys.count;
    for (int i = 0; i < n; ++i)
    {
        const Vec3& v = sys[i].velocity;
        ke += 0.5 * sys[i].mass * (v.x * v.x + v.y * v.y + v.z * v.z);
    }
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
        {
            const Vec3 d = sys[j].position - sys[i].position;
            const double r = std::sqrt (d.x * d.x + d.y * d.y + d.z * d.z + soft2);
            pe -= G * sys[i].mass * sys[j].mass / r;
        }
    return ke + pe;
}

void Simulation::setSpeed (int i, double speed)
{
    if (i < 0 || i >= sys.count)
        return;
    Body& b = sys[i];
    if (b.pinned) return;
    const double s = b.velocity.length();
    Vec3 dir = s > 1e-9 ? b.velocity * (1.0 / s) : Vec3 { 0, 0, 1 };
    b.velocity = dir * speed;
}

} // namespace tb
