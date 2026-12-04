#pragma once

#include "PhysicsFrame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace space::link
{

// Что тело "делает" прямо сейчас, в удобных для звука единицах.
// (Имена без near/far: в windows.h это макросы.)
struct BodyDrive
{
    bool present = false;
    float speed = 0.5f; // 0..1, 0.5 — обычная скорость этого тела
    float accel = 0.5f; // 0..1, 0.5 — обычное ускорение; ~1 — резкий поворот у тяжёлого тела
    float closeness = 0.5f; // 0..1, 0.5 — обычное расстояние до ближайшего тела; ~1 — сближение
    float pan = 0.0f;   // -1..1 — положение по X на сцене относительно её размаха
};

// Превращает сырую физику в BodyDrive.
//
// Нормировка относительная: каждая величина сравнивается со своим "обычным"
// значением для этого тела (скользящее геометрическое среднее за ~30 с) и
// переводится в 0..1 по логарифму отношения:
//
//     значение = обычное     -> 0.5
//     вдвое больше           -> ~0.82
//     вдвое меньше           -> ~0.18
//
// Так одно и то же работает и в Figure-8 (скорости 0.2..0.5), и у кометы
// (1.4..17.5), и у Butterfly (ускорение от 5e-4 до 2 — хвост в тысячи раз:
// деление на обычное среднее упёрлось бы в потолок, логарифм — нет).
// Это выбрано по реальным траекториям 3Body (см. docs/EMBEDDING.md).
//
// На паузе ничего не обновляется: тела замерли, их векторы скорости — нет.
class PhysicsAnalyzer
{
public:
    static constexpr int kMaxBodies = PhysicsFrame::kMaxBodies;

    // Сброс "обычных" значений — при смене сценария / Reset.
    void reset() noexcept
    {
        for (auto& s : state)
            s = {};
        for (auto& d : drives)
            d = {};
        extentX = 0.0;
        encounters = 0;
    }

    const std::array<BodyDrive, kMaxBodies>& update(const PhysicsFrame& f) noexcept
    {
        if (f.version != PhysicsFrame::kVersion)
            return drives; // чужая версия структуры — лучше ничего, чем мусор
        const int count = std::clamp(f.count, 0, kMaxBodies);
        for (int i = count; i < kMaxBodies; ++i)
            drives[static_cast<std::size_t>(i)].present = false;
        if (f.paused || count == 0)
            return drives;

        const double dt = std::clamp(f.blockSeconds, 0.0, 1.0);
        const double k = 1.0 - std::exp(-dt / kHabitSeconds);

        // Размах сцены по X: быстро растёт, медленно (минуты) сжимается.
        double maxAbsX = 0.0;
        for (int i = 0; i < count; ++i)
            maxAbsX = std::max(maxAbsX, std::fabs(f.bodies[static_cast<std::size_t>(i)].position[0]));
        extentX = maxAbsX > extentX ? maxAbsX : extentX + (maxAbsX - extentX) * (1.0 - std::exp(-dt / 120.0));

        for (int i = 0; i < count; ++i)
        {
            const auto& b = f.bodies[static_cast<std::size_t>(i)];
            auto& s = state[static_cast<std::size_t>(i)];
            auto& d = drives[static_cast<std::size_t>(i)];

            const double v = length(b.velocity);
            const double a = length(b.acceleration);
            const double nearest = nearestDistance(f, count, i);

            // Логарифмы с полом: остановившееся тело не даёт -бесконечность.
            const double lv = std::log2(std::max(v, 1.0e-9));
            const double la = std::log2(std::max(a, 1.0e-9));
            const double ln = std::log2(std::max(nearest, 1.0e-9));
            if (!s.started)
            {
                s.habitV = lv;
                s.habitA = la;
                s.habitN = ln;
                s.started = true;
            }
            else
            {
                s.habitV += (lv - s.habitV) * k;
                s.habitA += (la - s.habitA) * k;
                s.habitN += (ln - s.habitN) * k;
            }

            d.present = true;
            d.speed = squash(lv - s.habitV);
            d.accel = squash(la - s.habitA);
            d.closeness = squash(s.habitN - ln); // ближе обычного -> больше
            d.pan = extentX > 1.0e-9 ? static_cast<float>(std::clamp(b.position[0] / extentX, -1.0, 1.0)) : 0.0f;

            // Сближение: closeness перешёл 0.85 снизу (с гистерезисом до 0.7).
            if (!s.close && d.closeness > 0.85f)
            {
                s.close = true;
                ++encounters;
            }
            else if (s.close && d.closeness < 0.7f)
            {
                s.close = false;
            }
        }
        return drives;
    }

    const std::array<BodyDrive, kMaxBodies>& get() const noexcept { return drives; }

    // Сколько сближений было с последнего reset() (растёт на 1 на каждое тело,
    // вошедшее в сближение). Синт может сравнивать с прошлым значением.
    unsigned getEncounterCount() const noexcept { return encounters; }

private:
    static constexpr double kHabitSeconds = 30.0;

    struct BodyState
    {
        bool started = false;
        bool close = false;
        double habitV = 0.0, habitA = 0.0, habitN = 0.0; // log2 "обычных" значений
    };

    static double length(const double (&x)[3]) noexcept { return std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); }

    static double nearestDistance(const PhysicsFrame& f, int count, int i) noexcept
    {
        double best = 1.0e30;
        const auto& p = f.bodies[static_cast<std::size_t>(i)].position;
        for (int j = 0; j < count; ++j)
        {
            if (j == i)
                continue;
            const auto& q = f.bodies[static_cast<std::size_t>(j)].position;
            const double dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
            best = std::min(best, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        return count > 1 ? best : 1.0;
    }

    // log2-отношение -> 0..1: 0 -> 0.5, +1 (вдвое) -> ~0.82, -1 -> ~0.18.
    static float squash(double x) noexcept { return static_cast<float>(1.0 / (1.0 + std::exp(-1.5 * x))); }

    std::array<BodyState, kMaxBodies> state {};
    std::array<BodyDrive, kMaxBodies> drives {};
    double extentX = 0.0;
    unsigned encounters = 0;
};

} // namespace space::link
