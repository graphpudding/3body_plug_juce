#include "Scenarios.h"
#include "Music.h"
#include <string>
#include "OrbitControl.h"
#include "Simulation.h"

#include <algorithm>

#include <cstdio>
#include <cstring>

namespace tb {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;
constexpr double G = 1.0;

Vec3 rotX (Vec3 p, double incl)
{
    const double c = std::cos (incl), s = std::sin (incl);
    return { p.x, p.y * c - p.z * s, p.y * s + p.z * c };
}

Body makeBody (const char* name, double mass, float radius, float r, float g, float b, Role role)
{
    Body body;
    std::snprintf (body.name, sizeof (body.name), "%s", name);
    body.mass = mass;
    body.radius = radius;
    body.color[0] = r; body.color[1] = g; body.color[2] = b;
    body.role = role;
    return body;
}

void add (BodySystem& s, const Body& b)
{
    if (s.count < kMaxBodies)
        s[s.count++] = b;
}

// Круговая орбита лёгкого тела вокруг тяжёлого центра.
Body orbitAround (const Body& center, const char* name, double mass, float radius,
                  const float* col, double r, double phaseDeg, double inclDeg, Role role = Role::Carrier)
{
    const double th = phaseDeg * kDeg, incl = inclDeg * kDeg;
    const double v = std::sqrt ((G * center.mass) / r);
    Body b = makeBody (name, mass, radius, col[0], col[1], col[2], role);
    b.position = rotX ({ r * std::cos (th), 0, r * std::sin (th) }, incl);
    b.velocity = rotX ({ -v * std::sin (th), 0, v * std::cos (th) }, incl);
    return b;
}

// Комета-извлекатель: старт в афелии со скоростью ниже круговой.
Body cometAround (const Body& center, const char* name, const float* col,
                  double rApo, double speedFactor, double phaseDeg, double inclDeg)
{
    Body b = orbitAround (center, name, 1.0, 0.5f, col, rApo, phaseDeg, inclDeg, Role::Extractor);
    b.velocity = b.velocity * speedFactor;
    return b;
}

// Круговая двойная вокруг общего барицентра, плоскость XZ с наклоном incl.
void binaryPair (Body& a, Body& b, double separation, double incl)
{
    const double M = a.mass + b.mass;
    const double vRel = std::sqrt ((G * M) / separation);
    const double r1 = separation * (b.mass / M);
    const double r2 = separation * (a.mass / M);
    const double v1 = vRel * (b.mass / M);
    const double v2 = vRel * (a.mass / M);
    a.position = rotX ({ r1, 0, 0 }, incl);
    a.velocity = rotX ({ 0, 0, v1 }, incl);
    b.position = rotX ({ -r2, 0, 0 }, incl);
    b.velocity = rotX ({ 0, 0, -v2 }, incl);
}

void translate (Body& b, Vec3 dPos, Vec3 dVel)
{
    b.position += dPos;
    b.velocity += dVel;
}

void recenterCOM (BodySystem& s)
{
    double M = 0;
    Vec3 c;
    for (int i = 0; i < s.count; ++i) M += s[i].mass;
    for (int i = 0; i < s.count; ++i)
    {
        c.x += s[i].mass * s[i].position.x;
        c.y += s[i].mass * s[i].position.y;
        c.z += s[i].mass * s[i].position.z;
    }
    c.x /= M; c.y /= M; c.z /= M;
    for (int i = 0; i < s.count; ++i) s[i].position -= c;
}

void zeroMomentum (BodySystem& s)
{
    double M = 0;
    Vec3 v;
    for (int i = 0; i < s.count; ++i) M += s[i].mass;
    for (int i = 0; i < s.count; ++i)
    {
        v.x += s[i].mass * s[i].velocity.x;
        v.y += s[i].mass * s[i].velocity.y;
        v.z += s[i].mass * s[i].velocity.z;
    }
    v.x /= M; v.y /= M; v.z /= M;
    for (int i = 0; i < s.count; ++i) s[i].velocity -= v;
}

void randomizeSystem (BodySystem& s, std::uint32_t seed)
{
    Mulberry32 rnd (seed * 2654435761u);
    for (int i = 0; i < s.count; ++i)
    {
        Body& b = s[i];
        b.mass *= 0.4 + rnd.next() * 1.8;
        const double jitter = 0.12;
        double r = std::hypot (b.position.x, b.position.y, b.position.z);
        if (r == 0) r = 1;
        b.position.x += (rnd.next() * 2 - 1) * jitter * r;
        b.position.y += (rnd.next() * 2 - 1) * jitter * r;
        b.position.z += (rnd.next() * 2 - 1) * jitter * r;
    }
}

// ── сценарии ─────────────────────────────────────────────────────────────────

// «Восьмёрка» Шенсине–Монтгомери: три равные массы на одной восьмёрке.
void figure8 (BodySystem& s)
{
    const double S = 6, vs = 1 / std::sqrt (S);
    const double m = 1;
    const float rad = 0.45f;
    auto P = [&] (double x, double z) { return Vec3 { x * S, 0, z * S }; };
    auto V = [&] (double x, double z) { return Vec3 { x * vs, 0, z * vs }; };

    Body a = makeBody ("Alpha", m, rad, 1.0f, 0.75f, 0.35f, Role::Carrier);
    a.position = P (0.97000436, -0.24308753); a.velocity = V (0.46620369, 0.43236573);
    Body b = makeBody ("Beta", m, rad, 0.45f, 0.85f, 1.0f, Role::Extractor);
    b.position = P (-0.97000436, 0.24308753); b.velocity = V (0.46620369, 0.43236573);
    Body c = makeBody ("Gamma", m, rad, 1.0f, 0.45f, 0.6f, Role::Extractor);
    c.position = P (0, 0); c.velocity = V (-0.93240737, -0.86473146);
    add (s, a); add (s, b); add (s, c);
}

// Двойной пульсар + лёгкий компаньон на широкой наклонной орбите.
void binaryPulsar (BodySystem& s)
{
    Body a = makeBody ("Pulsar A", 500, 1.4f, 0.6f, 0.85f, 1.0f, Role::Carrier);
    Body b = makeBody ("Pulsar B", 500, 1.4f, 1.0f, 0.7f, 0.5f, Role::Carrier);
    binaryPair (a, b, 6, 0);
    const double M = a.mass + b.mass, r = 30, incl = 24 * kDeg;
    const double v = std::sqrt ((G * M) / r);
    Body c = makeBody ("Companion", 8, 0.7f, 0.8f, 1.0f, 0.6f, Role::Extractor);
    c.position = rotX ({ r, 0, 0 }, incl);
    c.velocity = rotX ({ 0, 0, v }, incl);
    add (s, a); add (s, b); add (s, c);
}

void starPlanets (BodySystem& s)
{
    Body star = makeBody ("Star", 1400, 2.4f, 1.0f, 0.72f, 0.28f, Role::Carrier);
    const float cA[] { 0.36f, 0.72f, 1.0f }, cB[] { 1.0f, 0.42f, 0.52f }, cC[] { 0.7f, 1.0f, 0.85f };
    add (s, star);
    add (s, orbitAround (star, "Planet A", 12, 0.8f, cA, 14, 0, 7, Role::Extractor));
    add (s, orbitAround (star, "Planet B", 26, 1.15f, cB, 26, 130, -16, Role::Extractor));
    add (s, cometAround (star, "Comet", cC, 30, 0.55, 200, 12));
}

void solarSystem (BodySystem& s)
{
    Body star = makeBody ("Star A", 2200, 2.6f, 1.0f, 0.74f, 0.3f, Role::Carrier);
    const float cMe[] { 0.8f, 0.7f, 0.6f }, cV[] { 1.0f, 0.85f, 0.5f }, cE[] { 0.35f, 0.7f, 1.0f },
                cMa[] { 1.0f, 0.45f, 0.35f }, cJ[] { 1.0f, 0.65f, 0.45f }, cC[] { 0.7f, 1.0f, 0.85f };
    add (s, star);
    add (s, orbitAround (star, "Alpha", 4, 0.5f, cMe, 9, 20, 4, Role::Extractor));
    add (s, orbitAround (star, "Beta", 10, 0.7f, cV, 15, 110, -3, Role::Extractor));
    add (s, orbitAround (star, "Gamma", 12, 0.75f, cE, 22, 210, 6, Role::Extractor));
    add (s, orbitAround (star, "Delta", 8, 0.6f, cMa, 30, 300, -9, Role::Extractor));
    add (s, orbitAround (star, "Epsilon", 60, 1.4f, cJ, 44, 40, 2, Role::Extractor));
    add (s, cometAround (star, "Comet", cC, 46, 0.5, 150, 18));
}

void doubleBinary (BodySystem& s)
{
    const double inner = 3.2, Rx = 16;
    Body a1 = makeBody ("A1", 220, 1.2f, 0.5f, 0.8f, 1.0f, Role::Carrier);
    Body a2 = makeBody ("A2", 180, 1.1f, 0.4f, 1.0f, 0.9f, Role::Extractor);
    Body b1 = makeBody ("B1", 200, 1.15f, 1.0f, 0.6f, 0.4f, Role::Carrier);
    Body b2 = makeBody ("B2", 200, 1.15f, 1.0f, 0.45f, 0.6f, Role::Extractor);
    binaryPair (a1, a2, inner, 10 * kDeg);
    binaryPair (b1, b2, inner, -18 * kDeg);
    const double Ma = a1.mass + a2.mass, Mb = b1.mass + b2.mass;
    const double vRel = std::sqrt ((G * (Ma + Mb)) / (2 * Rx));
    const double vA = vRel * (Mb / (Ma + Mb));
    const double vB = vRel * (Ma / (Ma + Mb));
    translate (a1, { Rx, 0, 0 }, { 0, 0, vA });
    translate (a2, { Rx, 0, 0 }, { 0, 0, vA });
    translate (b1, { -Rx, 0, 0 }, { 0, 0, -vB });
    translate (b2, { -Rx, 0, 0 }, { 0, 0, -vB });
    add (s, a1); add (s, a2); add (s, b1); add (s, b2);
}

// Рой: тяжёлый центр + 9 лёгких тел на квазислучайных наклонных орбитах.
void swarm (BodySystem& s)
{
    Mulberry32 rnd (1337);
    Body center = makeBody ("Core", 2600, 2.6f, 1.0f, 0.8f, 0.5f, Role::Carrier);
    static const float palette[6][3] {
        { 0.4f, 0.75f, 1.0f }, { 1.0f, 0.5f, 0.6f }, { 0.6f, 1.0f, 0.7f },
        { 1.0f, 0.8f, 0.4f }, { 0.75f, 0.6f, 1.0f }, { 0.5f, 1.0f, 0.95f },
    };
    add (s, center);
    for (int i = 0; i < 9; ++i)
    {
        const double r = 8 + rnd.next() * 34;
        const double phase = rnd.next() * 360;
        const double incl = (rnd.next() * 2 - 1) * 55;
        const double mass = 2 + rnd.next() * 10;
        char name[8];
        std::snprintf (name, sizeof (name), "m%d", i + 1);
        Body b = orbitAround (center, name, mass, (float) (0.45 + mass * 0.02), palette[i % 6], r, phase, incl);
        b.role = (i % 3 == 1) ? Role::Carrier : Role::Extractor; // три спутника-носителя (m2, m5, m8), остальные — извлекатели
        b.velocity.x *= 0.9 + rnd.next() * 0.25;
        b.velocity.y *= 0.9 + rnd.next() * 0.25;
        b.velocity.z *= 0.9 + rnd.next() * 0.25;
        add (s, b);
    }
}

// ── 3Body MIDI: фигуры 3 тел ────────────────────────────────────────────────
//
// Равные массы, G = m = 1, без смягчения, точный интегратор. Начальные данные —
// каталог Шуваков–Дмитрашинович (PRL 110, 114301, 2013): x₁ = (−1, 0), x₂ = (1, 0),
// x₃ = 0, v₁ = v₂ = (p₁, p₂), v₃ = −2(p₁, p₂). T — период, измеренный тем же
// интегратором (минимум ошибки возврата, ~1e−3 при 6 знаках данных). Плоскость
// фигуры — XZ, масштаб ×6; время сжато так, чтобы период длился `seconds` на ×1.
// Фигуры неустойчивы — каждый период система возвращается в начало (петля).
// maxDist — самое большое расстояние носитель–извлекатель за период (натуральные
// единицы): поле = 1.04 × maxDist — извлекатели проходят всю октаву.

constexpr double kFigScale = 10; // фигура крупнее, тела мельче — сближения видны, тела не сливаются
constexpr double kSimPerSecond = SimConstants::dt * SimConstants::stepsPerSecond; // время симуляции за секунду на ×1

const float kFigCol[3][3] { { 1.0f, 0.75f, 0.35f }, { 0.45f, 0.85f, 1.0f }, { 1.0f, 0.45f, 0.6f } };

void figureSetup (BodySystem& s, double periodNat, double seconds)
{
    const double periodSim = periodNat * std::pow (kFigScale, 1.5);
    s.softening = 0;
    s.precise = true;
    s.timeScale = periodSim / (kSimPerSecond * seconds);
    s.loopPeriod = periodSim;
    s.trailTime = 0.4 * periodSim; // хвост — часть фигуры, иначе на ускорении всё в хвостах
    s.presetFields = true;
}

// Три тела в натуральных единицах (позиции, скорости в плоскости), carriers — маска носителей.
void figureBodies (BodySystem& s, const double (&x)[3][2], const double (&v)[3][2], unsigned carriers, double maxDist)
{
    static const char* names[3] { "Alpha", "Beta", "Gamma" };
    const double vs = 1 / std::sqrt (kFigScale);
    for (int i = 0; i < 3; ++i)
    {
        const bool carrier = (carriers >> i) & 1u;
        Body b = makeBody (names[i], 1, 0.3f, kFigCol[i][0], kFigCol[i][1], kFigCol[i][2],
                           carrier ? Role::Carrier : Role::Extractor);
        b.position = { x[i][0] * kFigScale, 0, x[i][1] * kFigScale };
        b.velocity = { v[i][0] * vs, 0, v[i][1] * vs };
        if (carrier) b.octaveField = 1.04 * maxDist * kFigScale;
        add (s, b);
    }
}

// Фигура из каталога Шуваков–Дмитрашинович.
void suvakov (BodySystem& s, double p1, double p2, double periodNat, double seconds, int carrier, double maxDist)
{
    const double x[3][2] { { -1, 0 }, { 1, 0 }, { 0, 0 } };
    const double v[3][2] { { p1, p2 }, { p1, p2 }, { -2 * p1, -2 * p2 } };
    figureBodies (s, x, v, 1u << carrier, maxDist);
    figureSetup (s, periodNat, seconds);
}

// Лагранж: равносторонний треугольник «дышит» (скорость 0.6 круговой). Носители — двое,
// извлекатель всегда на равном расстоянии от обоих: созвучие двух ладов.
void figLagrange (BodySystem& s)
{
    const double r = 2 / std::sqrt (3.0), v = 0.6 * std::sqrt ((1 / std::sqrt (3.0)) / r);
    double x[3][2], u[3][2];
    for (int i = 0; i < 3; ++i)
    {
        const double a = 2 * 3.14159265358979323846 * i / 3 + 3.14159265358979323846 / 2;
        x[i][0] = r * std::cos (a); x[i][1] = r * std::sin (a);
        u[i][0] = -v * std::sin (a); u[i][1] = v * std::cos (a);
    }
    figureBodies (s, x, u, 0b011u, 2.0);
    s[0].scale = 1; s[1].scale = 4; // Major и Minor Pentatonic
    figureSetup (s, 4.88515, 8);
}

// Эйлер: три тела на вращающейся прямой, крайние «дышат». Извлекатель — средний,
// носители — крайние: созвучие двух ладов.
void figEuler (BodySystem& s)
{
    const double v = 0.6 * std::sqrt (1.25);
    const double x[3][2] { { -1, 0 }, { 1, 0 }, { 0, 0 } };
    const double u[3][2] { { 0, -v }, { 0, v }, { 0, 0 } };
    figureBodies (s, x, u, 0b011u, 1.0);
    s[0].scale = 9; s[1].scale = 5; // Dorian и Major Pentatonic
    figureSetup (s, 2.67537, 6);
}

// ── 3Body MIDI: музыкальные системы ─────────────────────────────────────────
//
// Отправная точка — как извлекатели играют ноты. Вытянутый эллипс за виток
// проходит от носителя к краю поля и обратно: гамма вверх-вниз, у носителя
// быстро, у края медленно. Период ∝ a^1.5, поэтому кратные периоды — полиритм.
// Извлекатели лёгкие (не сбивают орбиты), поле носителя — чуть дальше афелия.

constexpr double kStar = 1000;
const float kMusCol[6][3] { { 0.45f, 0.85f, 1.0f }, { 1.0f, 0.45f, 0.6f }, { 0.6f, 1.0f, 0.7f },
                            { 1.0f, 0.8f, 0.4f }, { 0.75f, 0.6f, 1.0f }, { 0.5f, 1.0f, 0.95f } };

void musicSetup (BodySystem& s, double period)
{
    s.softening = 0.3;
    s.precise = true;
    s.presetFields = true;
    s.trailTime = 0.5 * period; // полвитка
}

double keplerPeriod (double mu, double a) { return 2 * 3.14159265358979323846 * std::sqrt (a * a * a / mu); }

// Тело на эллипсе (a, e) вокруг центра (позиция c, скорость cv, гравитац. параметр mu):
// средняя аномалия, аргумент перицентра — в градусах, наклон — вокруг оси X.
Body kepler (const char* name, double mass, const float* col, Role role, double mu, double a, double e,
             double meanDeg, double periDeg, double inclDeg = 0, Vec3 c = {}, Vec3 cv = {})
{
    const double M = meanDeg * kDeg;
    double E = M;
    for (int k = 0; k < 40; ++k)
        E -= (E - e * std::sin (E) - M) / (1 - e * std::cos (E));
    const double cE = std::cos (E), sE = std::sin (E), q = std::sqrt (1 - e * e);
    const double n = std::sqrt (mu / (a * a * a));
    const double x = a * (cE - e), y = a * q * sE;
    const double vx = -a * n * sE / (1 - e * cE), vy = a * n * q * cE / (1 - e * cE);
    const double w = periDeg * kDeg, cw = std::cos (w), sw = std::sin (w);
    Body b = makeBody (name, mass, role == Role::Extractor ? 0.6f : 1.0f, col[0], col[1], col[2], role);
    b.position = rotX ({ x * cw - y * sw, 0, x * sw + y * cw }, inclDeg * kDeg) + c;
    b.velocity = rotX ({ vx * cw - vy * sw, 0, vx * sw + vy * cw }, inclDeg * kDeg) + cv;
    return b;
}

Body star (const char* name, double mass, int scale, float r, float g, float b)
{
    Body c = makeBody (name, mass, 2.0f, r, g, b, Role::Carrier);
    c.scale = scale;
    return c;
}

constexpr double kLight = 0.05; // масса извлекателя

// Центр орбиты тела для ручек Shape / Size (маска тел) и пределы устойчивости.
Body around (Body b, std::uint32_t centre, double periMin = 0, double apoMax = 0)
{
    b.orbitAround = centre;
    b.orbitPeriMin = periMin;
    b.orbitApoMax = apoMax;
    return b;
}

// Одна комета: гамма вверх-вниз за виток.
void musComet (BodySystem& s)
{
    Body c = star ("Black hole", kStar, kDefaultScale, 1.0f, 0.74f, 0.3f);
    const double a = 13, e = 0.85;
    c.octaveField = 1.04 * a * (1 + e);
    add (s, c);
    add (s, around (kepler ("Comet", kLight, kMusCol[0], Role::Extractor, kStar, a, e, 180, 0), 1u));
    musicSetup (s, keplerPeriod (kStar, a));
}

// Две кометы, периоды 2:1 (a ∝ P^⅔) — полиритм.
void musResonance (BodySystem& s, double ratio)
{
    Body c = star ("Sun", kStar, kDefaultScale, 1.0f, 0.74f, 0.3f);
    const double a1 = 10, e1 = 0.8, a2 = a1 * std::pow (ratio, 2.0 / 3.0), e2 = 0.6;
    c.octaveField = 1.04 * std::max (a1 * (1 + e1), a2 * (1 + e2));
    add (s, c);
    add (s, around (kepler ("Fast", kLight, kMusCol[0], Role::Extractor, kStar, a1, e1, 180, 0), 1u));
    add (s, around (kepler ("Slow", kLight, kMusCol[1], Role::Extractor, kStar, a2, e2, 90, 150, 6), 1u));
    musicSetup (s, keplerPeriod (kStar, a2));
}

// Канон: три кометы на одной орбите, каждая на треть витка позади — одна мелодия со сдвигом.
void musCanon (BodySystem& s)
{
    Body c = star ("Sun", kStar, kDefaultScale, 1.0f, 0.74f, 0.3f);
    const double a = 13, e = 0.8;
    c.octaveField = 1.04 * a * (1 + e);
    add (s, c);
    add (s, around (kepler ("Voice 1", kLight, kMusCol[0], Role::Extractor, kStar, a, e, 180, 0), 1u));
    add (s, around (kepler ("Voice 2", kLight, kMusCol[1], Role::Extractor, kStar, a, e, 60, 0), 1u));
    add (s, around (kepler ("Voice 3", kLight, kMusCol[2], Role::Extractor, kStar, a, e, -60, 0), 1u));
    musicSetup (s, keplerPeriod (kStar, a));
}

// Луна у планеты-носителя, планета — на почти круговой орбите вокруг Солнца-носителя:
// быстрая мелодия в поле планеты и медленная — в поле Солнца, созвучием.
// Планета тяжёлая, чтобы её зона (радиус Хилла ≈ 10) была большой: луна летает далеко от
// планеты и на схеме видна отдельно, а не сидит в планете.
void musMoon (BodySystem& s)
{
    Body sun = star ("Sun", kStar, kDefaultScale, 1.0f, 0.74f, 0.3f);
    const double aP = 28, eP = 0.25, mP = 350;
    Body planet = kepler ("Planet", mP, kMusCol[3], Role::Carrier, kStar + mP, aP, eP, 180, 0);
    planet.radius = 1.0f;
    planet.scale = 1; // Major
    const double aM = 2.8, eM = 0.5; // апоцентр ≈ 0.4 радиуса Хилла планеты в её перицентре — луна не улетает
    Body moon = kepler ("Moon", kLight, kMusCol[0], Role::Extractor, mP, aM, eM, 0, 0, 0, planet.position, planet.velocity);
    sun.octaveField = 1.04 * (aP * (1 + eP) + aM * (1 + eM));
    planet.octaveField = 1.04 * aM * (1 + eM);
    // луна — вокруг планеты; апоцентр не дальше ~0.45 радиуса Хилла
    add (s, sun); add (s, planet); add (s, around (moon, 1u << 1, 0.8, 4.6));
    musicSetup (s, keplerPeriod (kStar, aP));
    s.softening = 0.05;
}

// Две тональности: широкая пара носителей (Major / Natural Minor), у каждого — своя
// комета, периоды 3:2. Две мелодии в двух ладах; пара медленно кружит.
void musTwoKeys (BodySystem& s)
{
    Body a = star ("Aurum", 500, 1, 1.0f, 0.74f, 0.3f);
    Body b = star ("Azure", 500, 2, 0.45f, 0.65f, 1.0f);
    binaryPair (a, b, 36, 0);
    // апоцентры ≤ ¼ расстояния пары — кометы не перетягивает к соседу
    const double a1 = 4, e1 = 0.7, a2 = a1 * std::pow (1.5, 2.0 / 3.0), e2 = 0.6;
    a.octaveField = 1.1 * a1 * (1 + e1); // сосед слегка раскачивает орбиты — запас
    b.octaveField = 1.1 * a2 * (1 + e2);
    Body ca = kepler ("Comet A", kLight, kMusCol[0], Role::Extractor, 500, a1, e1, 180, 0, 0, a.position, a.velocity);
    Body cb = kepler ("Comet B", kLight, kMusCol[1], Role::Extractor, 500, a2, e2, 180, 120, 8, b.position, b.velocity);
    // у каждой кометы — своя звезда; апоцентр ≤ ¼ расстояния пары
    add (s, a); add (s, b); add (s, around (ca, 1u, 0, 9)); add (s, around (cb, 1u << 1, 0, 9));
    musicSetup (s, keplerPeriod (500, a2) * 2);
}

// Созвучия: тесная пара носителей, комета вокруг обоих всегда в двух полях —
// две ноты сразу, каждая по своему ладу.
void musChords (BodySystem& s)
{
    Body a = star ("Aurum", 520, 9, 1.0f, 0.74f, 0.3f);
    Body b = star ("Azure", 480, 11, 0.45f, 0.65f, 1.0f);
    binaryPair (a, b, 2, 0);
    const double ae = 16, ee = 0.4; // перицентр ≈ 5 × размера пары — орбита устойчива
    a.octaveField = b.octaveField = 1.04 * (ae * (1 + ee) + 1.2);
    add (s, a); add (s, b);
    // вокруг пары; перицентр ≥ 4 размеров пары
    add (s, around (kepler ("Comet", kLight, kMusCol[1], Role::Extractor, 1000, ae, ee, 180, 0, 5), 0b11u, 8));
    musicSetup (s, keplerPeriod (1000, ae));
}

// Маятник (задача Ситникова): пара носителей кружит в плоскости, извлекатель качается
// вдоль оси сквозь их центр — вверх-вниз по нотам, как маятник.
void musPendulum (BodySystem& s)
{
    Body a = star ("Aurum", 500, 1, 1.0f, 0.74f, 0.3f);
    Body b = star ("Azure", 500, 4, 0.45f, 0.65f, 1.0f);
    binaryPair (a, b, 10, 0);
    // старт в центре: ½v² − 2·500/5 = −1000/r_max → r_max ≈ 9.8 (подъём ≈ 8.4)
    Body e = makeBody ("Pendulum", kLight, 0.6f, kMusCol[2][0], kMusCol[2][1], kMusCol[2][2], Role::Extractor);
    e.velocity = { 0, 14, 0 };
    a.octaveField = b.octaveField = 10.5;
    add (s, a); add (s, b); add (s, e);
    musicSetup (s, 8); // хвост — пара качаний
}

// Дыхание: извлекатель у Солнца, а тяжёлый носитель-странник на длинной вытянутой
// орбите раз за свой виток подходит близко — его ноты то появляются, то исчезают.
void musBreathing (BodySystem& s)
{
    Body sun = star ("Sun", kStar, kDefaultScale, 1.0f, 0.74f, 0.3f);
    const double aW = 50, eW = 0.5, mW = 200;
    Body w = kepler ("Wanderer", mW, kMusCol[4], Role::Carrier, kStar + mW, aW, eW, 180, 0, 10);
    w.radius = 1.4f;
    w.scale = 8; // Blues
    const double a = 9, e = 0.6;
    sun.octaveField = 1.1 * a * (1 + e);   // странник раскачивает орбиту — запас
    w.octaveField = 40;                    // у перицентра странника планета заходит в его поле
    add (s, sun); add (s, w);
    add (s, around (kepler ("Planet", kLight, kMusCol[0], Role::Extractor, kStar, a, e, 180, 0), 1u, 0, 14.5)); // дальше — странник захватывает
    musicSetup (s, keplerPeriod (kStar + mW, aW));
}

// Ансамбль: тесная пара носителей и четыре кометы с периодами 1 : 3/2 : 2 : 3.
void musEnsemble (BodySystem& s)
{
    Body a = star ("Aurum", 600, 1, 1.0f, 0.74f, 0.3f);
    Body b = star ("Azure", 400, 4, 0.45f, 0.65f, 1.0f);
    binaryPair (a, b, 1.5, 0);
    // перицентры ≥ 4 размеров пары — кометы не выбрасывает
    const double ratio[4] { 1, 1.5, 2, 3 }, ecc[4] { 0.4, 0.5, 0.55, 0.6 }, peri[4] { 0, 90, 200, 300 },
                 mean[4] { 180, 40, 250, 120 }, incl[4] { 0, 8, -6, 12 };
    static const char* names[4] { "Voice 1", "Voice 2", "Voice 3", "Voice 4" };
    double reach = 0;
    add (s, a); add (s, b);
    for (int i = 0; i < 4; ++i)
    {
        const double ai = 10 * std::pow (ratio[i], 2.0 / 3.0);
        reach = std::max (reach, ai * (1 + ecc[i]));
        add (s, around (kepler (names[i], kLight, kMusCol[i], Role::Extractor, 1000, ai, ecc[i], mean[i], peri[i], incl[i]), 0b11u, 8));
    }
    s[0].octaveField = s[1].octaveField = 1.04 * (reach + 0.8);
    musicSetup (s, keplerPeriod (1000, 10 * std::pow (3.0, 2.0 / 3.0)));
}

// ── 3Body MIDI: тело между звёздами ────────────────────────────────────────
//
// У каждой звезды — свои кольца нот и свой лад: тело пересекает кольцо любой
// звезды — бьётся её нота, в пересечении полей — созвучие. Сценарии задают звёзды
// неподвижными (fixedStar), а для 3Body MIDI spinBetween() раскручивает их жёсткой
// фигурой и ставит странника на периодическую орбиту (см. ниже, kSpin).

Body fixedStar (const char* name, double mass, int scale, Vec3 pos, double field, float r, float g, float b)
{
    Body c = makeBody (name, mass, (float) (1.0 + 0.0012 * mass), r, g, b, Role::Carrier);
    c.scale = scale;
    c.position = pos;
    c.pinned = true;
    c.octaveField = field;
    return c;
}

Body wanderer (const char* name, int colour, Vec3 pos, Vec3 vel)
{
    Body b = makeBody (name, kLight, 0.6f, kMusCol[colour][0], kMusCol[colour][1], kMusCol[colour][2], Role::Extractor);
    b.position = pos;
    b.velocity = vel;
    return b;
}

void betweenSetup (BodySystem& s, double trailTime)
{
    s.softening = 0.6;
    s.precise = true;
    s.presetFields = true;
    s.trailTime = 0.6 * trailTime;

    // ручки орбиты: центр — все звёзды; перицентра «у центра» нет — тело ныряет между звёздами
    std::uint32_t stars = 0;
    for (int i = 0; i < s.count; ++i)
        if (s[i].role == Role::Carrier) stars |= 1u << i;
    for (int i = 0; i < s.count; ++i)
        if (s[i].role == Role::Extractor) { s[i].orbitAround = stars; s[i].orbitPeriMin = 1e-3; s[i].orbitLoose = true; }
}

// Восьмёрка вокруг двух равных звёзд: мелодия A, переход, мелодия B.
void btwTwoStar8 (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 500, 1, { -6, 0, 0 }, 13, 1.0f, 0.74f, 0.3f));
    add (s, fixedStar ("Azure", 500, 9, { 6, 0, 0 }, 13, 0.45f, 0.65f, 1.0f));
    add (s, wanderer ("Wanderer", 2, { 5.626, 0, -3.180 }, { 13.455, 0, 1.186 }));
    betweenSetup (s, 8);
}

// Тяжёлая и лёгкая звезда: розетка вокруг тяжёлой с заходами к лёгкой.
void btwWeave (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 800, 4, { -4, 0, 0 }, 15, 1.0f, 0.62f, 0.3f));
    add (s, fixedStar ("Azure", 200, 5, { 10, 0, 0 }, 9, 0.6f, 0.9f, 1.0f));
    add (s, wanderer ("Weaver", 0, { 11.055, 0, -2.547 }, { -9.229, 0, -1.211 }));
    betweenSetup (s, 8);
}

// Качели: тело падает к середине между звёздами, проходит её и уходит на другую сторону.
void btwSwing (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 500, 12, { -7, 0, 0 }, 14, 1.0f, 0.74f, 0.3f));
    add (s, fixedStar ("Azure", 500, 1, { 7, 0, 0 }, 14, 0.45f, 0.65f, 1.0f));
    add (s, wanderer ("Swing", 1, { 2.586, 0, -3.114 }, { 8.053, 0, -5.305 }));
    betweenSetup (s, 8);
}

// Три звезды треугольником: хаотичное петляние, три лада по очереди и созвучиями.
void btwTriangle (BodySystem& s)
{
    const double R = 10; // звёзды шире — между ними есть где петлять, не задевая их
    for (int k = 0; k < 3; ++k)
    {
        static const char* names[3] { "Aurum", "Azure", "Jade" };
        static const int scales[3] { 1, 9, 12 };
        const double a = k * 120 * kDeg + 90 * kDeg;
        add (s, fixedStar (names[k], 400, scales[k], { R * std::cos (a), 0, R * std::sin (a) }, 16,
                           kMusCol[k + 3][0], kMusCol[k + 3][1], kMusCol[k + 3][2]));
    }
    // три закреплённые звезды — хаос: почти любое петляние за секунды доводит тело до звезды. Поэтому —
    // периодическая траектория (найдена перебором симметричных стартов): за период 18 проходов между
    // звёздами, к звезде не ближе 1.46 × нужного зазора; каждый период — снова с начала (как фигуры).
    add (s, wanderer ("Wanderer", 0, { 8.2266100444248105e-10, 0, 0.45833333333333393 }, { -8.5, 0, 1.5256622264205992e-08 }));
    betweenSetup (s, 8);
    s.loopPeriod = 30.894;
}

// Три звезды в ряд: тело ходит вдоль ряда — лады сменяются по цепочке.
void btwLine (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 300, 11, { -12, 0, 0 }, 11, 0.75f, 0.6f, 1.0f));
    add (s, fixedStar ("Azure", 400, 1, { 0, 0, 0 }, 11, 1.0f, 0.74f, 0.3f));
    add (s, fixedStar ("Jade", 300, 12, { 12, 0, 0 }, 11, 0.5f, 1.0f, 0.95f));
    // периодическая траектория (как у Triangle): тело ходит вдоль ряда, петляя между звёздами,
    // к звезде не ближе 1.27 × нужного зазора; каждый период — снова с начала
    add (s, wanderer ("Wanderer", 1, { -2.2666666666666675, 0, 0 }, { 0, 0, 12.800000000000001 }));
    betweenSetup (s, 8);
    s.loopPeriod = 32.253;
}

// Три звезды: главная тональность и две редкие (равные — тройка крутится треугольником Лагранжа).
void btwThreeKeys (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 900, 2, { 0, 0, 0 }, 21, 1.0f, 0.62f, 0.3f));
    add (s, fixedStar ("Azure", 200, 9, { 9 * std::sqrt (3.0), 0, -9 }, 10, 0.45f, 0.65f, 1.0f));
    add (s, fixedStar ("Jade", 200, 4, { 9 * std::sqrt (3.0), 0, 9 }, 9, 0.6f, 1.0f, 0.7f));
    add (s, wanderer ("Wanderer", 3, { 11.642, 0, 11.721 }, { -9.855, 0, -0.872 }));
    betweenSetup (s, 8);
}

// Два тела, две звезды: восьмёрка вокруг обеих и тесная вытянутая орбита у одной.
void btwTwoBodies (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 500, 1, { -6, 0, 0 }, 13, 1.0f, 0.74f, 0.3f));
    add (s, fixedStar ("Azure", 500, 2, { 6, 0, 0 }, 13, 0.45f, 0.65f, 1.0f));
    add (s, wanderer ("Eight", 2, { 1.770, 0, -1.707 }, { -8.412, 0, 8.850 }));
    add (s, wanderer ("Close", 1, { 9.504, 0, -0.190 }, { 0.579, 0, -12.232 }));
    betweenSetup (s, 8);
}

// Звёзды кружат парой (не закреплены), тело петляет между ними — хаос: через
// много минут тело может вылететь, тогда Reset.
void btwBinaryWanderer (BodySystem& s)
{
    Body a = star ("Aurum", 500, 1, 1.0f, 0.74f, 0.3f);
    Body b = star ("Azure", 500, 9, 0.45f, 0.65f, 1.0f);
    binaryPair (a, b, 12, 0);
    a.octaveField = b.octaveField = 13;
    add (s, a); add (s, b);
    // старт подобран перебором (после раздвижки ×2 — { 9.793, −2.112 } / { 7.286, −6.306 }): 30 мин на ×1
    // ни разу не ближе 1.15 × суммы радиусов к звезде, ~30 проходов между звёздами в минуту
    add (s, wanderer ("Wanderer", 2, { 4.8965, 0, -1.056 }, { 10.3040, 0, -8.9180 }));
    betweenSetup (s, 8);
}

// ── 3Body MIDI: космические фигуры ──────────────────────────────────────────
//
// Вольные версии фигур 3 тел, где тела крупные и читаемые: планета-носитель и луны-извлекатели на
// настоящих орбитах, без визуальных уловок — тела не проходят друг сквозь друга (testClearance).
// Механизмы: кеплеровские эллипсы в резонансе (лёгкие луны — орбиты точные, петля по общему периоду),
// точки Лагранжа L4/L5 и L2 на эллиптической орбите (гомографическое решение: вся фигура «дышит»),
// симметричные пары, розетки (смягчённая гравитация — протяжённая масса, перицентр поворачивается),
// крутящиеся пары планет со странником на периодической орбите (как Between stars, kSpin).

constexpr double kPlanet = 1000;
const float kPlanetCol[3] { 0.95f, 0.78f, 0.55f };

void cosmicSetup (BodySystem& s, double trail, double soft = 0)
{
    s.softening = soft;
    s.precise = true;
    s.presetFields = true;
    s.trailTime = trail;
}

// петля: через T система снова в начале; период — целое число шагов (масштаб времени — чуть подогнать)
void loopEvery (BodySystem& s, double T)
{
    const int steps = 2 * (int) std::llround (T / (2 * SimConstants::dt * s.timeScale));
    s.timeScale = T / (steps * SimConstants::dt);
    s.loopPeriod = T;
}

Body planetBody (const char* name, double mass, float radius, int scale, const float* col = kPlanetCol)
{
    Body p = makeBody (name, mass, radius, col[0], col[1], col[2], Role::Carrier);
    p.scale = scale;
    return p;
}

Body moon (const char* name, int colour, float radius, double mu, double a, double e, double meanDeg, double periDeg,
           double inclDeg = 0, Vec3 c = {}, Vec3 cv = {}, double mass = kLight)
{
    Body b = kepler (name, mass, kMusCol[colour], Role::Extractor, mu, a, e, meanDeg, periDeg, inclDeg, c, cv);
    b.radius = radius;
    return b;
}

// Бабочка: две луны на вытянутых эллипсах — крылья в разные стороны, периоды p:q. Луны лёгкие —
// орбиты кеплеровские, за общий период всё снова в начале (петля).
void cosButterfly (BodySystem& s, int p, int q, double a1, double e1, double e2, double peri2, double incl1, double incl2,
                   double mean2)
{
    Body P = planetBody ("Planet", kPlanet, 2.6f, kDefaultScale);
    const double a2 = a1 * std::pow ((double) q / p, 2.0 / 3.0);
    P.octaveField = 1.04 * std::max (a1 * (1 + e1), a2 * (1 + e2));
    add (s, P);
    // почти без массы — луны не сбивают друг друга, орбиты точно кеплеровские (шов петли ~0)
    add (s, around (moon ("Moon A", 0, 0.9f, kPlanet, a1, e1, 0, 0, incl1, {}, {}, 1e-6), 1u));
    add (s, around (moon ("Moon B", 1, 0.9f, kPlanet, a2, e2, mean2, peri2, incl2, {}, {}, 1e-6), 1u));
    const double T = q * keplerPeriod (kPlanet, a1); // = p периодов луны B
    cosmicSetup (s, 0.5 * keplerPeriod (kPlanet, a2));
    loopEvery (s, T);
}

// Розетка: смягчённая гравитация планеты (протяжённая масса) — эллипс луны каждый виток
// поворачивается, след рисует лепестки. Луны — в непересекающихся кольцах, у каждой своя розетка.
void cosRosette (BodySystem& s, double soft, float planetR, int n, const double* a, const double* e, const double* incl,
                 double trailTurns)
{
    Body P = planetBody ("Planet", kPlanet, planetR, kDefaultScale);
    double reach = 0;
    for (int i = 0; i < n; ++i) reach = std::max (reach, a[i] * (1 + e[i]));
    P.octaveField = 1.04 * reach;
    add (s, P);
    static const char* names[3] { "Moon A", "Moon B", "Moon C" };
    for (int i = 0; i < n; ++i)
        // старт в апоцентре: там притяжение почти кеплеровское (в перицентре кеплеровская скорость —
        // слишком большая для смягчённой планеты)
        add (s, around (moon (names[i], i, 0.85f, kPlanet, a[i], e[i], 180, 110.0 * i, incl[i]), 1u));
    cosmicSetup (s, trailTurns * keplerPeriod (kPlanet, a[0]), soft);
}

// Лагранж: планета и тяжёлая луна на эллипсе, в L4 и L5 — две маленькие луны (троянцы). Треугольники
// равносторонние всё время: фигура вращается и «дышит» с орбитой луны (гомографическое решение).
void cosLagrange (BodySystem& s)
{
    const double m = 15, M = kPlanet, a = 13, e = 0.4;
    Body P = planetBody ("Planet", M, 2.6f, 1);
    Body L = planetBody ("Moon", m, 1.5f, 4, kMusCol[3]);
    // относительная орбита луны: старт в перицентре
    const double q = a * (1 - e), v = std::sqrt ((M + m) * (1 + e) / q);
    P.position = { -q * m / (M + m), 0, 0 };
    L.position = { q * M / (M + m), 0, 0 };
    const double w = v / q; // угловая скорость в перицентре: скорость любого тела = ω × r (фигура только вращается)
    auto spin = [&] (Body& b) { b.velocity = { -w * b.position.z, 0, w * b.position.x }; };
    spin (P); spin (L);
    const Vec3 toGrid = P.position * -1; // планета — в нуле сетки (скорости — те же)
    const Vec3 pBary = P.position;
    P.position += toGrid; L.position += toGrid;
    add (s, P); add (s, L);
    for (int k = 0; k < 2; ++k)
    {
        const double ang = (k == 0 ? 60 : -60) * kDeg;
        Body t = makeBody (k == 0 ? "Trojan L4" : "Trojan L5", 1e-6, 0.8f, kMusCol[k][0], kMusCol[k][1], kMusCol[k][2], Role::Extractor);
        t.position = pBary + Vec3 { q * std::cos (ang), 0, q * std::sin (ang) };
        spin (t);
        t.position += toGrid;
        add (s, t);
    }
    s[0].octaveField = s[1].octaveField = 1.04 * a * (1 + e);
    cosmicSetup (s, 0.5 * keplerPeriod (M + m, a));
    loopEvery (s, keplerPeriod (M + m, a));
}

// Эйлер: планета, тяжёлая луна и маленькая луна в L2 за ней — все трое на одной вращающейся прямой,
// прямая «дышит» с орбитой луны. L2 неустойчива — петля по периоду.
void cosEuler (BodySystem& s)
{
    const double m = 150, M = kPlanet, a = 14, e = 0.45, mu = m / (M + m);
    // L2 во вращающейся системе (расстояние между телами = 1, барицентр в 0): x > 1 − μ
    double x = 1 - mu + std::cbrt (mu / 3);
    for (int k = 0; k < 50; ++k)
    {
        auto f = [&] (double X) { return X - (1 - mu) / ((X + mu) * (X + mu)) - mu / ((X - 1 + mu) * (X - 1 + mu)); };
        const double h = 1e-7, d = (f (x + h) - f (x - h)) / (2 * h);
        x -= f (x) / d;
    }
    const double q = a * (1 - e), v = std::sqrt ((M + m) * (1 + e) / q), w = v / q;
    Body P = planetBody ("Planet", M, 2.6f, kDefaultScale);
    Body L = moon ("Moon", 3, 1.5f, 1, 1, 0, 0, 0);
    L.mass = m;
    Body t = moon ("Moonlet L2", 0, 0.75f, 1, 1, 0, 0, 0);
    t.mass = 1e-6;
    P.position = { -mu * q, 0, 0 };
    L.position = { (1 - mu) * q, 0, 0 };
    t.position = { x * q, 0, 0 };
    for (Body* b : { &P, &L, &t })
    {
        b->velocity = { 0, 0, w * b->position.x };
        b->position.x += mu * q; // планета — в нуле сетки
    }
    P.octaveField = 1.04 * (x + mu) * a * (1 + e);
    add (s, P); add (s, L); add (s, t);
    cosmicSetup (s, 0.5 * keplerPeriod (M + m, a));
    loopEvery (s, keplerPeriod (M + m, a));
}

// Инь-ян: две равные луны всегда напротив друг друга (симметрия точная), орбиты — эллипсы с
// перицентрами в разные стороны. soft > 0 — эллипсы медленно поворачиваются, фигура закручивается.
void cosYinYang (BodySystem& s, double a, double e, double soft, double mMoon)
{
    Body P = planetBody ("Planet", kPlanet, 2.6f, kDefaultScale);
    const double mu = kPlanet + mMoon / 4; // луна чувствует планету и соседку с другой стороны (на 2r)
    Body A = moon ("Yin", 0, 1.1f, mu, a, e, 180, 0, 0, {}, {}, mMoon);
    Body B = moon ("Yang", 1, 1.1f, mu, a, e, 180, 0, 0, {}, {}, mMoon);
    B.position = A.position * -1;
    B.velocity = A.velocity * -1;
    P.octaveField = 1.04 * a * (1 + e);
    add (s, P); add (s, around (A, 1u)); add (s, around (B, 1u));
    cosmicSetup (s, 0.6 * keplerPeriod (mu, a), soft);
    if (soft == 0) loopEvery (s, keplerPeriod (mu, a));
}

// Очки: две планеты кружат парой, у каждой — своя луна на вытянутой орбите: два «окуляра».
void cosGoggles (BodySystem& s)
{
    Body a = planetBody ("Aurum", 500, 2.1f, 1);
    Body b = planetBody ("Azure", 500, 2.1f, 2, kMusCol[4]);
    binaryPair (a, b, 40, 0);
    const double am = 7, e1 = 0.3, e2 = 0.3;
    Body ma = moon ("Moon A", 0, 0.85f, 500, am, e1, 0, 90, 4, a.position, a.velocity);
    Body mb = moon ("Moon B", 1, 0.85f, 500, am * 1.1, e2, 180, -90, -4, b.position, b.velocity);
    a.octaveField = b.octaveField = 1.2 * am * 1.1 * (1 + e1);
    add (s, a); add (s, b); add (s, around (ma, 1u, 0, 10)); add (s, around (mb, 1u << 1, 0, 10));
    cosmicSetup (s, 0.6 * keplerPeriod (500, am));
}

// Крутящиеся пары планет со странником на периодической орбите (kSpin): те же раскладки, что у
// Between stars, но носители — планеты, тела крупнее.
void cosFigure8 (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 500, 1, { -6, 0, 0 }, 13, 0.95f, 0.78f, 0.55f));
    add (s, fixedStar ("Azure", 500, 9, { 6, 0, 0 }, 13, 0.55f, 0.7f, 0.95f));
    add (s, wanderer ("Moon", 2, { 5.626, 0, -3.180 }, { 13.455, 0, 1.186 }));
    betweenSetup (s, 8);
}

void cosDragonfly (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 500, 12, { -7, 0, 0 }, 14, 0.95f, 0.78f, 0.55f));
    add (s, fixedStar ("Azure", 500, 1, { 7, 0, 0 }, 14, 0.55f, 0.7f, 0.95f));
    add (s, wanderer ("Dragonfly", 1, { 2.586, 0, -3.114 }, { 8.053, 0, -5.305 }));
    betweenSetup (s, 8);
}

void cosBumblebee (BodySystem& s)
{
    add (s, fixedStar ("Aurum", 900, 2, { 0, 0, 0 }, 21, 0.95f, 0.78f, 0.55f));
    add (s, fixedStar ("Azure", 200, 9, { 9 * std::sqrt (3.0), 0, -9 }, 10, 0.55f, 0.7f, 0.95f));
    add (s, fixedStar ("Jade", 200, 4, { 9 * std::sqrt (3.0), 0, 9 }, 9, 0.6f, 1.0f, 0.7f));
    add (s, wanderer ("Bumblebee", 3, { 11.642, 0, 11.721 }, { -9.855, 0, -0.872 }));
    betweenSetup (s, 8);
}

// Старты странников в Between stars подобраны перебором: тело петляет МЕЖДУ звёздами (часто
// пересекает линии между ними, большую часть времени — внутри группы), но за 30 мин на ×1 ни разу
// не подходит к звезде ближе 1.15 × (радиус звезды + радиус тела) и не улетает за поля (midi_tests).

// Подобие: всё ×k по расстоянию, скорости ×1/√k, время ×k^1.5 (а темп на ×1 — прежний
// через timeScale), смягчение ×k. Динамика та же самая (устойчивость пресета сохраняется),
// а тела — прежнего размера: на схеме между ними больше места.
void spread (BodySystem& s, double k)
{
    const double t = std::pow (k, 1.5);
    for (int i = 0; i < s.count; ++i)
    {
        auto& b = s[i];
        b.position = b.position * k;
        b.velocity = b.velocity * (1 / std::sqrt (k));
        b.octaveField *= k;
        b.orbitPeriMin *= k;
        b.orbitApoMax *= k;
    }
    s.softening *= k;
    s.timeScale *= t;
    s.trailTime *= t;
    s.loopPeriod *= t;
}

// Схема важнее масштаба: насколько развести пресет и каким сделать тела, чтобы спутник
// не подходил к своему центру ближе ~3 его радиусов, а тесные пары не сливались.
void layoutForScheme (BodySystem& s, Scenario sc, bool forMidi)
{
    // 3Body MIDI, классика: лёгкие планеты и тела роя — орбиты кеплеровские, не раскачивают друг друга и
    // не пересекаются (тяжёлые за минуты сходились вплотную). Скорости — те же (круговые от центра).
    if (forMidi && (sc == Scenario::SolarSystem || sc == Scenario::Swarm || sc == Scenario::StarPlanets))
        for (int i = 1; i < s.count; ++i) s[i].mass = kLight;
    if (forMidi && sc == Scenario::Swarm)
    {
        // рой: тела — на непересекающихся круговых орбитах вокруг ядра, по порядку удаления, шаг —
        // 3.2 радиуса самого крупного тела. Массы — почти нулевые: иначе соседи, раз за разом проходя
        // рядом, раскачивают друг другу орбиты, и через минуты те пересекаются.
        int order[kMaxBodies], n = 0;
        float rMax = 0;
        for (int i = 1; i < s.count; ++i) { order[n++] = i; rMax = std::max (rMax, s[i].radius); }
        std::sort (order, order + n, [&] (int a, int b) { return (s[a].position - s[0].position).length() < (s[b].position - s[0].position).length(); });
        const double r0 = std::max (4.0 * s[0].radius, (s[order[0]].position - s[0].position).length());
        const double gap = 3.2 * rMax;
        for (int k = 0; k < n; ++k)
        {
            auto& b = s[order[k]];
            Vec3 d = b.position - s[0].position;
            d.y = 0;
            const double len = std::max (1e-6, d.length());
            const double r = r0 + gap * k;
            b.position = s[0].position + d * (r / len);
            const double v = std::sqrt (s[0].mass / r);
            b.velocity = s[0].velocity + Vec3 { -d.z / len * v, 0, d.x / len * v };
            b.mass = 1e-5;
        }
    }
    if (forMidi && sc == Scenario::StarPlanets) spread (s, 1.25);   // комета не задевает планеты
    if (forMidi && sc == Scenario::SolarSystem) spread (s, 1.75);

    auto radius = [&] (int i, float r) { if (i < s.count) s[i].radius = r; };
    switch (sc)
    {
        case Scenario::MusComet:       spread (s, 3); break;
        case Scenario::MusResonance21: spread (s, 3); break;
        case Scenario::MusResonance32: spread (s, 3); break;
        case Scenario::MusCanon:       spread (s, 2.5); break;
        case Scenario::MusMoon:        radius (1, 0.6f); spread (s, 1.8); break;
        // фигуры: тела не ближе 1.15 суммы радиусов (по самому тесному сближению за период)
        case Scenario::FigMoth2:      spread (s, 1.42); break;
        case Scenario::FigYarn:       spread (s, 3.15); break;
        case Scenario::FigGoggles:    spread (s, 3.55); break;
        case Scenario::FigYinYang1:   spread (s, 4.2); break;
        case Scenario::FigBumblebee:  spread (s, 4.95); break;
        case Scenario::FigButterfly1: spread (s, 5.55); break;
        case Scenario::FigYinYang2:   spread (s, 6.4); break;
        case Scenario::FigMoth3:      spread (s, 7.55); break;
        case Scenario::FigButterfly3: spread (s, 8.45); break;
        case Scenario::FigDragonfly:  spread (s, 9.5); break;
        case Scenario::FigButterfly2: spread (s, 17.1); break;
        case Scenario::MusTwoKeys:     radius (0, 1.2f); radius (1, 1.2f); spread (s, 3); break;
        case Scenario::MusChords:      radius (0, 1.2f); radius (1, 1.2f); spread (s, 3); break;
        case Scenario::MusBreathing:   spread (s, 2.25); break;
        // три звезды — помельче: между ними есть проход
        case Scenario::BtwTriangle:    radius (0, 0.95f); radius (1, 0.95f); radius (2, 0.95f); break;
        case Scenario::BtwLine:        radius (0, 0.9f); radius (1, 0.95f); radius (2, 0.9f); break;
        case Scenario::BtwThreeKeys:   radius (0, 1.15f); radius (1, 0.8f); radius (2, 0.75f); break;
        case Scenario::MusEnsemble:    radius (0, 1.0f); radius (1, 1.0f); spread (s, 3); break;
        case Scenario::BtwBinaryWanderer: radius (0, 1.2f); radius (1, 1.2f); spread (s, 2); break;
        // космические на крутящихся парах — планеты и странник крупнее (по зазору их орбит)
        case Scenario::CosFigure8:    radius (0, 2.3f); radius (1, 2.3f); radius (2, 0.85f); break;
        case Scenario::CosDragonfly:  radius (0, 2.6f); radius (1, 2.6f); radius (2, 1.0f); break;
        case Scenario::CosBumblebee:  radius (0, 2.4f); radius (1, 1.6f); radius (2, 1.5f); radius (3, 1.2f); break;
        default: break;
    }
}

// 3Body MIDI: тела крупнее — насколько позволяют траектории. Множитель всех радиусов сцены: самое тесное
// сближение за 10 мин на ×1 (как testClearance) ÷ 1.15 суммы радиусов, с запасом ~7%, но тело не больше
// 1/8 размаха сцены. Траектории не меняются (радиус — только вид, кольца полей и предел ручек орбиты).
// Резонансы и Breathing — меньше: их орбиты медленно дрейфуют, за 30 мин сходятся теснее, чем за 10.
static const float kBodySize[kNumScenarios] {
    1.85f, 1.70f, 1.10f, 1.00f, 1.00f, 1.30f,                                     // классика
    1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f,  // фигуры (честные — точки)
    1.00f, 1.00f, 1.00f, 1.00f,
    1.80f, 1.15f, 1.00f, 2.00f, 1.00f, 1.60f, 2.00f, 1.00f, 1.00f, 1.00f,         // музыкальные
    1.55f, 1.00f, 1.75f, 2.75f, 2.50f, 2.05f, 1.10f, 1.25f,                       // между звёздами
    1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f,         // космические (размеры — в сцене)
    1.00f, 1.00f, 1.00f, 1.00f, 1.00f,
};

static void enlargeBodies (BodySystem& s, Scenario sc)
{
    const float k = kBodySize[(int) sc];
    for (int i = 0; i < s.count; ++i) s[i].radius *= k;
}

// Between stars: звёзды не стоят — крутятся жёсткой фигурой (пара по кругу, треугольник Лагранжа,
// линия Эйлера) с угловой скоростью ω. Странник — на периодической орбите во вращающейся системе с
// периодом T = n·(2π/ω), симметричной относительно оси через звезду: через T вся система снова в
// начале, петля (loopPeriod = T) без шва. Старты найдены пристрелкой в этой же Simulation (точный
// режим, без смягчения): разрыв на шве ~1e-8. Масса странника почти нулевая — иначе он чуть
// сбивает звёзды с симметрии, и на неустойчивой орбите шов вырастает до видимого.
struct SpinStart { double x0, vz; };
struct SpinPreset { Scenario sc; int turns; SpinStart w[2]; };
static const SpinPreset kSpin[] {
    { Scenario::BtwTwoStar8,  2, { {  1.685412409596, -18.116405890772 } } },
    { Scenario::BtwWeave,     1, { { 13.479945823846,   0.124467052385 } } },
    { Scenario::BtwSwing,     3, { {  0.062801052019, -15.620956350950 } } },
    { Scenario::BtwTriangle,  2, { {  4.698047462803,  13.666400590187 } } },
    { Scenario::BtwLine,      1, { { -19.041255259311, 15.586416769814 } } }, // вокруг средней и крайней звезды
    { Scenario::BtwThreeKeys, 3, { { -8.710732678164,  15.105924808044 } } },  // вокруг главной, заходы за обе редкие
    { Scenario::BtwTwoBodies, 2, { {  1.685412409596, -18.116405890772 }, { -2.896569662382, 18.941361624898 } } }, // второй — зеркальный
    // космические — те же раскладки и орбиты, носители — планеты
    { Scenario::CosFigure8,   2, { {  1.685412409596, -18.116405890772 } } },
    { Scenario::CosDragonfly, 3, { {  0.062801052019, -15.620956350950 } } },
    { Scenario::CosBumblebee, 3, { { -8.710732678164,  15.105924808044 } } },
};

void spinBetween (BodySystem& s, Scenario sc)
{
    const SpinPreset* pr = nullptr;
    for (const auto& p : kSpin) if (p.sc == sc) pr = &p;
    if (pr == nullptr) return;

    double M = 0, cx = 0, cz = 0;
    for (int i = 0; i < s.count; ++i)
        if (s[i].role == Role::Carrier) { M += s[i].mass; cx += s[i].mass * s[i].position.x; cz += s[i].mass * s[i].position.z; }
    cx /= M; cz /= M;
    // ось симметрии — через звезду с «единственной» массой (иначе через первую), не стоящую в центре
    int pick = -1;
    for (int i = 0; i < s.count && pick < 0; ++i)
    {
        if (s[i].role != Role::Carrier || std::hypot (s[i].position.x - cx, s[i].position.z - cz) < 1e-6) continue;
        int same = 0;
        for (int j = 0; j < s.count; ++j) if (s[j].role == Role::Carrier && s[j].mass == s[i].mass) ++same;
        if (same == 1) pick = i;
    }
    for (int i = 0; i < s.count && pick < 0; ++i)
        if (s[i].role == Role::Carrier && std::hypot (s[i].position.x - cx, s[i].position.z - cz) > 1e-6) pick = i;
    const double axis = std::atan2 (s[pick].position.z - cz, s[pick].position.x - cx);
    for (int i = 0; i < s.count; ++i)
    {
        if (s[i].role != Role::Carrier) continue;
        const double X = s[i].position.x - cx, Y = s[i].position.z - cz;
        s[i].position = { X * std::cos (-axis) - Y * std::sin (-axis), 0, X * std::sin (-axis) + Y * std::cos (-axis) };
    }
    // ω — из равновесия: ускорение каждой звезды = −ω² r
    double num = 0, den = 0;
    for (int i = 0; i < s.count; ++i)
    {
        if (s[i].role != Role::Carrier) continue;
        double ax = 0, az = 0;
        for (int j = 0; j < s.count; ++j)
        {
            if (j == i || s[j].role != Role::Carrier) continue;
            const double dx = s[i].position.x - s[j].position.x, dz = s[i].position.z - s[j].position.z, r2 = dx * dx + dz * dz;
            ax -= s[j].mass * dx / (r2 * std::sqrt (r2)); az -= s[j].mass * dz / (r2 * std::sqrt (r2));
        }
        num += -(ax * s[i].position.x + az * s[i].position.z);
        den += s[i].position.x * s[i].position.x + s[i].position.z * s[i].position.z;
    }
    const double omega = std::sqrt (num / den);
    for (int i = 0; i < s.count; ++i)
    {
        if (s[i].role != Role::Carrier) continue;
        s[i].pinned = false;
        s[i].spinning = true; // ручек нет: ручка сломала бы фигуру
        s[i].velocity = { -omega * s[i].position.z, 0, omega * s[i].position.x };
    }
    int k = 0;
    for (int i = 0; i < s.count; ++i)
    {
        if (s[i].role != Role::Extractor || k >= 2) continue;
        const auto& w = pr->w[k++];
        s[i].mass = 1e-9;
        s[i].position = { w.x0, 0, 0 };
        s[i].velocity = { 0, 0, w.vz + omega * w.x0 };
    }
    // обратно в раскладку сценария (поворот и сдвиг динамику не меняют): звёзды — там, где их поставили
    // на сетке, ноль сетки — центр сцены
    const double ca = std::cos (axis), sa = std::sin (axis);
    auto back = [&] (Vec3 v) { return Vec3 { v.x * ca - v.z * sa, v.y, v.x * sa + v.z * ca }; };
    for (int i = 0; i < s.count; ++i)
    {
        s[i].position = back (s[i].position) + Vec3 { cx, 0, cz };
        s[i].velocity = back (s[i].velocity);
    }
    s.softening = 0;
    s.precise = true;
    // период — целое число шагов: чуть подогнать масштаб времени (≤ 0.02 %)
    const double T = pr->turns * (2 * 3.14159265358979323846 / omega);
    const int steps = 2 * (int) std::llround (T / (2 * SimConstants::dt * s.timeScale));
    s.timeScale = T / (steps * SimConstants::dt);
    s.loopPeriod = T;
}

} // namespace

double Mulberry32::next()
{
    a += 0x6d2b79f5u;
    std::uint32_t t = a;
    t = (t ^ (t >> 15)) * (1u | t);
    t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
    return (double) (t ^ (t >> 14)) / 4294967296.0;
}

const char* scenarioLabel (Scenario s)
{
    switch (s)
    {
        case Scenario::Figure8:      return "Figure-8 (3 equal)";
        case Scenario::BinaryPulsar: return "Binary pulsar (3)";
        case Scenario::DoubleBinary: return "Double binary (4)";
        case Scenario::StarPlanets:  return "Star + planets (4)";
        case Scenario::SolarSystem:  return "Solar system (7)";
        case Scenario::Swarm:        return "Gravity swarm (10)";
        case Scenario::FigFigure8:    return "Figure-8 (exact)";
        case Scenario::FigLagrange:   return "Lagrange triangle";
        case Scenario::FigEuler:      return "Euler line";
        case Scenario::FigButterfly1: return "Butterfly I";
        case Scenario::FigButterfly2: return "Butterfly II";
        case Scenario::FigButterfly3: return "Butterfly III";
        case Scenario::FigMoth1:      return "Moth I";
        case Scenario::FigMoth2:      return "Moth II";
        case Scenario::FigMoth3:      return "Moth III";
        case Scenario::FigBumblebee:  return "Bumblebee";
        case Scenario::FigDragonfly:  return "Dragonfly";
        case Scenario::FigGoggles:    return "Goggles";
        case Scenario::FigYinYang1:   return "Yin-Yang I";
        case Scenario::FigYinYang2:   return "Yin-Yang II";
        case Scenario::FigYarn:       return "Yarn";
        case Scenario::MusComet:       return "Comet (2)";
        case Scenario::MusResonance21: return "Resonance 2:1 (3)";
        case Scenario::MusResonance32: return "Resonance 3:2 (3)";
        case Scenario::MusCanon:       return "Canon (4)";
        case Scenario::MusMoon:        return "Moon (3)";
        case Scenario::MusTwoKeys:     return "Two keys (4)";
        case Scenario::MusChords:      return "Chords (3)";
        case Scenario::MusPendulum:    return "Pendulum (3)";
        case Scenario::MusBreathing:   return "Breathing (3)";
        case Scenario::MusEnsemble:    return "Ensemble (6)";
        case Scenario::BtwTwoStar8:       return "Two-star 8";
        case Scenario::BtwWeave:          return "Weave";
        case Scenario::BtwSwing:          return "Swing";
        case Scenario::BtwTriangle:       return "Triangle (3 stars)";
        case Scenario::BtwLine:           return "Line (3 stars)";
        case Scenario::BtwThreeKeys:      return "Three keys";
        case Scenario::BtwTwoBodies:      return "Two bodies, two stars";
        case Scenario::BtwBinaryWanderer: return "Binary + wanderer (chaos)";
        case Scenario::CosFigure8:    return "Figure-8 (cosmic)";
        case Scenario::CosLagrange:   return "Lagrange (cosmic)";
        case Scenario::CosEuler:      return "Euler (cosmic)";
        case Scenario::CosButterfly1: return "Butterfly I (cosmic)";
        case Scenario::CosButterfly2: return "Butterfly II (cosmic)";
        case Scenario::CosButterfly3: return "Butterfly III (cosmic)";
        case Scenario::CosMoth1:      return "Moth I (cosmic)";
        case Scenario::CosMoth2:      return "Moth II (cosmic)";
        case Scenario::CosMoth3:      return "Moth III (cosmic)";
        case Scenario::CosBumblebee:  return "Bumblebee (cosmic)";
        case Scenario::CosDragonfly:  return "Dragonfly (cosmic)";
        case Scenario::CosGoggles:    return "Goggles (cosmic)";
        case Scenario::CosYinYang1:   return "Yin-Yang I (cosmic)";
        case Scenario::CosYinYang2:   return "Yin-Yang II (cosmic)";
        case Scenario::CosYarn:       return "Yarn (cosmic)";
        default:                     return "?";
    }
}

// 3D: какие носители — звёзды (светятся сами, внешнее солнце не нужно). Остальные носители —
// планеты (газовые гиганты), их освещает далёкое солнце. Извлекатели — всегда корабли.
static void markStars (BodySystem& s, Scenario sc)
{
    const bool allCarriers = sc == Scenario::BinaryPulsar || sc == Scenario::DoubleBinary
                          || ((int) sc >= kFirstBetween && (int) sc < kFirstCosmic); // между звёздами — все носители звёзды
    for (int i = 0; i < s.count; ++i)
    {
        auto& b = s[i];
        if (b.role != Role::Carrier) continue;
        const std::string name (b.name);
        b.star = b.pinned || allCarriers || name == "Sun" || name == "Star" || name == "Star A" || name == "Core" || name == "Black hole";
    }
}

// 3Body MIDI: своя гармония у каждой системы — лад и тоника носителей, которым сценарий лада не задал (у систем с
// расписанными ладами — «Две тональности», «Между звёздами» — всё остаётся как есть). Светлые и тёмные чередуются;
// набор синтов системы подобран под тот же характер (MidiProcessor: soundPalette). Gravity swarm и Butterfly II —
// как настроены вручную, их не трогаем.
struct Harmony { const char* scale; int root; };
static Harmony harmonyOf (Scenario sc)
{
    // 12 характеров по три лада; порядок — как у наборов синтов (см. kPools в MidiProcessor.cpp)
    static const char* const scales[12][3] {
        { "Major Pentatonic", "Lydian", "Yo" },              { "Natural Minor", "Phrygian", "In Sen" },
        { "Dorian", "Minor Pentatonic", "Mixolydian" },      { "Lydian", "Major", "Chinese" },
        { "Minor Pentatonic", "Blues", "Phrygian" },         { "Yo", "Pelog", "Egyptian" },
        { "Major", "Mixolydian", "Egyptian" },               { "Hijaz", "Byzantine", "Hirajoshi" },
        { "Natural Minor", "Dorian", "Kumoi" },              { "Dorian", "Major Pentatonic", "Kumoi" },
        { "Harmonic Minor", "Hungarian Minor", "Iwato" },    { "Whole Tone", "Prometheus", "Diminished" } };
    static const int roots[8] { 48, 45, 50, 43, 52, 47, 53, 46 };
    const int i = (int) sc;
    if (sc == Scenario::Swarm || sc == Scenario::FigButterfly2) return { nullptr, -1 };
    return { scales[i % 12][(i / 12) % 3], roots[(i * 3) % 8] };
}

SystemHarmony systemHarmony (Scenario sc)
{
    SystemHarmony out; // Gravity swarm и Butterfly II — значения параметров по умолчанию
    if (const auto h = harmonyOf (sc); h.scale != nullptr)
        if (const int idx = scaleIndexByName (h.scale); idx >= 0)
        {
            out.scale = idx;
            // тоника системы — если её берёт хоть один носитель без своего лада (ноты играют поля носителей). Где лады
            // расписаны у всех носителей («Две тональности», «Между звёздами», …), поля и раньше играли от Root по
            // умолчанию (48) — его и оставляем. Смешанные (Moon, Breathing) — см. buildScenario
            const auto s = buildScenario (sc, false, 1, true);
            bool any = false; // хоть один носитель без своего лада
            for (int i = 0; i < s.count; ++i) any = any || (s[i].role == Role::Carrier && s[i].scale == kDefaultScale);
            if (any) out.root = h.root;
        }
    return out;
}

BodySystem buildScenario (Scenario sc, bool randomize, std::uint32_t seed, bool forMidi)
{
    BodySystem s;
    switch (sc)
    {
        case Scenario::BinaryPulsar: binaryPulsar (s); break;
        case Scenario::DoubleBinary: doubleBinary (s); break;
        case Scenario::StarPlanets:  starPlanets (s); break;
        case Scenario::SolarSystem:  solarSystem (s); break;
        case Scenario::Swarm:        swarm (s); break;
        //                                                p1        p2        T (натур.)  сек  носитель  maxDist
        case Scenario::FigFigure8:    suvakov (s, 0.347111, 0.532728,  6.32600, 10, 2, 2.00); break;
        case Scenario::FigButterfly1: suvakov (s, 0.306893, 0.125507,  6.23418, 10, 2, 1.54); break;
        case Scenario::FigButterfly2: suvakov (s, 0.392955, 0.097579,  7.00380, 11, 2, 1.62); break;
        case Scenario::FigButterfly3: suvakov (s, 0.405916, 0.230163, 13.86669, 15, 2, 1.71); break;
        case Scenario::FigMoth1:      suvakov (s, 0.464445, 0.396060, 14.89387, 16, 2, 2.16); break;
        case Scenario::FigMoth2:      suvakov (s, 0.439166, 0.452968, 28.66967, 24, 2, 2.26); break;
        case Scenario::FigMoth3:      suvakov (s, 0.383444, 0.377364, 25.83941, 22, 2, 1.80); break;
        case Scenario::FigBumblebee:  suvakov (s, 0.184279, 0.587188, 63.53441, 40, 0, 2.17); break;
        case Scenario::FigDragonfly:  suvakov (s, 0.080584, 0.588836, 21.27197, 20, 0, 2.03); break;
        case Scenario::FigGoggles:    suvakov (s, 0.083300, 0.127889, 10.46492, 13, 2, 1.52); break;
        case Scenario::FigYinYang1:   suvakov (s, 0.513938, 0.304736, 17.32918, 18, 2, 2.16); break;
        case Scenario::FigYinYang2:   suvakov (s, 0.282699, 0.327209, 10.96361, 13, 2, 1.59); break;
        case Scenario::FigYarn:       suvakov (s, 0.559064, 0.349192, 55.50254, 35, 2, 2.58); break;
        case Scenario::FigLagrange:   figLagrange (s); break;
        case Scenario::FigEuler:      figEuler (s); break;
        case Scenario::MusComet:       musComet (s); break;
        case Scenario::MusResonance21: musResonance (s, 2.0); break;
        case Scenario::MusResonance32: musResonance (s, 1.5); break;
        case Scenario::MusCanon:       musCanon (s); break;
        case Scenario::MusMoon:        musMoon (s); break;
        case Scenario::MusTwoKeys:     musTwoKeys (s); break;
        case Scenario::MusChords:      musChords (s); break;
        case Scenario::MusPendulum:    musPendulum (s); break;
        case Scenario::MusBreathing:   musBreathing (s); break;
        case Scenario::MusEnsemble:    musEnsemble (s); break;
        case Scenario::BtwTwoStar8:       btwTwoStar8 (s); break;
        case Scenario::BtwWeave:          btwWeave (s); break;
        case Scenario::BtwSwing:          btwSwing (s); break;
        case Scenario::BtwTriangle:       btwTriangle (s); break;
        case Scenario::BtwLine:           btwLine (s); break;
        case Scenario::BtwThreeKeys:      btwThreeKeys (s); break;
        case Scenario::BtwTwoBodies:      btwTwoBodies (s); break;
        case Scenario::BtwBinaryWanderer: btwBinaryWanderer (s); break;
        case Scenario::CosFigure8:    cosFigure8 (s); break;
        case Scenario::CosLagrange:   cosLagrange (s); break;
        case Scenario::CosEuler:      cosEuler (s); break;
        //                                              p  q   a1    e1    e2   peri2 incl1 incl2 mean2
        case Scenario::CosButterfly1: cosButterfly (s, 2, 3, 10.0, 0.50, 0.50, 180,   6,   -6,   0); break;
        case Scenario::CosButterfly2: cosButterfly (s, 3, 4, 10.0, 0.55, 0.45, 120,  10,   -4, 255); break;
        case Scenario::CosButterfly3: cosButterfly (s, 1, 2,  9.0, 0.50, 0.60,  90,  12,  -12,  25); break;
        case Scenario::CosMoth1: { const double a[] { 11 }, e[] { 0.6 }, i[] { 0 };              cosRosette (s, 3.0, 2.6f, 1, a, e, i, 4); break; }
        case Scenario::CosMoth2: { const double a[] { 8, 18 }, e[] { 0.45, 0.05 }, i[] { 0, 8 };  cosRosette (s, 3.0, 2.6f, 2, a, e, i, 4); break; }
        case Scenario::CosMoth3: { const double a[] { 7.5, 18 }, e[] { 0.35, 0.3 }, i[] { 0, 10 }; cosRosette (s, 2.5, 2.6f, 2, a, e, i, 4); break; }
        case Scenario::CosYarn:  { const double a[] { 14 }, e[] { 0.75 }, i[] { 0 };             cosRosette (s, 1.5, 1.8f, 1, a, e, i, 8); break; }
        case Scenario::CosBumblebee:  cosBumblebee (s); break;
        case Scenario::CosDragonfly:  cosDragonfly (s); break;
        case Scenario::CosGoggles:    cosGoggles (s); break;
        case Scenario::CosYinYang1:   cosYinYang (s, 12, 0.55, 0, 20); break;
        case Scenario::CosYinYang2:   cosYinYang (s, 12, 0.60, 2.5, 20); break;
        case Scenario::Figure8:
        default:                     figure8 (s); break;
    }
    // Гармония системы (systemHarmony) в тела не вшивается: её ставят в ручки Scale и Root. Space без своей
    // тоники — на октаву ниже Root (как было, когда тонику вшивали: тоника системы − 12).
    if (forMidi && harmonyOf (sc).scale != nullptr)
    {
        if (s.space.scale == kDefaultScale && s.space.notes.root < 0)
            s.space.notes.shift = std::clamp (s.space.notes.shift - 1, -2, 2);
        // смешанная система (Moon, Breathing): носители без своего лада — в гармонии системы (ручки), а носители со
        // своим ладом и раньше играли от Root по умолчанию: им эта тоника (48) вшивается, иначе их ноты уехали бы
        // вместе с ручкой Root, поставленной в тонику системы
        bool anyDefault = false;
        for (int i = 0; i < s.count; ++i) anyDefault = anyDefault || (s[i].role == Role::Carrier && s[i].scale == kDefaultScale);
        if (anyDefault)
            for (int i = 0; i < s.count; ++i)
                if (s[i].role == Role::Carrier && s[i].scale != kDefaultScale && s[i].notes.root < 0)
                    s[i].notes.root = SystemHarmony {}.root;
    }
    layoutForScheme (s, sc, forMidi);
    if (forMidi) spinBetween (s, sc);
    if (forMidi) enlargeBodies (s, sc);
    markStars (s, sc);
    if (randomize)
        randomizeSystem (s, seed);
    bool pinned = false;
    for (int i = 0; i < s.count; ++i) pinned = pinned || s[i].pinned;
    if (! pinned) // закреплённые звёзды — импульс не сохраняется, центровать нечего
    {
        // 3Body MIDI: тела — там, где их поставил сценарий (ноль сетки — центр сцены, туда смотрит камера);
        // импульс — ноль, центр масс стоит на месте
        if (! forMidi) recenterCOM (s);
        zeroMomentum (s);
    }
    assignOrbitCentres (s); // ручки орбиты — у каждого незакреплённого тела
    return s;
}

} // namespace tb
