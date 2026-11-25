#include "Scenarios.h"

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
    Body star = makeBody ("Sun", 2200, 2.6f, 1.0f, 0.74f, 0.3f, Role::Carrier);
    const float cMe[] { 0.8f, 0.7f, 0.6f }, cV[] { 1.0f, 0.85f, 0.5f }, cE[] { 0.35f, 0.7f, 1.0f },
                cMa[] { 1.0f, 0.45f, 0.35f }, cJ[] { 1.0f, 0.65f, 0.45f }, cC[] { 0.7f, 1.0f, 0.85f };
    add (s, star);
    add (s, orbitAround (star, "Mercury", 4, 0.5f, cMe, 9, 20, 4, Role::Extractor));
    add (s, orbitAround (star, "Venus", 10, 0.7f, cV, 15, 110, -3, Role::Extractor));
    add (s, orbitAround (star, "Earth", 12, 0.75f, cE, 22, 210, 6, Role::Extractor));
    add (s, orbitAround (star, "Mars", 8, 0.6f, cMa, 30, 300, -9, Role::Extractor));
    add (s, orbitAround (star, "Jupiter", 60, 1.4f, cJ, 44, 40, 2, Role::Extractor));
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
        b.role = (i % 2 == 0) ? Role::Carrier : Role::Extractor;
        b.velocity.x *= 0.9 + rnd.next() * 0.25;
        b.velocity.y *= 0.9 + rnd.next() * 0.25;
        b.velocity.z *= 0.9 + rnd.next() * 0.25;
        add (s, b);
    }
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
        default:                     return "?";
    }
}

BodySystem buildScenario (Scenario sc, bool randomize, std::uint32_t seed)
{
    BodySystem s;
    switch (sc)
    {
        case Scenario::BinaryPulsar: binaryPulsar (s); break;
        case Scenario::DoubleBinary: doubleBinary (s); break;
        case Scenario::StarPlanets:  starPlanets (s); break;
        case Scenario::SolarSystem:  solarSystem (s); break;
        case Scenario::Swarm:        swarm (s); break;
        case Scenario::Figure8:
        default:                     figure8 (s); break;
    }
    if (randomize)
        randomizeSystem (s, seed);
    recenterCOM (s);
    zeroMomentum (s);
    return s;
}

} // namespace tb
