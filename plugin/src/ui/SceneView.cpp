#include "SceneView.h"
#include "Theme.h"
#include "Raster.h"
#include "core/Music.h"
#if THREEBODY_FILAMENT
 #include "ui3d/Celestial.h"
#endif

namespace {
constexpr float kFov = 0.8f;        // вертикальный угол обзора, как у Babylon по умолчанию
constexpr float kNear = 0.1f;
constexpr float kBetaMin = 0.01f;
constexpr float kBloomScale = 0.25f;
constexpr int kTrailBuckets = 14;   // групп прозрачности на след

// Быстрый box blur по ARGB (premultiplied): горизонталь + вертикаль, n проходов.
void boxBlur (juce::Image& img, int r, int passes)
{
    if (! img.isValid() || r < 1) return;
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
    const int w = bd.width, h = bd.height;
    std::vector<juce::uint32> tmp ((size_t) juce::jmax (w, h));

    auto blurLine = [&] (juce::uint8* base, int count, int stride)
    {
        // скользящая сумма по 4 каналам
        int sum[4] {};
        auto px = [&] (int i) { return base + (size_t) juce::jlimit (0, count - 1, i) * (size_t) stride; };
        for (int i = -r; i <= r; ++i)
            for (int c = 0; c < 4; ++c) sum[c] += px (i)[c];
        const int div = 2 * r + 1;
        for (int i = 0; i < count; ++i)
        {
            juce::uint8 out[4];
            for (int c = 0; c < 4; ++c) out[c] = (juce::uint8) (sum[c] / div);
            std::memcpy (&tmp[(size_t) i], out, 4);
            const juce::uint8* add = px (i + r + 1);
            const juce::uint8* sub = px (i - r);
            for (int c = 0; c < 4; ++c) sum[c] += add[c] - sub[c];
        }
        for (int i = 0; i < count; ++i)
            std::memcpy (base + (size_t) i * (size_t) stride, &tmp[(size_t) i], 4);
    };

    for (int p = 0; p < passes; ++p)
    {
        for (int y = 0; y < h; ++y) blurLine (bd.getLinePointer (y), w, bd.pixelStride);
        for (int x = 0; x < w; ++x) blurLine (bd.getPixelPointer (x, 0), h, bd.lineStride);
    }
}

juce::Colour bodyColour (const tb::Body& b, float factor = 1.0f)
{
    return juce::Colour::fromFloatRGBA (juce::jmin (1.0f, b.color[0] * factor),
                                        juce::jmin (1.0f, b.color[1] * factor),
                                        juce::jmin (1.0f, b.color[2] * factor), 1.0f);
}
} // namespace

SceneView::SceneView (SceneSource& p) : processor (p)
{
    setOpaque (true);
    clearTrails();
    syncFromViewState();
    // 3Body MIDI: кадр — в такт монитору. Таймер на 60 Гц не попадает в кадры экрана, и окно
    // обновлялось через раз (~30 к/с). 3Body Pad — как было, таймером.
    if (processor.cameraControls())
        vblank = std::make_unique<juce::VBlankAttachment> (this, [this] { timerCallback(); });
    else
        startTimerHz (60);
}

SceneView::~SceneView()
{
    vblank.reset();
    stopTimer();
}

void SceneView::syncFromViewState()
{
    auto v = processor.getViewState();
    showTrails = v.getProperty ("trails", true);
    showGrid = v.getProperty ("grid", true);
    topView = v.getProperty ("topView", false);
    showRings = v.getProperty ("rings", true);
#if THREEBODY_FILAMENT
    use3d = v.getProperty ("scene3d", true) && std::getenv ("THREEBODY_FORCE2D") == nullptr;
#endif
    const int len = v.getProperty ("trailLength", 260);
    alpha = (float) (double) v.getProperty ("camAlpha", (double) alpha);
    beta = (float) (double) v.getProperty ("camBeta", (double) beta);
    radius = (float) (double) v.getProperty ("camRadius", (double) radius);
    if (processor.cameraControls())
    {
        follow = v.getProperty ("follow", -2);
        trailScale = juce::jlimit (0.0, 2.0, (double) v.getProperty ("trailScale", 1.0));
    }
    if (len != trailLength)
    {
        trailLength = juce::jlimit (0, 2000, len);
        clearTrails();
    }
}

void SceneView::saveCamera()
{
    auto v = processor.getViewState();
    v.setProperty ("camAlpha", (double) alpha, nullptr);
    v.setProperty ("camBeta", (double) beta, nullptr);
    v.setProperty ("camRadius", (double) radius, nullptr);
}

void SceneView::clearTrails()
{
    const int cap = processor.trailSimTime() > 0 ? kTimedTrailBuffer : trailLength;
    lastTrailTime = -1e300;
    trails.assign ((size_t) tb::kMaxBodies, std::vector<V3> ((size_t) juce::jmax (1, cap)));
    trailTimes.assign ((size_t) tb::kMaxBodies, std::vector<double> ((size_t) juce::jmax (1, cap)));
    trailTurns.assign ((size_t) tb::kMaxBodies, std::vector<double> ((size_t) juce::jmax (1, cap)));
    trailHead.assign ((size_t) tb::kMaxBodies, 0);
    trailSize.assign ((size_t) tb::kMaxBodies, 0);
}

void SceneView::timerCallback()
{
    if (std::getenv ("THREEBODY_STATS") != nullptr)
    {
        static int ticks = 0; static double start = 0;
        ++ticks;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - start > 1000) { std::fprintf (stderr, "[tick] %d/s\n", ticks); ticks = 0; start = now; }
    }
    if (processor.cameraControls()) interpolateSnapshot();
    else processor.copySnapshot (snap);

    if (snap.generation != lastGeneration)
    {
        lastGeneration = snap.generation;
        for (auto& t : lastTargetA) t = 0; // новая система — ручки на месте, призрак не нужен
        for (auto& t : orbitShowUntil) t = 0;
        clearTrails();
    }

    // новая точка следа — только если время симуляции шло (на паузе след стоит).
    // По времени (3Body MIDI): точка через равные промежутки времени симуляции —
    // хвост всегда одной длины во времени (≈ виток), как бы часто ни рисовалось окно.
    const double trailTime = processor.trailSimTime();
    const bool timed = trailTime > 0;
    if (timed && (int) trails.front().size() != kTimedTrailBuffer)
        clearTrails();
    const bool due = timed ? snap.simTime - lastTrailTime >= trailTime / kTimedTrailPoints || snap.simTime < lastTrailTime
                           : std::abs (snap.simTime - lastSimTime) > 0;
    if (due && std::abs (snap.simTime - lastSimTime) > 0 && (timed || trailLength > 0))
    {
        lastSimTime = snap.simTime;
        lastTrailTime = snap.simTime;
        for (int i = 0; i < snap.count; ++i)
        {
            auto& buf = trails[(size_t) i];
            int& head = trailHead[(size_t) i];
            buf[(size_t) head] = { snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z };
            trailTimes[(size_t) i][(size_t) head] = snap.simTime;
            trailTurns[(size_t) i][(size_t) head] = snap.bodies[i].turns; // поворот считает процессор
            head = (head + 1) % (int) buf.size();
            trailSize[(size_t) i] = juce::jmin (trailSize[(size_t) i] + 1, (int) buf.size());
        }
    }

    // ручку повернули — показать новую орбиту
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < snap.count; ++i)
        {
            const auto& b = snap.bodies[i];
            if (b.targetA <= 0) continue;
            if (std::abs (b.targetA - lastTargetA[i]) > 1e-4f * b.targetA || std::abs (b.targetE - lastTargetE[i]) > 1e-4f)
            {
                if (lastTargetA[i] > 0) orbitShowUntil[i] = now + 2500.0; // первый кадр после сборки — не показывать
                lastTargetA[i] = b.targetA;
                lastTargetE[i] = b.targetE;
            }
            if (b.orbitMoving) orbitShowUntil[i] = std::max (orbitShowUntil[i], now + 1200.0);
        }
    }

    // камера плавно (~0.2 с) едет за телом
    {
        const int f = followIndex();
        V3 want = f >= 0 ? V3 { snap.bodies[f].x, snap.bodies[f].y, snap.bodies[f].z } : V3 {}; // центр сцены — ноль сетки
        if (f < 0 && follow == -4 && processor.cameraControls()) // центр масс системы
        {
            double m = 0, x = 0, y = 0, z = 0;
            for (int i = 0; i < snap.count; ++i)
            {
                const auto& b = snap.bodies[i];
                m += b.mass; x += b.mass * b.x; y += b.mass * b.y; z += b.mass * b.z;
            }
            if (m > 0) want = { (float) (x / m), (float) (y / m), (float) (z / m) };
        }
        const float k = 1.0f - std::exp (-1.0f / (60.0f * 0.2f));
        camTarget = { camTarget.x + (want.x - camTarget.x) * k, camTarget.y + (want.y - camTarget.y) * k,
                      camTarget.z + (want.z - camTarget.z) * k };
    }

    // всё, кроме прямоугольника под непрозрачной панелью. 3Body MIDI — одной областью: на Linux JUCE
    // ждёт, пока X выведет каждый прямоугольник, и четыре отдельных вывода съедали каждый второй кадр.
    const auto all = getLocalBounds();
    if (panelBounds.isEmpty() || processor.cameraControls())
    {
        repaint();
    }
    else
    {
        repaint (all.withLeft (panelBounds.getRight()));
        repaint (all.withRight (panelBounds.getRight()).withBottom (panelBounds.getY()));
        repaint (all.withRight (panelBounds.getRight()).withTop (panelBounds.getBottom()));
        repaint (all.withRight (panelBounds.getX()));
    }
}

void SceneView::interpolateSnapshot()
{
    processor.copySnapshot (snap); // ноты, подписи и пр. — свежие; положения тел — по часам картинки ниже
    const double now = juce::Time::getMillisecondCounterHiRes();

    const bool reset = keyCount == 0 || snap.generation != keyGeneration || snap.count != keyBodies
                    || snap.simTime < keys[(size_t) keyCount - 1].sim;
    auto store = [&] (Key& k)
    {
        k.sim = snap.simTime; k.at = now;
        for (int i = 0; i < snap.count; ++i) k.pos[(size_t) i] = { snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z };
    };
    if (reset)
    {
        keyCount = 1; store (keys[0]);
        keyGeneration = snap.generation; keyBodies = snap.count;
        playSim = snap.simTime; playAt = now; simRate = 0;
        return;
    }

    const Key& last = keys[(size_t) keyCount - 1];
    if (snap.simTime > last.sim) // пришёл новый блок
    {
        const double gap = now - last.at;
        const bool resumed = gap > 6.0 * blockMs + 50.0; // после паузы старые снимки не годятся для скорости
        if (resumed) { keys[0] = last; keyCount = 1; }
        else blockMs += (juce::jlimit (2.0, 200.0, gap) - blockMs) * 0.1;
        if (keyCount == kKeys) { std::move (keys.begin() + 1, keys.end(), keys.begin()); --keyCount; }
        store (keys[(size_t) keyCount++]);
        const Key& first = keys[0];
        const Key& newest = keys[(size_t) keyCount - 1];
        if (keyCount >= 3 && newest.at > first.at)
        {
            // сим. время на мс по окну ~8 блоков; сглажено — дрожь прихода блоков не дёргает скорость
            const double est = (newest.sim - first.sim) / (newest.at - first.at);
            simRate = simRate > 0 && ! resumed && std::abs (est - simRate) < 0.5 * simRate ? simRate + (est - simRate) * 0.05 : est;
        }
        if (resumed) playSim = std::max (playSim, first.sim);
    }

    // часы картинки: шаг с измеренной скоростью + мягкая подтяжка к «свежий снимок − 1.5 блока»
    const Key& first = keys[0];
    const Key& newest = keys[(size_t) keyCount - 1];
    const double dt = juce::jlimit (0.0, 100.0, now - playAt);
    playAt = now;
    playSim += simRate * dt;
    const double want = newest.sim + simRate * ((now - newest.at) - 1.5 * blockMs);
    playSim += (want - playSim) * juce::jlimit (0.0, 1.0, dt / 500.0); // ~0.5 с на выравнивание
    playSim = juce::jlimit (first.sim, newest.sim, playSim);

    // положение — между двумя соседними снимками
    int k = 0;
    while (k + 2 < keyCount && keys[(size_t) k + 1].sim < playSim) ++k;
    const Key& a = keys[(size_t) k];
    const Key& b = keys[(size_t) juce::jmin (k + 1, keyCount - 1)];
    const double span = b.sim - a.sim;
    const float t = span > 0 ? (float) juce::jlimit (0.0, 1.0, (playSim - a.sim) / span) : 1.0f;
    for (int i = 0; i < snap.count; ++i)
    {
        const auto& pa = a.pos[(size_t) i];
        const auto& pb = b.pos[(size_t) i];
        snap.bodies[i].x = pa[0] + (pb[0] - pa[0]) * t;
        snap.bodies[i].y = pa[1] + (pb[1] - pa[1]) * t;
        snap.bodies[i].z = pa[2] + (pb[2] - pa[2]) * t;
        if (span > 0) heading[(size_t) i] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
    }
}

void SceneView::resized()
{
    sceneArea = getLocalBounds();
    const int bw = juce::jmax (1, juce::roundToInt ((float) getWidth() * kBloomScale));
    const int bh = juce::jmax (1, juce::roundToInt ((float) getHeight() * kBloomScale));
    bloomImage = juce::Image (juce::Image::ARGB, bw, bh, true, juce::SoftwareImageType());
}

// ── камера и проекция ────────────────────────────────────────────────────────

void SceneView::updateCamera()
{
    const float b = topView ? kBetaMin : juce::jlimit (kBetaMin, juce::MathConstants<float>::pi - kBetaMin, beta);
    const float a = topView ? -juce::MathConstants<float>::halfPi : alpha;
    camPos = { radius * std::cos (a) * std::sin (b), radius * std::cos (b), radius * std::sin (a) * std::sin (b) };

    // левосторонняя система, как в Babylon: right = up × fwd
    const float len = std::sqrt (camPos.x * camPos.x + camPos.y * camPos.y + camPos.z * camPos.z);
    fwd = { -camPos.x / len, -camPos.y / len, -camPos.z / len };
    V3 worldUp { 0, 1, 0 };
    right = { worldUp.y * fwd.z - worldUp.z * fwd.y, worldUp.z * fwd.x - worldUp.x * fwd.z, worldUp.x * fwd.y - worldUp.y * fwd.x };
    const float rl = std::sqrt (right.x * right.x + right.y * right.y + right.z * right.z);
    right = { right.x / rl, right.y / rl, right.z / rl };
    up = { fwd.y * right.z - fwd.z * right.y, fwd.z * right.x - fwd.x * right.z, fwd.x * right.y - fwd.y * right.x };

    focal = (float) getHeight() * 0.5f / std::tan (kFov * 0.5f) * pxScale;
    // центр кадра — посередине свободной от панели области
    cx = ((float) leftInset + (float) (getWidth() - leftInset) * 0.5f) * pxScale;
    cy = (float) getHeight() * 0.5f * pxScale;
}

int SceneView::selectedIndex() const
{
    if (! processor.cameraControls()) return -1;
    const int sel = processor.getViewState().getProperty ("selected", -1);
    if (sel >= 0 && sel < snap.count) return sel;
    int best = 0; // −1 — самое тяжёлое
    for (int i = 1; i < snap.count; ++i)
        if (snap.bodies[i].mass > snap.bodies[best].mass) best = i;
    return snap.count > 0 ? best : -1;
}

float SceneView::bodyRadius (int i) const
{
    const auto& base = processor.getBaseSystem();
    if (i < 0 || i >= base.count) return 0.5f;
    return base[i].radius;
}

int SceneView::followIndex() const
{
    if (! processor.cameraControls() || snap.count <= 0) return -1;
    if (follow >= 0) return follow < snap.count ? follow : -1;
    if (follow == -3) // выделенное тело
    {
        const int sel = selectedIndex();
        return sel >= 0 && sel < snap.count ? sel : -1;
    }
    return -1; // центр сцены (0, 0, 0) — и для старого «самое тяжёлое» (−1); центр масс (−4) — не тело
}

SceneView::V3 SceneView::toCamera (V3 p) const
{
    const V3 d { p.x - camTarget.x - camPos.x, p.y - camTarget.y - camPos.y, p.z - camTarget.z - camPos.z };
    return { d.x * right.x + d.y * right.y + d.z * right.z,
             d.x * up.x + d.y * up.y + d.z * up.z,
             d.x * fwd.x + d.y * fwd.y + d.z * fwd.z };
}

SceneView::Projected SceneView::projectCam (V3 c) const
{
    Projected pr;
    if (c.z < kNear) return pr;
    pr.scale = focal / c.z;
    pr.x = cx + c.x * pr.scale;
    pr.y = cy - c.y * pr.scale;
    pr.depth = c.z;
    pr.visible = true;
    return pr;
}

SceneView::Projected SceneView::project (V3 p) const
{
    return projectCam (toCamera (p));
}

// ── рисование ────────────────────────────────────────────────────────────────

void SceneView::paint (juce::Graphics& g)
{
    const double paintStart = juce::Time::getMillisecondCounterHiRes();
    // 3Body MIDI: положения — на момент самой перерисовки (она реже и неровнее, чем VBlank)
    if (processor.cameraControls()) interpolateSnapshot();
#if THREEBODY_DEV_HOOKS
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    double tp = t0;
    auto lap = [&] (int i) { const double t = juce::Time::getMillisecondCounterHiRes(); sectionMs[i] += t - tp; tp = t; };
#else
    auto lap = [] (int) {};
#endif
    // 3Body MIDI: кадр — в физических пикселях экрана (Retina, Windows 125–200 %),
    // иначе растянутая картинка мылит. Подписи рисуются поверх в логических.
    pxScale = processor.cameraControls()
                ? juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor()) : 1.0f;
    updateCamera();
    const int fw = juce::jmax (1, juce::roundToInt ((float) getWidth() * pxScale));
    const int fh = juce::jmax (1, juce::roundToInt ((float) getHeight() * pxScale));
    if (! frame.isValid() || frame.getWidth() != fw || frame.getHeight() != fh)
    {
        frame = juce::Image (juce::Image::RGB, fw, fh, false, juce::SoftwareImageType());
        bloomImage = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) fw * kBloomScale)),
                                  juce::jmax (1, juce::roundToInt ((float) fh * kBloomScale)), true, juce::SoftwareImageType());
    }

#if THREEBODY_FILAMENT
    const bool in3d = use3d && processor.cameraControls() && render3d();
#else
    const bool in3d = false;
#endif
    // 1) фон, сетка и неактивные кольца — прямо в пиксели (в 3D фон и тела уже нарисовал Filament)
    {
        juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readWrite);
        const raster::Canvas cv (bd);
        if (! in3d)
        {
            raster::fill (cv, juce::Colour::fromFloatRGBA (0.02f, 0.025f, 0.05f, 1.0f));
            if (showGrid) drawGrid (cv);
        }
        lap (0);
        if (! in3d) drawFieldEdges (cv); // в 3D кольца — ленты в Filament
        drawOrbits (cv);
    }
    // 2) активные кольца, следы, тела — через juce::Graphics (их мало)
    {
        juce::Graphics fg (frame);
        lap (1);
        if (showTrails && ! in3d) // в 3D хвостов нет
        {
            drawTrails (fg, 3.0f, 0.22f); // мягкое свечение следа (вместо bloom — дешевле)
            drawTrails (fg, 1.0f, 1.0f);
        }
        lap (2);
        if (! in3d) drawBodies (fg, false);
#if THREEBODY_FILAMENT
        else drawSelection (fg);
#endif
        lap (3);
    }
    // 3) bloom: уменьшенная копия ярких элементов, блюр, аддитивно поверх кадра (в 3D — свой bloom у Filament)
    if (! in3d) drawBloom();
    lap (4);

    if (frame.getWidth() == getWidth()) // масштаб 1 — без пересчёта
        g.drawImageAt (frame, 0, 0);
    else
        g.drawImageTransformed (frame, juce::AffineTransform::scale (1.0f / pxScale));
    pxScale = 1.0f; // подписи, мышь — в логических координатах
    updateCamera();
    drawLabels (g);
    drawReadout (g);
    lap (5);

    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        paintAccum += now - paintStart;
        ++paintCounter;
        if (now - paintWindowStart >= 1000.0)
        {
            paintsPerSec = paintCounter;
            paintMsAvg = paintAccum / juce::jmax (1, paintCounter);
            paintCounter = 0; paintAccum = 0; paintWindowStart = now;
        }
    }
#if THREEBODY_DEV_HOOKS
    paintMsSum += juce::Time::getMillisecondCounterHiRes() - t0;
    if (++paintCount == 120)
    {
        std::fprintf (stderr, "[dev] paint avg %.2f ms (%d bodies)\n", paintMsSum / paintCount, snap.count);
        paintMsSum = 0; paintCount = 0;
    }
#endif
}

bool SceneView::projectSegment (V3 a, V3 b, juce::Point<float>& pa, juce::Point<float>& pb) const
{
    V3 ca = toCamera (a), cb = toCamera (b);
    if (ca.z < kNear && cb.z < kNear) return false;
    if (ca.z < kNear || cb.z < kNear) // клип по ближней плоскости
    {
        const float t = (kNear - ca.z) / (cb.z - ca.z);
        const V3 m { ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t, kNear };
        if (ca.z < kNear) ca = m; else cb = m;
    }
    const auto p0 = projectCam (ca), p1 = projectCam (cb);
    pa = { p0.x, p0.y };
    pb = { p1.x, p1.y };
    return true;
}

void SceneView::drawGrid (const raster::Canvas& cv)
{
    // плоскость y = 0, 200×200, линия каждые 2 единицы, главная — каждые 10
    const float half = 100.0f, stepSize = 2.0f;
    const auto minor = raster::rgba (juce::Colour::fromFloatRGBA (0.28f, 0.38f, 0.6f, 0.08f));
    const auto major = raster::rgba (juce::Colour::fromFloatRGBA (0.28f, 0.38f, 0.6f, 0.22f));

    // сетка неподвижна в мире, но её квадрат едет за камерой (шагом главной линии)
    const float ox = 10.0f * std::round (camTarget.x / 10.0f), oz = 10.0f * std::round (camTarget.z / 10.0f);
    const int n = (int) (2 * half / stepSize);
    juce::Point<float> pa, pb;
    for (int i = 0; i <= n; ++i)
    {
        const float t = -half + (float) i * stepSize;
        const auto& col = (i % 5 == 0) ? major : minor;
        if (projectSegment ({ ox + t, 0, oz - half }, { ox + t, 0, oz + half }, pa, pb)) raster::line (cv, pa.x, pa.y, pb.x, pb.y, col);
        if (projectSegment ({ ox - half, 0, oz + t }, { ox + half, 0, oz + t }, pa, pb)) raster::line (cv, pa.x, pa.y, pb.x, pb.y, col);
    }
}

// Граница поля каждого носителя (в плоскости XZ): внутри — ноты лада, снаружи —
// пустота. В 3Body MIDI (поле-октава) — ещё и кольца нот, тоньше границы.
void SceneView::drawFieldEdges (const raster::Canvas& cv)
{
    const auto fp = processor.getFieldParams();
    const float bandScale = fp.bandScale;
    const float field = fp.fieldRadius;
    const int root = fp.root;
    const auto col = raster::rgba (juce::Colour::fromFloatRGBA (0.5f, 0.52f, 0.6f, 0.3f));
    const bool rings = processor.showNoteLabels();
    if (rings && ! showRings) return; // 3Body MIDI: кольца нот выключены кнопкой

    // width — толщина в логических пикселях: толстая линия = несколько сдвинутых тонких
    auto circle = [&] (V3 c, float r, const raster::RGBA& colour, float width = 1.0f)
    {
        const auto pc = project (c);
        const int seg = juce::jlimit (32, 200, pc.visible ? (int) (r * pc.scale * 0.35f) : 64);
        const int passes = juce::jmax (1, juce::roundToInt (width * pxScale));
        juce::Point<float> p0, p1;
        V3 prev { c.x + r, c.y, c.z };
        for (int k = 1; k <= seg; ++k)
        {
            const float a = juce::MathConstants<float>::twoPi * (float) k / (float) seg;
            const V3 w { c.x + r * std::cos (a), c.y, c.z + r * std::sin (a) };
            if (projectSegment (prev, w, p0, p1))
            {
                if (passes == 1) raster::line (cv, p0.x, p0.y, p1.x, p1.y, colour);
                else
                {
                    // сдвиг поперёк отрезка
                    const float dx = p1.x - p0.x, dy = p1.y - p0.y, len = std::max (1e-3f, std::hypot (dx, dy));
                    const float nx = -dy / len, ny = dx / len;
                    for (int q = 0; q < passes; ++q)
                    {
                        const float o = (float) q - 0.5f * (float) (passes - 1);
                        raster::line (cv, p0.x + nx * o, p0.y + ny * o, p1.x + nx * o, p1.y + ny * o, colour);
                    }
                }
            }
            prev = w;
        }
    };

    for (int i = 0; i < snap.count; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Carrier) continue;
        const V3 c { b.x, b.y, b.z };
        const float r = b.fieldRadius > 0 ? b.fieldRadius
                                          : (float) tb::effectiveFieldRadius (b.mass, bandScale, field, root, b.scale);
        if (! rings) { circle (c, r, col); continue; } // 3Body Pad — как было
        // 3Body MIDI: кольца нот — в цвете носителя, толще и ярче, край поля — ещё заметнее
        const auto& base = processor.getBaseSystem();
        const auto tint = (i < base.count ? juce::Colour::fromFloatRGBA (base[i].color[0], base[i].color[1], base[i].color[2], 1.0f)
                                          : juce::Colour (0xff8890a0)).interpolatedWith (juce::Colours::white, 0.35f);
        if (b.fieldRadius > 0 && b.rings.valid())
            for (int k = 0; k <= b.rings.last; ++k) // k = 0 — внутренняя граница (край тела)
                circle (c, (float) b.rings.edge[k], raster::rgba (tint.withAlpha (0.38f)), 1.6f);
        circle (c, r, raster::rgba (tint.withAlpha (0.7f)), 2.4f);
    }

    // Space (Sequence) — кольца от центра сцены нейтральным цветом, край чуть ярче колец
    if (rings && snap.spaceMode == tb::SpaceMode::Sequence && snap.spaceRings.valid())
    {
        const V3 c {};
        const auto edge = raster::rgba (juce::Colour::fromFloatRGBA (0.88f, 0.88f, 0.96f, 0.6f));
        const auto ring = raster::rgba (juce::Colour::fromFloatRGBA (0.88f, 0.88f, 0.96f, 0.3f));
        for (int k = 1; k <= snap.spaceRings.last; ++k)
            circle (c, (float) snap.spaceRings.edge[k], ring, 1.6f);
        circle (c, (float) snap.spaceRings.edge[snap.spaceRings.last + 1], edge, 2.4f);
    }
}

// Призрак орбиты: пунктир — куда ведут ручки Shape / Size, тонкая линия — орбита сейчас.
void SceneView::drawOrbits (const raster::Canvas& cv)
{
    const auto& base = processor.getBaseSystem();
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < juce::jmin (snap.count, base.count); ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.targetA <= 0 || b.orbitA <= 0 || b.orbitLoose) continue;
        const bool selected = i == selectedIndex();
        const double left = orbitShowUntil[i] - now;
        if (left <= 0 && ! selected) continue;
        const float fade = left <= 0 ? 1.0f : (float) juce::jlimit (0.0, 1.0, left / 800.0);

        const V3 c { b.ocx, b.ocy, b.ocz }, n { b.onx, b.ony, b.onz }, p { b.opx, b.opy, b.opz };
        const V3 q { n.y * p.z - n.z * p.y, n.z * p.x - n.x * p.z, n.x * p.y - n.y * p.x }; // n × p
        const auto col = juce::Colour::fromFloatRGBA (base[i].color[0], base[i].color[1], base[i].color[2], 1.0f)
                             .interpolatedWith (juce::Colours::white, 0.35f);

        auto ellipse = [&] (float a, float e, float opacity, bool dashed)
        {
            const auto rgba = raster::rgba (col.withAlpha (opacity * fade));
            const float bAxis = a * std::sqrt (juce::jmax (0.0f, 1.0f - e * e));
            const int seg = 160;
            juce::Point<float> pa, pb;
            auto at = [&] (int k)
            {
                const float E = juce::MathConstants<float>::twoPi * (float) k / (float) seg;
                const float x = a * (std::cos (E) - e), y = bAxis * std::sin (E);
                return V3 { c.x + p.x * x + q.x * y, c.y + p.y * x + q.y * y, c.z + p.z * x + q.z * y };
            };
            V3 prev = at (0);
            for (int k = 1; k <= seg; ++k)
            {
                const V3 w = at (k);
                if ((! dashed || (k / 3) % 2 == 0) && projectSegment (prev, w, pa, pb))
                    raster::line (cv, pa.x, pa.y, pb.x, pb.y, rgba);
                prev = w;
            }
        };
        if (selected && left <= 0)
        {
            ellipse (b.orbitA, juce::jlimit (0.0f, 0.99f, b.orbitE), 0.35f, false); // выделенное — орбита всегда
            continue;
        }
        ellipse (b.orbitA, juce::jlimit (0.0f, 0.99f, b.orbitE), 0.25f, false); // сейчас
        ellipse (b.targetA, juce::jlimit (0.0f, 0.99f, b.targetE), b.orbitMoving ? 0.95f : 0.7f, true); // цель
    }
}

void SceneView::drawTrails (juce::Graphics& g, float widthScale, float alphaScale)
{
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count);

    const double trailTime = processor.trailSimTime() * trailScale;
    const double maxTurns = 0.75 * juce::MathConstants<double>::twoPi * trailScale; // ¾ оборота × Trail
    if (processor.trailSimTime() > 0 && trailScale <= 0) return;

    // камера следит за телом — хвосты рисуются относительно него: вокруг носителя
    // видна сама форма орбиты, а не след, размазанный движением носителя
    const int f = followIndex();
    const bool relative = f >= 0 && processor.trailSimTime() > 0;

    for (int i = 0; i < n; ++i)
    {
        int size = trailSize[(size_t) i];
        const auto& buf = trails[(size_t) i];
        const int cap = (int) buf.size();
        const int head = trailHead[(size_t) i];
        if (processor.trailSimTime() > 0)
        {
            // у тела с центром орбиты — по оборотам вокруг него (быстрое ближнее тело не
            // обматывает носитель), с потолком по времени; у остальных — по времени
            const auto& times = trailTimes[(size_t) i];
            const auto& turns = trailTurns[(size_t) i];
            const bool byTurns = snap.bodies[i].hasTurns;
            const double timeCap = byTurns ? 4.0 * processor.trailSimTime() : trailTime;
            const double turnNow = snap.bodies[i].turns;
            int keep = 0;
            while (keep < size)
            {
                const int k = (head - 1 - keep + 2 * cap) % cap;
                if (snap.simTime - times[(size_t) k] > timeCap) break;
                if (byTurns && turnNow - turns[(size_t) k] > maxTurns) break;
                ++keep;
            }
            size = keep;
            // 3Body MIDI: хвост — короткий след движения, не длиннее 5 радиусов тела
            if (processor.cameraControls() && size > 1)
            {
                const float maxLen = 5.0f * bodyRadius (i);
                float len = 0;
                int k = 1;
                for (; k < size; ++k)
                {
                    const V3 a = buf[(size_t) ((head - k + 2 * cap) % cap)], b = buf[(size_t) ((head - k - 1 + 2 * cap) % cap)];
                    len += std::sqrt ((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
                    if (len > maxLen) break;
                }
                size = juce::jmin (size, k + 1);
            }
        }
        if (size < 2) continue;
        const int oldest = (head - size + cap) % cap;
        const juce::Colour col = bodyColour (base[i]);
        const float worldWidth = processor.cameraControls() ? juce::jmin (0.35f, bodyRadius (i) * 0.56f) // схема: хвост тонкий у любого тела
                                                           : bodyRadius (i) * 0.28f * 2.0f; // как TrailMesh в Babylon (диаметр)

        const auto& fbuf = trails[(size_t) juce::jmax (0, f)];
        const V3 fnow = f >= 0 ? V3 { snap.bodies[f].x, snap.bodies[f].y, snap.bodies[f].z } : V3 {};
        auto point = [&] (int j)
        {
            const size_t k = (size_t) ((oldest + j) % cap);
            const V3 p = buf[k];
            if (! relative) return p;
            const V3 q = fbuf[k]; // буферы всех тел пишутся вместе — та же точка времени
            return V3 { p.x - q.x + fnow.x, p.y - q.y + fnow.y, p.z - q.z + fnow.z };
        };

        // группы по возрасту: свой Path, прозрачность и толщина на каждую
        for (int bucket = 0; bucket < kTrailBuckets; ++bucket)
        {
            const int from = bucket * (size - 1) / kTrailBuckets;
            const int to = (bucket + 1) * (size - 1) / kTrailBuckets;
            if (to <= from) continue;
            const float age = ((float) bucket + 0.5f) / (float) kTrailBuckets; // 0 = хвост, 1 = голова

            juce::Path path;
            bool drawing = false;
            float scaleSum = 0; int scaleCount = 0;
            for (int j = from; j <= to; ++j)
            {
                const auto p = project (point (j));
                if (! p.visible) { drawing = false; continue; }
                if (! drawing) { path.startNewSubPath (p.x, p.y); drawing = true; }
                else path.lineTo (p.x, p.y);
                scaleSum += p.scale; ++scaleCount;
            }
            if (scaleCount == 0) continue;
            const float px = juce::jmax (0.6f, worldWidth * (scaleSum / (float) scaleCount) * (0.25f + 0.75f * age)) * widthScale;
            g.setColour (col.withAlpha (juce::jlimit (0.0f, 1.0f, 0.55f * age * age * alphaScale)));
            g.strokePath (path, juce::PathStrokeType (px, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
}

void SceneView::drawBodies (juce::Graphics& g, bool glowOnly)
{
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count);

    // от дальних к ближним
    int order[tb::kMaxBodies];
    Projected proj[tb::kMaxBodies];
    for (int i = 0; i < n; ++i)
    {
        order[i] = i;
        proj[i] = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
    }
    std::sort (order, order + n, [&] (int a, int b) { return proj[a].depth > proj[b].depth; });

    for (int k = 0; k < n; ++k)
    {
        const int i = order[k];
        const auto& p = proj[i];
        if (! p.visible) continue;
        const auto& body = base[i];
        const bool extractor = snap.bodies[i].role == tb::Role::Extractor;
        const float glow = extractor ? 1.8f : 0.85f; // как emissive в веб-версии
        const float r = juce::jmax (processor.cameraControls() ? 2.5f : 1.5f, bodyRadius (i) * p.scale);
        const juce::Colour col = bodyColour (body);

        // ореол
        const float halo = r * (processor.cameraControls() ? (extractor ? 3.0f : 2.0f) : (extractor ? 4.0f : 3.0f)); // схема: ореол не съедает соседей
        juce::ColourGradient haloGrad (col.withAlpha (glowOnly ? 0.9f : 0.35f * glow), p.x, p.y,
                                       col.withAlpha (0.0f), p.x + halo, p.y, true);
        g.setGradientFill (haloGrad);
        g.fillEllipse (p.x - halo, p.y - halo, halo * 2, halo * 2);

        if (glowOnly) continue;

        // сфера: яркий центр со смещённым бликом → цвет к краю
        juce::ColourGradient sphere (col.interpolatedWith (juce::Colours::white, extractor ? 0.65f : 0.45f),
                                     p.x - r * 0.3f, p.y - r * 0.3f,
                                     bodyColour (body, 0.55f), p.x + r, p.y + r, true);
        g.setGradientFill (sphere);
        g.fillEllipse (p.x - r, p.y - r, r * 2, r * 2);

        if (i == selectedIndex()) // выделенное тело — кольцо вокруг
        {
            const float ring = r + 5.0f;
            g.setColour (juce::Colours::white.withAlpha (0.75f));
            g.drawEllipse (p.x - ring, p.y - ring, ring * 2, ring * 2, 1.5f);
        }
    }
}

#if THREEBODY_FILAMENT
bool SceneView::render3d()
{
    if (failed3d) return false;
    if (scene3d == nullptr)
    {
        scene3d = std::make_unique<Scene3D>();
        if (! scene3d->ok()) { scene3d.reset(); failed3d = true; return false; }
    }
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count, tb::kMaxBodies);

    Scene3D::Frame f;
    auto& cam = f.camera;
    cam.eye[0] = camTarget.x + camPos.x; cam.eye[1] = camTarget.y + camPos.y; cam.eye[2] = camTarget.z + camPos.z;
    cam.target[0] = camTarget.x; cam.target[1] = camTarget.y; cam.target[2] = camTarget.z;
    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
    cam.focal = focal; cam.cx = cx; cam.cy = cy;

    // Кто кем выглядит. Звёзды — сами светятся. Носители-не-звёзды — гиганты по массе (самый тяжёлый —
    // Юпитер, дальше Сатурн, Нептун, Уран и сгенерированные). Остальные — каменные планеты и спутники:
    // 13 типов без повторов в сцене, со сдвигом по сценарию (от имён тел) — у каждой сцены свой набор.
    auto isStar = [&] (int i) { return base[i].star && snap.bodies[i].role == tb::Role::Carrier; };
    auto isGiant = [&] (int i) { return ! isStar (i) && snap.bodies[i].role == tb::Role::Carrier; };
    auto isRocky = [&] (int i) { return ! isStar (i) && ! isGiant (i); };
    auto heavierAmong = [&] (int i, auto&& group)
    {
        int r = 0;
        for (int j = 0; j < n; ++j)
            if (j != i && group (j) && (base[j].mass > base[i].mass || (base[j].mass == base[i].mass && j < i))) ++r;
        return r;
    };
    std::uint32_t sceneHash = 2166136261u;
    for (int i = 0; i < n; ++i)
        for (const char* c = base[i].name; *c != 0; ++c) sceneHash = (sceneHash ^ (std::uint8_t) *c) * 16777619u;

    // масштаб: звезда — крупнее всего; гиганты — как тело в 2D, но не больше 0.6 самой маленькой звезды;
    // каменные и луны — не больше половины самого маленького гиганта (или 0.3 звезды)
    float minStar = 1e30f, minGiant = 1e30f;
    for (int i = 0; i < n; ++i)
        if (isStar (i)) minStar = juce::jmin (minStar, bodyRadius (i));
    auto giantRadius = [&] (int i) { return juce::jmin (bodyRadius (i), 0.6f * minStar); };
    for (int i = 0; i < n; ++i)
        if (isGiant (i)) minGiant = juce::jmin (minGiant, giantRadius (i));
    const float rockyMax = juce::jmin (0.5f * minGiant, 0.3f * minStar);

    Scene3D::Body bodies[tb::kMaxBodies];
    float minPx[tb::kMaxBodies] {}; // не меньше ~10 px в диаметре — после размера из dev-панели
    bool stars = false;
    for (int i = 0; i < n; ++i)
    {
        auto& b = bodies[i];
        const auto& live = snap.bodies[i];
        b.pos[0] = live.x; b.pos[1] = live.y; b.pos[2] = live.z;
        for (int k = 0; k < 3; ++k) b.colour[k] = base[i].color[k];
        const float r = bodyRadius (i);
        const auto pr = project ({ live.x, live.y, live.z });
        minPx[i] = pr.visible && pr.scale > 0 ? 5.0f * pxScale / pr.scale : 0.0f;
        if (isStar (i))
        {
            b.kind = Scene3D::Kind::Star;
            b.radius = r;
            stars = true;
        }
        else if (isGiant (i))
        {
            b.kind = Scene3D::Kind::Planet;
            b.radius = giantRadius (i);
            b.look = heavierAmong (i, isGiant) % Scene3D::kNumGiants;
        }
        else
        {
            b.kind = Scene3D::Kind::Planet;
            b.radius = juce::jmin (r, rockyMax);
            b.look = Scene3D::kFirstRocky
                   + (int) (((std::uint32_t) heavierAmong (i, isRocky) + sceneHash % (std::uint32_t) Scene3D::kNumRocky)
                            % (std::uint32_t) Scene3D::kNumRocky);
        }
    }
    // вид из библиотеки Celestial (dev-панель Scene): ассет, размер, вращение, окружение; без записи — по умолчанию:
    // звёзды — по порядку, гиганты и каменные — из своих списков планет (как прежние виды: по массе и сценарию)
    if (const auto& lib = celestial::Library::get(); lib.ok())
    {
        const auto& vis = celestial::Visuals::get();
        const auto* sv = vis.find (processor.sceneKey());
        const int env = sv != nullptr ? lib.findEnv (sv->env) : -1;
        f.env = env >= 0 ? env : 0;
        static const char* const giants[] { "planet_07", "planet_08", "planet_10", "planet_03", "planet_02", "planet_05" };
        static const char* const rocky[] { "planet_01", "planet_04", "planet_06", "planet_09", "planet_11", "planet_12",
                                           "planet_13", "planet_14", "planet_02", "planet_05", "planet_03", "planet_10" };
        auto fromList = [&] (const char* const* ids, int count, int k)
        {
            for (int t = 0; t < count; ++t)
                if (const int a = lib.find (ids[(k + t) % count]); a >= 0) return a;
            return lib.nth (celestial::Cat::Planet, k);
        };
        int starNo = 0;
        for (int i = 0; i < n; ++i)
        {
            auto& b = bodies[i];
            celestial::BodyVis bv;
            if (sv != nullptr && i < (int) sv->bodies.size()) bv = sv->bodies[(size_t) i];
            int a = lib.find (bv.asset);
            if (a < 0)
                a = isStar (i)  ? lib.nth (celestial::Cat::Star, starNo)
                  : isGiant (i) ? fromList (giants, (int) std::size (giants), heavierAmong (i, isGiant))
                                : fromList (rocky, (int) std::size (rocky),
                                            heavierAmong (i, isRocky) + (int) (sceneHash % (std::uint32_t) std::size (rocky)));
            if (isStar (i)) ++starNo;
            b.asset = a;
            b.spin = bv.spin;
            const bool ship = a >= 0 && lib.assets[(size_t) a].cat == celestial::Cat::Ship;
            b.radius *= juce::jmax (0.05f, bv.size) * (ship ? vis.tweaks.shipSize : 1.0f);
            for (int k = 0; k < 3; ++k) b.dir[k] = heading[(size_t) i][(size_t) k];
        }
    }
    // не меньше ~10 px — после размера из dev-панели (иначе при отдалении камеры тело росло бы от его множителя)
    for (int i = 0; i < n; ++i)
        if (bodies[i].kind != Scene3D::Kind::Star) bodies[i].radius = juce::jmax (bodies[i].radius, minPx[i]);
    f.bodies = bodies;
    f.bodyCount = n;
    f.distantSun = ! stars;
    // далёкое солнце — как студийный свет: привязано к камере, сверху-слева со стороны зрителя. Планеты
    // всегда освещены с видимой стороны, а диск солнца никогда не встаёт за системой в центре кадра.
    {
        const V3 toSun { -0.45f * fwd.x - 0.7f * right.x + 0.55f * up.x,
                         -0.45f * fwd.y - 0.7f * right.y + 0.55f * up.y,
                         -0.45f * fwd.z - 0.7f * right.z + 0.55f * up.z };
        const float l = std::sqrt (toSun.x * toSun.x + toSun.y * toSun.y + toSun.z * toSun.z);
        f.sunDir[0] = -toSun.x / l; f.sunDir[1] = -toSun.y / l; f.sunDir[2] = -toSun.z / l;
    }
    f.time = juce::Time::getMillisecondCounterHiRes() / 1000.0;

    // кольца нот — как орбиты в эталонной сцене Celestial: у каждого радиуса оболочка + плоское кольцо;
    // ближние ярче и в цвет тела, дальние гаснут и холодеют (index.html: lay, sat)
    std::vector<Scene3D::Ring> rings;
    if (showRings)
    {
        const auto& lib = celestial::Library::get();
        auto sat = [] (std::array<float, 3> c, float k)
        {
            const float m = juce::jmax (c[0], c[1], c[2]);
            for (auto& v : c) v = juce::jmax (0.0f, m - (m - v) * k);
            return c;
        };
        const std::array<float, 3> farC { 0.50f, 0.58f, 0.90f };
        auto lay = [&] (V3 c, const std::vector<float>& radii, std::array<float, 3> col, bool star, float seed0)
        {
            const int count = (int) radii.size();
            for (int j = 0; j < count; ++j)
            {
                const float fr = (float) j / (float) juce::jmax (count - 1, 1);
                Scene3D::Ring ring;
                ring.centre[0] = c.x; ring.centre[1] = c.y; ring.centre[2] = c.z;
                ring.radius = radii[(size_t) j];
                for (int k = 0; k < 3; ++k) ring.tint[k] = col[(size_t) k] + (farC[(size_t) k] - col[(size_t) k]) * fr * 0.55f;
                ring.shellK = (star ? 0.85f : 1.0f) * (1.0f - 0.66f * fr);
                ring.ringK = (star ? 0.60f : 0.75f) * (1.0f - 0.66f * fr);
                ring.seed = seed0 + (float) j * 0.37f;
                rings.push_back (ring);
            }
        };
        for (int i = 0; i < n; ++i)
        {
            const auto& b = snap.bodies[i];
            if (b.role != tb::Role::Carrier || b.fieldRadius <= 0 || ! b.rings.valid()) continue;
            std::vector<float> radii;
            for (int k = 1; k <= b.rings.last; ++k) radii.push_back ((float) b.rings.edge[k]);
            radii.push_back (b.fieldRadius);
            // цвет: свечение ассета библиотеки (как BODY_COLOR у друга), иначе цвет тела
            std::array<float, 3> col { base[i].color[0], base[i].color[1], base[i].color[2] };
            const int a = bodies[i].asset;
            if (a >= 0 && a < (int) lib.assets.size())
                for (int k = 0; k < 3; ++k) col[(size_t) k] = lib.assets[(size_t) a].glowColour[k];
            const bool star = isStar (i);
            lay ({ b.x, b.y, b.z }, radii, sat (col, star ? 1.6f : 1.4f), star, 0.13f + (float) i * 0.71f);
        }
        if (snap.spaceMode == tb::SpaceMode::Sequence && snap.spaceRings.valid())
        {
            std::vector<float> radii;
            for (int k = 1; k <= snap.spaceRings.last + 1; ++k) radii.push_back ((float) snap.spaceRings.edge[k]);
            lay ({}, radii, { 0.80f, 0.82f, 0.95f }, false, 0.5f);
        }
    }
    f.rings = rings.data();
    f.ringCount = (int) rings.size();
    f.pxScale = pxScale;

    // след корабля: пройденный путь (буфер хвостов 2D), от новых точек к старым, по времени хвоста × Trail length
    std::vector<std::vector<std::array<float, 3>>> shipTrails ((size_t) n);
    if (const auto& lib = celestial::Library::get(); lib.ok() && processor.trailSimTime() > 0)
    {
        const double window = processor.trailSimTime() * trailScale * celestial::Visuals::get().tweaks.trailLen;
        const int fi = followIndex();
        const V3 fnow = fi >= 0 ? V3 { snap.bodies[fi].x, snap.bodies[fi].y, snap.bodies[fi].z } : V3 {};
        for (int i = 0; i < n && i < (int) trails.size(); ++i)
        {
            const int a = bodies[i].asset;
            if (a < 0 || a >= (int) lib.assets.size() || lib.assets[(size_t) a].cat != celestial::Cat::Ship) continue;
            const auto& buf = trails[(size_t) i];
            const auto& times = trailTimes[(size_t) i];
            const int cap = (int) buf.size(), head = trailHead[(size_t) i], size = trailSize[(size_t) i];
            auto& out = shipTrails[(size_t) i];
            out.push_back ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
            for (int k = 0; k < size; ++k)
            {
                const int j = (head - 1 - k + 2 * cap) % cap;
                if ((int) times.size() == cap && snap.simTime - times[(size_t) j] > window) break;
                V3 p = buf[(size_t) j];
                if (fi >= 0) // камера следит за телом — след относительно него, как в 2D
                {
                    const V3 q = trails[(size_t) fi][(size_t) j];
                    p = { p.x - q.x + fnow.x, p.y - q.y + fnow.y, p.z - q.z + fnow.z };
                }
                out.push_back ({ p.x, p.y, p.z });
            }
            bodies[i].trail = out.data();
            bodies[i].trailCount = (int) out.size();
        }
    }
    return scene3d->render (f, frame);
}

void SceneView::drawSelection (juce::Graphics& g)
{
    const int i = selectedIndex();
    if (i < 0 || i >= snap.count) return;
    const auto p = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
    if (! p.visible) return;
    const float ring = juce::jmax (2.5f, bodyRadius (i) * p.scale) + 5.0f * pxScale;
    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.drawEllipse (p.x - ring, p.y - ring, ring * 2, ring * 2, 1.5f * pxScale);
}
#endif

void SceneView::drawBloom()
{
    if (! bloomImage.isValid()) return;
    bloomImage.clear (bloomImage.getBounds());
    {
        juce::Graphics bg (bloomImage);
        bg.addTransform (juce::AffineTransform::scale (kBloomScale));
        drawBodies (bg, true); // только ореолы тел — следы светятся в основном проходе
    }
    boxBlur (bloomImage, 3, 3);

    juce::Image::BitmapData dst (frame, juce::Image::BitmapData::readWrite);
    juce::Image::BitmapData src (bloomImage, juce::Image::BitmapData::readOnly);
    raster::addUpscaled (raster::Canvas (dst), raster::Canvas (src), 0.9f);
}

// Подпись у звучащего извлекателя: нота и интервал от Root («G +7»).
void SceneView::drawLabels (juce::Graphics& g)
{
    if (! processor.showNoteLabels()) return;
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count);

    // ноты колец каждого поля: подпись в середине кольца, у каждого носителя — свой луч,
    // чтобы подписи пересекающихся полей не ложились друг на друга
    g.setFont (juce::FontOptions (10.5f));
    // подписи колец одного поля вдоль луча под углом ang; не в теле и не друг на друге
    auto ringLabels = [&] (V3 c, const tb::RingLayout& L, float ang, float bodyR, juce::Colour colour)
    {
        if (! L.valid()) return;
        const float dx = std::cos (ang), dz = std::sin (ang);
        const auto pc = project (c);
        const float bodyPx = pc.visible && bodyR > 0 ? juce::jmax (2.5f, bodyR * pc.scale) * 1.6f + 9.0f : 0.0f;
        juce::Point<float> lastLabel { -1e6f, -1e6f };
        for (int k = 0; k <= L.last; ++k)
        {
            auto at = [&] (double rr) { return project ({ c.x + dx * (float) rr, c.y, c.z + dz * (float) rr }); };
            const auto p0 = at (L.edge[k]), p1 = at (L.edge[k + 1]);
            auto pm = at (0.5 * (L.edge[k] + L.edge[k + 1]));
            if (! pm.visible || ! p0.visible || ! p1.visible) continue;
            if (std::hypot (p1.x - p0.x, p1.y - p0.y) < 9.0f) continue; // кольцо в пару пикселей — без подписи
            if (pc.visible && bodyPx > 0)
            {
                const float d = std::hypot (pm.x - pc.x, pm.y - pc.y);
                if (std::hypot (p1.x - pc.x, p1.y - pc.y) < bodyPx) continue; // кольцо целиком под телом
                if (d < bodyPx && d > 0.01f)
                {
                    pm.x = pc.x + (pm.x - pc.x) * bodyPx / d;
                    pm.y = pc.y + (pm.y - pc.y) * bodyPx / d;
                }
            }
            if (std::hypot (pm.x - lastLabel.x, pm.y - lastLabel.y) < 16.0f) continue;
            lastLabel = { pm.x, pm.y };
            const int note = L.note[k];
            const auto area = juce::Rectangle<float> (pm.x - 14.0f, pm.y - 7.0f, 28.0f, 14.0f);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.drawText (names[((note % 12) + 12) % 12], area.translated (1.0f, 1.0f), juce::Justification::centred, false);
            g.setColour (colour);
            g.drawText (names[((note % 12) + 12) % 12], area, juce::Justification::centred, false);
        }
    };

    int carrierNo = 0;
    for (int i = 0; i < n && showRings; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Carrier || b.fieldRadius <= 0) continue;
        ringLabels ({ b.x, b.y, b.z }, b.rings, -0.6f + 1.9f * (float) carrierNo++, bodyRadius (i),
                    bodyColour (base[i]).interpolatedWith (juce::Colours::white, 0.6f).withAlpha (0.7f));
    }
    if (showRings && snap.spaceMode == tb::SpaceMode::Sequence)
        ringLabels ({}, snap.spaceRings, 2.5f, 0.0f,
                    juce::Colour::fromFloatRGBA (0.85f, 0.85f, 0.95f, 0.55f));

    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

    for (int i = 0; i < n; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Extractor) continue;
        const auto p = project ({ b.x, b.y, b.z });
        if (! p.visible) continue;

        juce::String text;
        if (! b.sounding) text = "-";
        else
        {
            // в пересечении полей — все ноты тела (созвучие), ближний носитель первым; вне полей — Space
            if (b.isVoid) text << "space ";
            const int count = juce::jmax (1, b.noteCount);
            for (int k = 0; k < count; ++k)
            {
                const int note = juce::roundToInt (b.noteCount > 0 ? b.pitches[k] : b.pitch);
                const int iv = note - snap.root;
                if (k > 0) text << "  ";
                text << names[((note % 12) + 12) % 12] << " " << (iv > 0 ? "+" : "") << iv;
            }
            // режим Channels: на каких каналах сейчас ноты тела
            if (! snap.mpe && b.channelMask != 0)
            {
                text << "  " << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) << " Ch ";
                bool first = true;
                for (int ch = 1; ch <= 16; ++ch)
                    if ((b.channelMask >> ch) & 1u) { text << (first ? "" : "+") << ch; first = false; }
            }
        }

        const float r = juce::jmax (1.5f, bodyRadius (i) * p.scale);
        const auto area = juce::Rectangle<float> (p.x + r + 4.0f, p.y - r - 16.0f, 220.0f, 16.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawText (text, area.translated (1.0f, 1.0f), juce::Justification::centredLeft, false);
        g.setColour (bodyColour (base[i]).interpolatedWith (juce::Colours::white, 0.5f)
                         .withAlpha (b.sounding ? 1.0f : 0.45f));
        g.drawText (text, area, juce::Justification::centredLeft, false);
    }
}

void SceneView::drawReadout (juce::Graphics& g)
{
    const double drift = snap.energyDrift;
    juce::String s;
    s << "bodies  " << snap.count << "\n"
      << "t       " << juce::String (snap.simTime, 1) << "\n"
      << "voices  " << snap.voices << "\n"
      << "E drift " << (drift >= 0 ? "+" : "") << juce::String (drift, 3) << "%\n"
      << "CPU     " << juce::String (snap.cpu * 100.0, 1) << "%";
    if (processor.cameraControls()) // 3Body MIDI: сколько раз в секунду реально рисуется окно
        s << "\nfps     " << paintsPerSec;
#if THREEBODY_FILAMENT
    if (! use3d && std::getenv ("THREEBODY_STATS") != nullptr)
        std::fprintf (stderr, "[2d] paints/s %d | paint %.2f ms\n", paintsPerSec, paintMsAvg);
    if (scene3d != nullptr && use3d)
    {
        const auto st = scene3d->stats();
        s << "\n3D      " << st.shown << " fps  " << juce::String (st.renderMs + st.copyMs, 1) << " ms";
        if (std::getenv ("THREEBODY_STATS") != nullptr)
            std::fprintf (stderr, "[3d] paints/s %d submitted %d shown %d skipped %d waited %d | render %.2f copy %.2f ms | paint %.2f ms\n",
                          paintsPerSec, st.submitted, st.shown, st.skipped, st.waited, st.renderMs, st.copyMs, paintMsAvg);
    }
    else if (failed3d)
        s << "\n3D      failed, 2D";
#endif

#if THREEBODY_FILAMENT
    auto area = getLocalBounds().removeFromBottom (122).removeFromRight (190).reduced (10);
#else
    auto area = processor.cameraControls() ? getLocalBounds().removeFromBottom (106).removeFromRight (170).reduced (10)
                                           : getLocalBounds().removeFromBottom (90).removeFromRight (170).reduced (10);
#endif
    g.setColour (theme::dim);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
    g.drawMultiLineText (s, area.getX(), area.getY() + 12, area.getWidth());
}

// ── мышь ─────────────────────────────────────────────────────────────────────

void SceneView::mouseDown (const juce::MouseEvent& e)
{
    lastMouse = e.position;
    downMouse = e.position;
}

void SceneView::mouseDrag (const juce::MouseEvent& e)
{
    const auto d = e.position - lastMouse;
    lastMouse = e.position;
    if (topView) return;
    alpha -= d.x * 0.008f;
    beta = juce::jlimit (kBetaMin, juce::MathConstants<float>::pi - kBetaMin, beta - d.y * 0.008f);
}

void SceneView::mouseUp (const juce::MouseEvent& e)
{
    saveCamera();
    if (! processor.cameraControls() || e.position.getDistanceFrom (downMouse) > 4.0f) return;

    // клик (без перетаскивания) по телу — камера следит за ним
    const auto& base = processor.getBaseSystem();
    int best = -1;
    float bestD = 1e9f;
    for (int i = 0; i < juce::jmin (snap.count, base.count); ++i)
    {
        const auto p = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
        if (! p.visible) continue;
        const float d = std::hypot (p.x - e.position.x, p.y - e.position.y);
        if (d < juce::jmax (1.5f, bodyRadius (i) * p.scale) + 8.0f && d < bestD) { best = i; bestD = d; }
    }
    if (best >= 0)
        processor.getViewState().setProperty ("selected", best, nullptr); // выделить; камера — как выбрано в Camera
}

void SceneView::mouseDoubleClick (const juce::MouseEvent&)
{
    alpha = juce::MathConstants<float>::pi * 0.35f;
    beta = juce::MathConstants<float>::pi * 0.38f;
    radius = 70.0f;
    saveCamera();
}

void SceneView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    radius = juce::jlimit (8.0f, 400.0f, radius * (1.0f - w.deltaY * 0.25f));
    saveCamera();
}
