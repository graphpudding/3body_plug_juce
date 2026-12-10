#include "OrbitControl.h"
#include "Music.h"
#include "Simulation.h"

#include <algorithm>

namespace tb {

namespace {

constexpr double kTwoPi = 6.283185307179586;

Vec3 cross (Vec3 a, Vec3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
double dot (Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Состояние тела относительно центра орбиты.
struct Relative
{
    bool ok = false;
    Vec3 r, u, centre, centreVel; // положение и скорость относительно центра; центр и его скорость
    double phi = 0;       // потенциал центра в точке тела
    double mu = 0;
    double E = 0, L = 0;
};

Relative relative (const BodySystem& sys, int i)
{
    Relative rel;
    const Body& b = sys[i];
    const double soft2 = sys.softening * sys.softening;
    double m = 0;
    Vec3 c, cv;
    for (int j = 0; j < sys.count; ++j)
    {
        if (j == i || ! (b.orbitAround & (1u << j))) continue;
        const Body& s = sys[j];
        m += s.mass;
        c += s.position * s.mass;
        cv += s.velocity * s.mass;
        const Vec3 d = b.position - s.position;
        rel.phi -= SimConstants::G * s.mass / std::sqrt (dot (d, d) + soft2);
    }
    if (m <= 0) return rel;
    c = c * (1.0 / m);
    rel.centre = c;
    rel.centreVel = cv * (1.0 / m);
    rel.r = b.position - c;
    rel.u = b.velocity - rel.centreVel;
    // задача двух тел: относительное движение — с полной массой (центр + само тело);
    // у лёгких тел это ничего не меняет, у тяжёлых (звезда вокруг планет) — необходимо
    const double total = m + b.mass;
    rel.phi *= total / m;
    rel.mu = SimConstants::G * total;
    rel.E = 0.5 * dot (rel.u, rel.u) + rel.phi;
    rel.L = cross (rel.r, rel.u).length();
    rel.ok = rel.r.length() > 1e-9;
    return rel;
}

// Толчок тела i, и вся система (кроме закреплённых) сдвигается по скорости на −m·dv/M:
// суммарный импульс остаётся нулевым — тяжёлое тело не уводит систему с экрана, а
// относительное движение остальных тел не меняется. Со звёздами-«гвоздями» импульс
// не сохраняется и так — там без сдвига.
void kick (BodySystem& sys, int i, Vec3 dv)
{
    sys[i].velocity += dv;
    // спутники тела летят с ним: луна планеты — целиком, кометы вокруг пары — на сдвиг
    // центра масс пары
    for (int k = 0; k < sys.count; ++k)
    {
        const Body& s = sys[k];
        if (k == i || ! (s.orbitAround & (1u << i)) || s.mass >= sys[i].mass) continue;
        double m = 0;
        for (int j = 0; j < sys.count; ++j) if (j != k && (s.orbitAround & (1u << j))) m += sys[j].mass;
        if (m > 0) sys[k].velocity += dv * (sys[i].mass / m);
    }
    double m = 0;
    Vec3 p;
    for (int j = 0; j < sys.count; ++j)
    {
        if (sys[j].pinned) return;
        m += sys[j].mass;
        p += sys[j].velocity * sys[j].mass;
    }
    if (m <= 0) return;
    const Vec3 back = p * (-1.0 / m); // суммарный импульс — снова ноль
    for (int j = 0; j < sys.count; ++j) sys[j].velocity += back;
}

} // namespace

OrbitShape measureOrbit (const BodySystem& sys, int i)
{
    OrbitShape o;
    if (i < 0 || i >= sys.count || sys[i].orbitAround == 0 || sys[i].pinned || sys[i].spinning || sys[i].orbitRoot) return o;
    const auto rel = relative (sys, i);
    if (! rel.ok || rel.E >= 0) return o;
    o.valid = true;
    o.mu = rel.mu;
    o.E = rel.E;
    o.L = rel.L;
    o.a = -rel.mu / (2 * rel.E);
    o.e = std::sqrt (std::max (0.0, 1 - rel.L * rel.L / (rel.mu * o.a)));
    o.centre = rel.centre;
    // плоскость и перицентр (вектор Лапласа — Рунге — Ленца)
    Vec3 n = cross (rel.r, rel.u);
    o.normal = n.length() > 1e-12 ? n * (1.0 / n.length()) : Vec3 { 0, 1, 0 };
    const double rl = rel.r.length();
    Vec3 ev = rel.r * ((dot (rel.u, rel.u) - rel.mu / rl) / rel.mu) - rel.u * (dot (rel.r, rel.u) / rel.mu);
    ev = ev - o.normal * dot (ev, o.normal);
    o.periDir = ev.length() > 1e-3 ? ev * (1.0 / ev.length()) : rel.r * (1.0 / rl);
    return o;
}

void assignOrbitCentres (BodySystem& sys)
{
    const int n = sys.count;
    int heaviest = 0;
    for (int i = 1; i < n; ++i) if (sys[i].mass > sys[heaviest].mass) heaviest = i;
    for (int i = 0; i < n; ++i)
    {
        Body& b = sys[i];
        if (b.pinned || b.spinning || b.orbitAround != 0 || n < 2) continue;
        std::uint32_t mask = 0;
        if (i == heaviest)
        {
            // центральное тело: его «орбита» — это все остальные орбиты наоборот; его
            // ручки ведут орбиты вокруг него (см. MidiProcessor), само не толкается
            b.orbitRoot = true;
            continue;
        }
        else
        {
            int best = -1;
            double pull = -1;
            for (int j = 0; j < n; ++j)
            {
                if (j == i) continue;
                const double d2 = dot (sys[j].position - b.position, sys[j].position - b.position) + 1e-9;
                if (sys[j].mass / d2 > pull) { pull = sys[j].mass / d2; best = j; }
            }
            mask = 1u << best;
            for (bool grew = true; grew;)
            {
                grew = false;
                double m = 0; Vec3 c;
                for (int j = 0; j < n; ++j) if (mask & (1u << j)) { m += sys[j].mass; c += sys[j].position * sys[j].mass; }
                c = c * (1.0 / m);
                const double di = (b.position - c).length();
                for (int k = 0; k < n; ++k)
                    if (k != i && ! (mask & (1u << k)) && (sys[k].position - c).length() < di)
                    { mask |= 1u << k; grew = true; }
            }
        }
        b.orbitAround = mask;
        b.orbitAuto = true;
        // пределы — от своей орбиты: дальняя точка — не дальше трёх своих (двух, если вокруг тела летают другие)
        const auto o = measureOrbit (sys, i);
        if (! o.valid) { b.orbitAround = 0; continue; } // тело не связано — формы нет
        // тело — часть чужого центра (звезда пары, вокруг которой кометы) — раскачивать меньше
        bool carriesOthers = false;
        for (int k = 0; k < n; ++k) carriesOthers = carriesOthers || (k != i && (sys[k].orbitAround & (1u << i)));
        if (b.orbitApoMax <= 0) b.orbitApoMax = (carriesOthers ? 2.0 : 3.0) * o.a * (1 + o.e);
        // ближняя точка: не ближе 15 % полуоси (у тела со спутниками — 60 % своей ближней:
        // нырок к центру разорвал бы его луны)
        if (b.orbitPeriMin <= 0)
            b.orbitPeriMin = std::max (4 * sys.softening, carriesOthers ? 0.6 * o.a * (1 - o.e) : 0.15 * o.a);
    }
}

void orbitLimits (const BodySystem& sys, int i, double& periMin, double& apoMax, double scenePeri)
{
    const Body& b = sys[i];
    periMin = b.orbitPeriMin > 0 ? b.orbitPeriMin : 4 * sys.softening;
    // схема: не ближе 3 радиусов тела центра — ручкой тела не слепить; но и не дальше перицентра
    // сценария (у крупных тел 3 радиуса — дальше своей же орбиты: ручка выталкивала бы тело наружу)
    if (! b.orbitLoose)
        for (int j = 0; j < sys.count; ++j)
            if (j != i && (b.orbitAround & (1u << j)))
                periMin = std::max (periMin, std::min (3.0 * sys[j].radius + b.radius, scenePeri));

    // дальняя точка — только предел устойчивости; без предела — не дальше 4 охватов полей
    // центра. Поле при этом не меняется: часть орбиты за краем — без нот (в карточке «+ outside»)
    double m = 0;
    Vec3 c;
    for (int j = 0; j < sys.count; ++j)
        if (j != i && (b.orbitAround & (1u << j))) { m += sys[j].mass; c += sys[j].position * sys[j].mass; }
    double reach = 0;
    if (m > 0)
    {
        c = c * (1.0 / m);
        for (int j = 0; j < sys.count; ++j)
            if (j != i && (b.orbitAround & (1u << j)))
                reach = std::max (reach, (sys[j].position - c).length() + octaveFieldRadius (sys[j]));
    }
    apoMax = b.orbitApoMax > 0 ? b.orbitApoMax : (reach > 0 ? 4 * reach : 1e9);
    if (b.orbitLoose && reach > 0) apoMax = std::min (apoMax, reach); // между звёздами поля закреплены
}

void clampOrbit (double periMin, double apoMax, double& a, double& e, bool loose)
{
    e = std::clamp (e, 0.0, kOrbitShapeMax);
    a = std::max (a, 1e-6);
    if (loose)
    {
        // момент между звёздами не сохраняется — e гуляет; дальше 2a тело не уйдёт при любом e
        a = std::min (a, 0.45 * apoMax);
        return;
    }
    // форма (Shape) — главная: не влезает — уступает размер; только если орбиты такой
    // формы между пределами нет вовсе — уменьшается вытянутость
    const double eMax = apoMax > periMin ? (apoMax - periMin) / (apoMax + periMin) : 0.0;
    if (e > eMax) { e = eMax; a = 0.5 * (apoMax + periMin); return; }
    a = std::clamp (a, periMin / (1 - e), apoMax / (1 + e));
}

void OrbitControl::reset (const BodySystem& sys)
{
    for (int i = 0; i < kMaxBodies; ++i)
    {
        const size_t u = (size_t) i;
        nominal[u] = i < sys.count ? measureOrbit (sys, i) : OrbitShape {};
        active[u] = false;
        elapsed[u] = 0;
        targetA[u] = nominal[u].a;
        targetE[u] = nominal[u].e;
        knobShape[u] = nominal[u].e; // ручки по умолчанию — орбита сценария, переходов нет
        limit[u] = 0;
        knobSize[u] = 1;
    }
}

void OrbitControl::setKnobs (const BodySystem& sys, int i, double shape, double size)
{
    if (! controllable (i)) return;
    const size_t u = (size_t) i;
    // сравниваем сами ручки, а не цель после пределов: смена F или движение звёзд
    // орбиту не трогают — только поворот ручки
    if (shape == knobShape[u] && size == knobSize[u]) return;
    // size — уже ручка × опора сцены (ручку ограничивает setBodyOrbit); дальше — пределы устойчивости и полей
    const double wantA = nominal[u].a * std::max (size, 0.01);
    const double wantE = std::clamp (shape, 0.0, kOrbitShapeMax);
    if (! active[u]) { shapeMoved[u] = sizeMoved[u] = false; }
    shapeMoved[u] = shapeMoved[u] || shape != knobShape[u];
    sizeMoved[u] = sizeMoved[u] || size != knobSize[u];
    knobShape[u] = shape;
    knobSize[u] = size;
    double a = nominal[u].a * std::max (size, 0.01);
    double e = shape;
    double peri, apo;
    orbitLimits (sys, i, peri, apo, nominal[u].a * (1 - nominal[u].e));
    clampOrbit (peri, apo, a, e, sys[i].orbitLoose);
    limit[u] = 0;
    if (std::abs (a - wantA) > 1e-6 * wantA || std::abs (e - wantE) > 1e-6)
        limit[u] = (a * (1 + e) >= apo * 0.999 || (sys[i].orbitLoose && a >= 0.449 * apo)) ? 1 : 2;
    if (limit[u] && std::abs (e - wantE) < 1e-6 && std::abs (a - wantA) < 0.02 * wantA) limit[u] = 0; // мелочь — не пугать
    targetA[u] = a;
    targetE[u] = e;
    active[u] = true;
    elapsed[u] = 0;
}

bool OrbitControl::update (BodySystem& sys, double dtSim)
{
    if (dtSim <= 0) return false;
    bool changed = false;
    for (int i = 0; i < sys.count; ++i)
    {
        const size_t u = (size_t) i;
        if (! active[u]) continue;
        Body& b = sys[i];
        const auto rel = relative (sys, i);
        if (! rel.ok) { active[u] = false; continue; }

        const double aT = targetA[u], eT = targetE[u];
        const double ET = -rel.mu / (2 * aT);
        const double Lc = std::sqrt (rel.mu * aT);
        const double LT = Lc * std::sqrt (1 - eT * eT);
        const double period = kTwoPi * std::sqrt (aT * aT * aT / rel.mu);
        const double periodNow = rel.E < 0 ? kTwoPi * std::sqrt (std::pow (-rel.mu / (2 * rel.E), 3) / rel.mu) : period;

        // плоскость и направление обращения — с начала перехода
        const double rLen = rel.r.length();
        const Vec3 rh = rel.r * (1.0 / rLen);
        Vec3 n = normal[u];
        if (elapsed[u] == 0)
        {
            n = cross (rel.r, rel.u);
            if (n.length() < 1e-9 * rLen * std::max (1e-9, rel.u.length())) n = { 0, 1, 0 };
            n = n * (1.0 / n.length());
            normal[u] = n;
        }
        n = n - rh * dot (n, rh); // ⟂ радиусу
        if (n.length() < 1e-9) { active[u] = false; continue; }
        n = n * (1.0 / n.length());
        const Vec3 th = cross (n, rh);

        elapsed[u] += dtSim;
        const double ur = dot (rel.u, rh), ut = dot (rel.u, th);

        if (b.orbitLoose)
        {
            // Между звёздами эллипса нет и момент не сохраняется: Size — скорость под
            // энергию цели (энергию в поле закреплённых звёзд держит сама физика),
            // Shape — направление скорости здесь и сейчас: 0 — поперёк радиуса (кружит),
            // ближе к 1 — вдоль (ныряет между звёздами). Дальше — хаос движка.
            if (elapsed[u] > 3 * std::max (period, periodNow)) { active[u] = false; continue; }
            const double vNow = rel.u.length();
            const double vT2 = 2 * (ET - rel.phi);
            // меняется только то, чью ручку повернули: Size — скорость, Shape — направление
            const double vT = ! sizeMoved[u] ? vNow : vT2 > 0 ? std::sqrt (vT2) : vNow; // выше «потолка» — ждать
            const double k = 1 - std::exp (-dtSim / (0.02 * period));
            const double v = vNow + (vT - vNow) * k;
            const double vtNow = std::min (std::abs (ut), v);
            const double vtT = shapeMoved[u] ? v * std::sqrt (1 - eT * eT) : vtNow * (vNow > 0 ? v / vNow : 1.0);
            const double vt = vtNow + (vtT - vtNow) * k;
            const double vr = std::sqrt (std::max (0.0, v * v - vt * vt)) * (ur >= 0 ? 1.0 : -1.0);
            kick (sys, i, rel.centreVel + rh * vr + th * (vt * (ut >= 0 ? 1.0 : -1.0)) - b.velocity);
            changed = true;
            if ((vT2 > 0 || ! sizeMoved[u]) && std::abs (v - vT) < 0.003 * vT && std::abs (vt - vtT) < 0.003 * v)
                active[u] = false;
            continue;
        }
        const double L = rLen * ut; // со знаком: > 0 — прежнее направление обращения

        // отклонение в безразмерных единицах
        const double dE = (ET - rel.E) / std::abs (ET), dL = (LT - L) / Lc;
        if ((std::abs (dE) < 0.003 && std::abs (dL) < 0.0005) || elapsed[u] > 6 * std::max (period, periodNow))
        {
            active[u] = false; // на новой орбите (или не вышло) — дальше её ведёт физика
            continue;
        }

        // Мягкая тяга: за шаг сдвинуть (E, L) на долю отклонения. Малая поправка скорости
        // δv = (δr, δt) меняет E на ur·δr + ut·δt и L на r·δt — решаем это (с демпфированием:
        // в апсидах ur = 0, там двигается только момент), тягу ограничиваем долей тяготения.
        const double k = 1 - std::exp (-dtSim / (0.06 * period)); // ≈ за четверть витка
        const double wantE = dE * k, wantL = dL * k;
        const double j11 = ur / std::abs (ET), j12 = ut / std::abs (ET), j22 = rLen / Lc; // J = [[j11 j12] [0 j22]]
        // δv = Jᵀ (J Jᵀ + λ I)⁻¹ want
        const double lam = 1e-4 * (j11 * j11 + j12 * j12 + j22 * j22);
        const double a11 = j11 * j11 + j12 * j12 + lam, a12 = j12 * j22, a22 = j22 * j22 + lam;
        const double det = a11 * a22 - a12 * a12;
        if (std::abs (det) < 1e-300) continue;
        const double y1 = ( a22 * wantE - a12 * wantL) / det;
        const double y2 = (-a12 * wantE + a11 * wantL) / det;
        double dvr = j11 * y1, dvt = j12 * y1 + j22 * y2;

        const double maxDv = 0.5 * rel.mu / (rLen * rLen + sys.softening * sys.softening) * dtSim;
        const double dv = std::hypot (dvr, dvt);
        if (dv > maxDv) { dvr *= maxDv / dv; dvt *= maxDv / dv; }

        kick (sys, i, rh * dvr + th * dvt);
        changed = true;
    }
    return changed;
}

} // namespace tb
