#include "Simulation.h"

namespace tb {

void Simulation::setSystem (const BodySystem& s)
{
    sys = s;
    for (int i = 0; i < sys.count; ++i)
        sys[i].acceleration = {};
    simTime = 0;
    computeAccelerations();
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
}

void Simulation::step (double dt)
{
    const double half = 0.5 * dt;
    const int n = sys.count;

    for (int i = 0; i < n; ++i)
    {
        Body& b = sys[i];
        b.velocity += b.acceleration * half;
        b.position += b.velocity * dt;
    }

    computeAccelerations();

    for (int i = 0; i < n; ++i)
        sys[i].velocity += sys[i].acceleration * half;

    simTime += dt;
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
    const double s = b.velocity.length();
    Vec3 dir = s > 1e-9 ? b.velocity * (1.0 / s) : Vec3 { 0, 0, 1 };
    b.velocity = dir * speed;
}

} // namespace tb
