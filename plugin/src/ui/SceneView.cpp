#if ! defined (_WIN32)
 #include <sys/resource.h>
#endif
#include "SceneView.h"
#include "Theme.h"
#include "Raster.h"
#include "core/Music.h"
#if THREEBODY_FILAMENT
 #include "ui3d/Celestial.h"
 #include "core/Scenarios.h"
#endif

namespace {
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
    std::fill (std::begin (visAsset), std::end (visAsset), -1);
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
    use3d = std::getenv ("THREEBODY_FORCE2D") == nullptr;
#endif
    const int len = v.getProperty ("trailLength", 260);
    alpha = (float) (double) v.getProperty ("camAlpha", (double) alpha);
    beta = (float) (double) v.getProperty ("camBeta", (double) beta);
    radius = (float) (double) v.getProperty ("camRadius", (double) radius);
    if (processor.cameraControls())
    {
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
#if THREEBODY_FILAMENT
    if (processor.cameraControls()) liveTick();
#endif

    if (snap.generation != lastGeneration)
    {
        lastGeneration = snap.generation;
        for (auto& t : lastTargetA) t = 0; // новая система — ручки на месте, призрак не нужен
        for (auto& t : orbitShowUntil) t = 0;
        clearTrails();
#if THREEBODY_FILAMENT
        pathPeriod.fill (0.0);
#endif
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

    updateCamTarget();

    // всё, кроме прямоугольника под непрозрачной панелью. 3Body MIDI — одной областью: на Linux JUCE
    // ждёт, пока X выведет каждый прямоугольник, и четыре отдельных вывода съедали каждый второй кадр.
    const auto all = getLocalBounds();
    if (panelBounds.isEmpty() || processor.cameraControls())
    {
        // не чаще fpsCap: на экране 120 Гц это вдвое меньше работы (кадр сцены — самое дорогое в окне)
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (frameInterval() <= 0 || nowMs - lastTickRepaint >= frameInterval() - 2.0) { lastTickRepaint = nowMs; repaint(); }
    }
    else
    {
        repaint (all.withLeft (panelBounds.getRight()));
        repaint (all.withRight (panelBounds.getRight()).withBottom (panelBounds.getY()));
        repaint (all.withRight (panelBounds.getRight()).withTop (panelBounds.getBottom()));
        repaint (all.withRight (panelBounds.getX()));
    }
}

// Камера смотрит точно на свою цель (тело, центр масс, центр сцены) — по тем же положениям тел, что рисуются в кадре.
// Плавно (~0.2 с, по часам, а не по числу вызовов) — только переход при смене цели: к цели добавляется затухающий
// сдвиг. Раньше камера догоняла тело с запаздыванием, которое зависело от частоты вызовов: когда она менялась
// (например, от движения мыши над окном), весь кадр дёргался.
void SceneView::updateCamTarget()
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
    const int key = f >= 0 ? f : follow;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (camKey != key || camAtMs <= 0)
    {
        camOffset = camAtMs > 0 ? V3 { camTarget.x - want.x, camTarget.y - want.y, camTarget.z - want.z } : V3 {};
        camKey = key;
    }
    const float decay = camAtMs > 0 ? (float) std::exp (-juce::jlimit (0.0, 1.0, (now - camAtMs) / 1000.0) / 0.2) : 1.0f;
    camAtMs = now;
    camOffset = { camOffset.x * decay, camOffset.y * decay, camOffset.z * decay };
    camTarget = { want.x + camOffset.x, want.y + camOffset.y, want.z + camOffset.z };
}

double SceneView::frameInterval() const
{
#if THREEBODY_FILAMENT
    const float cap = celestial::Visuals::get().tweaks.fpsCap;
    return processor.cameraControls() && cap >= 5.0f ? 1000.0 / (double) cap : 0.0;
#else
    return 0.0;
#endif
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
    const float a = topView ? -juce::MathConstants<float>::halfPi : alpha + swayOffset;
    camPos = { radius * std::cos (a) * std::sin (b), radius * std::cos (b), radius * std::sin (a) * std::sin (b) };

    // левосторонняя система, как в Babylon: right = up × fwd
    const float len = std::sqrt (camPos.x * camPos.x + camPos.y * camPos.y + camPos.z * camPos.z);
    fwd = { -camPos.x / len, -camPos.y / len, -camPos.z / len };
    V3 worldUp { 0, 1, 0 };
    right = { worldUp.y * fwd.z - worldUp.z * fwd.y, worldUp.z * fwd.x - worldUp.x * fwd.z, worldUp.x * fwd.y - worldUp.y * fwd.x };
    const float rl = std::sqrt (right.x * right.x + right.y * right.y + right.z * right.z);
    right = { right.x / rl, right.y / rl, right.z / rl };
    up = { fwd.y * right.z - fwd.z * right.y, fwd.z * right.x - fwd.x * right.z, fwd.x * right.y - fwd.y * right.x };

    focal = (float) getHeight() * 0.5f / std::tan (fov * 0.5f) * pxScale;
    // центр кадра — посередине свободной от панели области (+ сдвиг композиции сцены)
    cx = ((float) leftInset + (float) (getWidth() - leftInset) * 0.5f + panX * (float) getHeight()) * pxScale;
    cy = ((float) (getHeight() - bottomInset) * 0.5f + panY * (float) getHeight()) * pxScale;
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
    if (processor.cameraControls()) { interpolateSnapshot(); updateCamTarget(); }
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
#if THREEBODY_FILAMENT
    if (processor.cameraControls())
    {
        // потолок по числу пикселей: кадр сцены читается с видеокарты и собирается на процессоре, на Retina и во
        // весь экран это миллионы пикселей на кадр; подписи и весь интерфейс рисуются поверх в полную чёткость
        const float mp = celestial::Visuals::get().tweaks.renderMP;
        if (mp > 0.05f)
            pxScale = juce::jmax (1.0f, juce::jmin (pxScale, std::sqrt (mp * 1.0e6f / (float) juce::jmax (1, getWidth() * getHeight()))));
        // перерисовать просят чаще, чем нужен новый кадр (мигнул значок в интерфейсе) — показать готовый
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (frameReady && frame.isValid() && frameInterval() > 0 && nowMs - lastFrameAt < frameInterval() - 2.0 && liveSnapIn <= 0
            && frame.getWidth() == juce::jmax (1, juce::roundToInt ((float) getWidth() * pxScale)))
        {
            g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
            g.drawImageTransformed (frame, juce::AffineTransform::scale (1.0f / pxScale));
            pxScale = 1.0f;
            updateCamera();
            drawLabels (g);
            drawReadout (g);
            ++reusedCounter;
            return;
        }
        lastFrameAt = nowMs;
    }
#endif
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
        // старая отрисовка орбит (эллипс выделенного тела и пунктир цели ручек Shape / Size) в 3D отключена —
        // там теперь траектории (drawPaths); в 2D осталась
        // drawOrbits (cv);
        if (! in3d) drawOrbits (cv);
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
        else
        {
            if (showTrails) drawPaths (fg);
            drawJets (fg);
            drawTails (fg);
            drawLensFlare (fg);
            drawSelection (fg);
        }
#endif
        lap (3);
    }
    // 3) bloom: уменьшенная копия ярких элементов, блюр, аддитивно поверх кадра (в 3D — свой bloom у Filament)
    if (! in3d) drawBloom();
    lap (4);

    frameReady = in3d;
    if (frame.getWidth() == getWidth()) // масштаб 1 — без пересчёта
        g.drawImageAt (frame, 0, 0);
    else
    {
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImageTransformed (frame, juce::AffineTransform::scale (1.0f / pxScale));
    }
    pxScale = 1.0f; // подписи, мышь — в логических координатах
    updateCamera();
    drawLabels (g);
    drawReadout (g);
    lap (5);
#if THREEBODY_FILAMENT
    if (liveSnapIn > 0 && in3d && --liveSnapIn == 0)
    {
        saveLiveFrame();
        writeLiveStatus();
    }
#endif

    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        paintAccum += now - paintStart;
        ++paintCounter;
        if (now - paintWindowStart >= 1000.0)
        {
            paintsPerSec = paintCounter;
            reusedPerSec = reusedCounter; reusedCounter = 0;
#if ! JUCE_WINDOWS
            {
                // сколько ядер процессора занимает всё приложение (все потоки) — для замера производительности
                struct rusage ru {};
                getrusage (RUSAGE_SELF, &ru);
                const double cpuS = (double) ru.ru_utime.tv_sec + (double) ru.ru_stime.tv_sec + 1e-6 * (double) (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec);
                if (procCpuAt > 0) procCores = (cpuS - procCpuLast) / juce::jmax (0.001, (now - procCpuAt) / 1000.0);
                procCpuLast = cpuS; procCpuAt = now;
            }
#endif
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
    // Роль — из сценария, а не текущая: переключение carrier/extractor в интерфейсе не меняет ни вид, ни размер тела.
    auto isStar = [&] (int i) { return base[i].star && processor.scenarioRole (i) == tb::Role::Carrier; };
    auto isGiant = [&] (int i) { return ! isStar (i) && processor.scenarioRole (i) == tb::Role::Carrier; };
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
    std::fill (std::begin (visJet), std::end (visJet), 0.0f);
    std::fill (std::begin (visTail), std::end (visTail), 0.0f);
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
        f.skyYaw = sv != nullptr ? sv->skyYaw.or_ (vis.tweaks.skyYaw) : vis.tweaks.skyYaw;
        if (vis.tweaks.skySpin != 0.0f)
            f.skyYaw += (float) std::fmod (juce::Time::getMillisecondCounterHiRes() / 1000.0 * (double) vis.tweaks.skySpin, 360.0);
        f.skyPitch = sv != nullptr ? sv->skyPitch.or_ (vis.tweaks.skyPitch) : vis.tweaks.skyPitch;
        f.skyBrightness = sv != nullptr ? sv->skyBrightness.or_ (vis.tweaks.skyBrightness) : vis.tweaks.skyBrightness;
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
            // тело выглядит звездой (ассет-звезда) — оно и светит: планеты освещены от него, с настоящим терминатором
            if (a >= 0 && lib.assets[(size_t) a].cat == celestial::Cat::Star && b.kind != Scene3D::Kind::Star)
            {
                b.kind = Scene3D::Kind::Star;
                stars = true;
            }
            b.spin = bv.spin;
            b.selfIllum = juce::jmax (0.0f, bv.glow + vis.tweaks.planetGlow);
            b.atmo = juce::jlimit (0.0f, 3.0f, bv.atmo);
            visJet[i] = bv.jet;
            visTail[i] = bv.tail;
            visHue[i] = bv.tint;
            b.drift = bv.drift > 0.5f;
            b.rockAngle = (float) std::fmod (juce::Time::getMillisecondCounterHiRes() / 1000.0 * 1.1, juce::MathConstants<double>::twoPi);
            const bool ship = a >= 0 && lib.assets[(size_t) a].cat == celestial::Cat::Ship && ! lib.assets[(size_t) a].rock;
            b.radius *= juce::jmax (0.05f, bv.size) * (ship ? vis.tweaks.shipSize : 1.0f)
                      * juce::jmax (0.05f, vis.tweaks.bodyScale) * juce::jmax (0.05f, sv != nullptr ? sv->scale : 1.0f);
            for (int k = 0; k < 3; ++k) b.dir[k] = heading[(size_t) i][(size_t) k];
        }
    }
    // не меньше ~10 px — после размера из dev-панели (иначе при отдалении камеры тело росло бы от его множителя)
    for (int i = 0; i < n; ++i)
        if (bodies[i].kind != Scene3D::Kind::Star) bodies[i].radius = juce::jmax (bodies[i].radius, minPx[i]);
    // корабль — не шар: для закрытия траекторий и бликов его «диск» — треть габарита
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        bool ship = false, rock = false, pair = false;
        visHole[i] = false;
        if (const auto& lb = celestial::Library::get(); i < n && lb.ok() && bodies[i].asset >= 0 && bodies[i].asset < (int) lb.assets.size())
        {
            ship = lb.assets[(size_t) bodies[i].asset].cat == celestial::Cat::Ship;
            rock = lb.assets[(size_t) bodies[i].asset].rock;
            visHole[i] = lb.assets[(size_t) bodies[i].asset].hole;
            pair = rock && lb.assets[(size_t) bodies[i].asset].rocks >= 2;
        }
        visRock[i] = rock;
        visRockPair[i] = pair && i < n ? bodies[i].radius : 0.0f;
        visRockAngle[i] = i < n ? bodies[i].rockAngle : 0.0f;
        // чёрная дыра: «телом» считается тень с внутренним краем диска (радиус тела — это половина всего диска),
        // иначе траектории и хвосты обрывались далеко от неё
        visRadius[i] = i < n ? bodies[i].radius * (visHole[i] ? 0.45f : pair ? 1.0f : rock ? 0.8f : ship ? 0.35f : 1.0f) : 0.0f;
    }
    for (int i = 0; i < tb::kMaxBodies; ++i) visAsset[i] = i < n ? bodies[i].asset : -1;
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        visTint[i] = juce::Colours::white;
        if (i >= n) { visJet[i] = 0.0f; continue; }
        if (const auto& lb = celestial::Library::get(); lb.ok() && bodies[i].asset >= 0 && bodies[i].asset < (int) lb.assets.size())
        {
            const auto& gc = lb.assets[(size_t) bodies[i].asset].glowColour;
            visTint[i] = juce::Colour::fromFloatRGBA (gc[0], gc[1], gc[2], 1.0f);
        }
        if (visHue[i] >= 0.0f) visTint[i] = juce::Colour::fromHSV (std::fmod (visHue[i], 360.0f) / 360.0f, 0.72f, 1.0f, 1.0f);
    }
    for (int i = 0; i < tb::kMaxBodies; ++i) visStar[i] = i < n && bodies[i].kind == Scene3D::Kind::Star;
    f.bodies = bodies;
    f.bodyCount = n;
    f.distantSun = ! stars;
    // далёкое солнце — как студийный свет: привязано к камере, сверху-слева со стороны зрителя. Планеты
    // всегда освещены с видимой стороны, а диск солнца никогда не встаёт за системой в центре кадра.
    {
        const auto& st = celestial::Visuals::get().tweaks;
        const float sf = -st.sunFront, ss = st.sunSide, su = st.sunUp;
        const V3 toSun { sf * fwd.x + ss * right.x + su * up.x,
                         sf * fwd.y + ss * right.y + su * up.y,
                         sf * fwd.z + ss * right.z + su * up.z };
        const float l = std::sqrt (toSun.x * toSun.x + toSun.y * toSun.y + toSun.z * toSun.z);
        f.sunDir[0] = -toSun.x / l; f.sunDir[1] = -toSun.y / l; f.sunDir[2] = -toSun.z / l;
        if (l < 1e-4f) { f.sunDir[0] = fwd.x; f.sunDir[1] = fwd.y; f.sunDir[2] = fwd.z; }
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
        const auto& rt = celestial::Visuals::get().tweaks;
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
                const float fade = 1.0f - juce::jlimit (0.0f, 1.0f, rt.ringFade) * fr;
                ring.shellK = (star ? 0.85f : 1.0f) * fade;
                ring.ringK = (star ? 0.60f : 0.75f) * fade;
                ring.shellK *= rt.shellLine;
                if (j < count - 1) ring.ringK *= rt.ringInner; // внутренние плоские кольца; последнее — край поля
                ring.width = rt.ringNear + (rt.ringFar - rt.ringNear) * fr;
                ring.spin = rt.ringSpin * ((j % 2) != 0 ? -1.0f : 1.0f) * (1.0f - 0.5f * fr);
                if (rt.ringPulse != 0.0f) // лёгкая волна яркости, бегущая от тела наружу
                {
                    const float wave = (float) std::sin (juce::MathConstants<double>::twoPi * (double) rt.ringPulseRate * f.time - 0.9 * j);
                    const float k = 1.0f + rt.ringPulse * wave;
                    ring.shellK *= k;
                    ring.ringK *= k;
                }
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
            if (visHue[i] >= 0.0f) // свой цвет тела — и у его колец
            {
                const auto tc = juce::Colour::fromHSV (std::fmod (visHue[i], 360.0f) / 360.0f, 0.72f, 1.0f, 1.0f);
                col = { tc.getFloatRed(), tc.getFloatGreen(), tc.getFloatBlue() };
            }
            const bool star = isStar (i);
            // стиль: цвет колец — к одному холодному тону
            const float mono = juce::jlimit (0.0f, 1.0f, rt.mono);
            const std::array<float, 3> cold { 0.62f, 0.76f, 1.0f };
            for (int k = 0; k < 3; ++k) col[(size_t) k] += (cold[(size_t) k] - col[(size_t) k]) * mono;
            const std::array<float, 3> neutral { 0.84f, 0.86f, 0.94f };
            const float tone = juce::jlimit (0.0f, 1.0f, rt.ringTone);
            for (int k = 0; k < 3; ++k) col[(size_t) k] += (neutral[(size_t) k] - col[(size_t) k]) * tone;
            lay ({ b.x, b.y, b.z }, radii, sat (col, star ? 1.6f : 1.4f), star, 0.13f + (float) i * 0.71f);
            if (rt.ringBand > 0.001f) // поле — диск: полосы между кольцами залиты, каждая своей плотности
            {
                float from = juce::jmax (b.fieldInner, 0.0f);
                for (int j = 0; j < (int) radii.size(); ++j)
                {
                    const float fr = (float) j / (float) juce::jmax ((int) radii.size() - 1, 1);
                    const float dens[] { 0.55f, 1.0f, 0.4f, 0.8f, 0.3f, 0.65f, 0.45f, 0.9f };
                    Scene3D::Ring band;
                    band.centre[0] = b.x; band.centre[1] = b.y; band.centre[2] = b.z;
                    band.inner = from;
                    band.radius = radii[(size_t) j];
                    for (int k = 0; k < 3; ++k) band.tint[k] = col[(size_t) k];
                    band.shellK = 0.0f;
                    band.ringK = 0.10f * rt.ringBand * dens[j % 8] * (1.0f - 0.55f * fr);
                    band.seed = 0.17f * (float) j;
                    band.spin = 0.03f * ((j % 2) != 0 ? -1.0f : 1.0f);
                    rings.push_back (band);
                    from = radii[(size_t) j];
                }
            }
            if (rt.haze > 0.001f) // дымка: диск пыли в плоскости орбит — связывает тела и кольца в одно пространство
            {
                Scene3D::Ring disc;
                // диск — чуть ниже плоскости орбит, под телами: иначе он проходил сквозь планеты и вуалировал их
                // нижнюю половину (тело выглядело разрезанным по экватору)
                float below = 0.0f;
                for (int q = 0; q < n; ++q) below = juce::jmax (below, visRadius[q]);
                disc.centre[0] = b.x; disc.centre[1] = b.y - 1.15f * below; disc.centre[2] = b.z;
                disc.radius = b.fieldRadius * 1.25f;
                for (int k = 0; k < 3; ++k) disc.tint[k] = col[(size_t) k];
                disc.shellK = 0.0f;
                disc.ringK = 0.22f * rt.haze;
                disc.seed = 0.31f + (float) i * 0.53f;
                disc.spin = 0.04f;
                disc.disc = true;
                rings.push_back (disc);
            }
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

// ── живой режим ──────────────────────────────────────────────────────────────

void SceneView::liveTick()
{
    auto& vis = celestial::Visuals::get();
    vis.setActiveScene (processor.sceneKey()); // ручки вида этой сцены — поверх общих
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const float dt = liveLastMs > 0 ? (float) juce::jlimit (0.0, 0.1, (nowMs - liveLastMs) / 1000.0) : 0.0f;
    liveLastMs = nowMs;

    const int key = processor.sceneKey();
    const bool slow = (liveTicks++ % 8) == 0; // файл и опоры — ~8 раз в секунду, остальное — каждый кадр
    if (slow) vis.pollLive();
    // открыть систему по запросу из файла ("goto" поменяли) — для обхода всех систем подряд
    if (slow && vis.gotoScene != liveGoto)
    {
        const bool act = liveInit && vis.gotoScene >= 0;
        liveGoto = vis.gotoScene;
        if (act && onLiveGoto) { onLiveGoto (liveGoto); return; }
    }
    const auto* sv = vis.find (key);

    // опоры сцены (поле, орбиты, Space) изменились в файле — пересобрать систему, как ручки опор dev-панели
    if (slow)
    {
        juce::String base;
        if (sv != nullptr)
        {
            base << sv->space;
            for (const auto& b : sv->bodies) base << "|" << b.field << "," << b.orbitSize << "," << b.orbitShape;
        }
        if (liveInit && key == liveScene && vis.generation() != liveGen && base != liveBase) processor.sceneBaseChanged();
        liveBase = base;
        if (vis.generation() != liveGen || vis.liveError != liveErr || snap.count != liveCount) liveStatusDue = true;
        liveGen = vis.generation();
        liveErr = vis.liveError;
        liveCount = snap.count;
    }

    // камера сцены: вошли в сцену или её камеру поправили в файле — встать, как записано
    const celestial::SceneCam cam = sv != nullptr ? sv->cam : celestial::SceneCam {};
    if (! liveInit || key != liveScene || cam != liveCam)
    {
        if (cam.alpha.set) alpha = cam.alpha.v;
        if (cam.beta.set) beta = juce::jlimit (kBetaMin, juce::MathConstants<float>::pi - kBetaMin, cam.beta.v);
        if (cam.radius.set) radius = juce::jlimit (2.0f, 2000.0f, cam.radius.v);
        if (cam.alpha.set || cam.beta.set || cam.radius.set) saveCamera();
        liveCam = cam;
        liveStatusDue = true;
    }
    fov = juce::jlimit (0.1f, 2.4f, cam.fov.or_ (vis.tweaks.fov));
    panX = juce::jlimit (-1.0f, 1.0f, cam.panX.or_ (vis.tweaks.panX));
    panY = juce::jlimit (-1.0f, 1.0f, cam.panY.or_ (vis.tweaks.panY));
    camSpin = cam.spin.or_ (vis.tweaks.camSpin);
    if (camSpin != 0.0f && ! topView && ! isMouseButtonDown()) alpha += camSpin * dt;
    camSway = cam.sway.or_ (0.0f);
    camSwayPeriod = juce::jmax (1.0f, cam.swayPeriod.or_ (20.0f));
    swayOffset = camSway != 0.0f ? camSway * (float) std::sin (juce::MathConstants<double>::twoPi * nowMs / 1000.0 / (double) camSwayPeriod) : 0.0f;
    // за чем смотрит камера: записано у сцены — так, иначе — центр сцены
    follow = cam.follow.set ? juce::roundToInt (cam.follow.v) : -2;

    // кадр по запросу: в файле поменяли "snap"
    if (! liveInit) liveSnap = vis.snap;
    else if (vis.snap != liveSnap) { liveSnap = vis.snap; liveSnapIn = 40; }

    // «родная» скорость времени системы: ставится, когда систему выбрали (или когда значение поменяли в файле);
    // при открытии окна не трогаем — там скорость из сохранённого состояния
    {
        const float want = sv != nullptr && sv->time.set ? sv->time.v : -1.0f;
        if (liveInit && want > 0.0f && (key != liveScene || want != liveTime)) processor.setTimeSpeed (want);
        liveTime = want;
    }
    liveScene = key;
    liveInit = true;
    if (slow && liveStatusDue) writeLiveStatus();
}

void SceneView::writeLiveStatus()
{
    liveStatusDue = false;
    const auto dir = celestial::Visuals::liveDir();
    if (dir == juce::File()) return;
    const auto& vis = celestial::Visuals::get();
    const auto& lib = celestial::Library::get();
    const auto& base = processor.getBaseSystem();
    const int key = processor.sceneKey();

    auto* o = new juce::DynamicObject();
    const juce::var root (o);
    o->setProperty ("scene", key >= 0 && key < tb::kNumScenarios ? juce::String (tb::scenarioLabel ((tb::Scenario) key)) : juce::String());
    o->setProperty ("sceneKey", key);
    o->setProperty ("snap", liveSnap);
    o->setProperty ("error", vis.liveError);
    o->setProperty ("written", juce::Time::getCurrentTime().toISO8601 (true));
    juce::Array<juce::var> bodies;
    for (int i = 0; i < juce::jmin (snap.count, base.count); ++i)
    {
        auto* b = new juce::DynamicObject();
        b->setProperty ("name", juce::String (base[i].name));
        b->setProperty ("role", base[i].star ? "star" : snap.bodies[i].role == tb::Role::Carrier ? "carrier" : "extractor");
        b->setProperty ("mass", (double) base[i].mass);
        b->setProperty ("radius", (double) base[i].radius);
        b->setProperty ("field", (double) snap.bodies[i].fieldRadius);
        b->setProperty ("orbitA", (double) snap.bodies[i].orbitA);
        b->setProperty ("orbitE", (double) snap.bodies[i].orbitE);
        juce::Array<juce::var> pos { (double) snap.bodies[i].x, (double) snap.bodies[i].y, (double) snap.bodies[i].z };
        b->setProperty ("pos", pos);
        bodies.add (juce::var (b));
    }
    o->setProperty ("bodies", bodies);
    auto* c = new juce::DynamicObject();
    c->setProperty ("alpha", (double) alpha);
    c->setProperty ("beta", (double) beta);
    c->setProperty ("radius", (double) radius);
    c->setProperty ("fov", (double) fov);
    c->setProperty ("panX", (double) panX);
    c->setProperty ("panY", (double) panY);
    c->setProperty ("spin", (double) camSpin);
    c->setProperty ("follow", follow);
    o->setProperty ("camera", juce::var (c));
    juce::Array<juce::var> size { getWidth(), getHeight() };
    o->setProperty ("window", size);
    o->setProperty ("panelRight", leftInset);
    o->setProperty ("panelBottom", bottomInset);
    o->setProperty ("fps", paintsPerSec);
    {
        auto* pf = new juce::DynamicObject();
        pf->setProperty ("framesPerSec", paintsPerSec);
        pf->setProperty ("reusedPerSec", reusedPerSec);
        pf->setProperty ("paintMs", paintMsAvg);
        pf->setProperty ("frameW", frame.getWidth()); pf->setProperty ("frameH", frame.getHeight());
        pf->setProperty ("audioCpu", snap.cpu);
        pf->setProperty ("processCores", procCores);
        if (scene3d != nullptr)
        {
            const auto st = scene3d->stats();
            pf->setProperty ("gpuFrames", st.shown); pf->setProperty ("renderMs", st.renderMs); pf->setProperty ("copyMs", st.copyMs);
        }
        o->setProperty ("perf", juce::var (pf));
    }
    if (liveExtra) o->setProperty ("sound", liveExtra());
    o->setProperty ("assets", lib.root().getFullPathName());
    dir.getChildFile ("status.json").replaceWithText (juce::JSON::toString (root, false), false, false, "\n");
}

void SceneView::saveLiveFrame()
{
    const auto dir = celestial::Visuals::liveDir();
    if (dir == juce::File() || ! frame.isValid() || getWidth() <= 0) return;
    // кадр сцены с подписями, не шире 1600 px
    const float ps = (float) frame.getWidth() / (float) getWidth();
    const float k = juce::jmin (ps, 1600.0f / (float) getWidth());
    juce::Image shot (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * k)),
                      juce::jmax (1, juce::roundToInt ((float) getHeight() * k)), false, juce::SoftwareImageType());
    {
        juce::Graphics sg (shot);
        sg.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        sg.drawImageTransformed (frame, juce::AffineTransform::scale (k / ps));
        sg.addTransform (juce::AffineTransform::scale (k));
        drawLabels (sg);
        drawReadout (sg);
    }
    const auto tmp = dir.getChildFile ("frame.tmp.jpg");
    tmp.deleteFile();
    {
        juce::FileOutputStream out (tmp);
        if (! out.openedOk()) return;
        juce::JPEGImageFormat jpeg;
        jpeg.setQuality (0.9f);
        if (! jpeg.writeImageToStream (shot, out)) return;
    }
    tmp.moveFileTo (dir.getChildFile ("frame.jpg"));

    // всё окно плагина (с панелью) — window.jpg: после этого кадра, не из paint
    juce::Component::SafePointer<juce::Component> top (getParentComponent());
    juce::MessageManager::callAsync ([top, dir]
    {
        if (top == nullptr) return;
        const auto img = top->createComponentSnapshot (top->getLocalBounds(), true, 1.0f);
        const auto t = dir.getChildFile ("window.tmp.jpg");
        t.deleteFile();
        {
            juce::FileOutputStream out (t);
            if (! out.openedOk()) return;
            juce::JPEGImageFormat jpeg;
            jpeg.setQuality (0.9f);
            if (! jpeg.writeImageToStream (img, out)) return;
        }
        t.moveFileTo (dir.getChildFile ("window.jpg"));
    });
}

// Траектории: пройденный путь каждого тела — точно по его положениям в мире. Тонкая линия, гаснущая к хвосту,
// и точки через равные промежутки времени (чаще — где тело летит медленнее). За телами линия не рисуется.
void SceneView::drawPaths (juce::Graphics& g)
{
    const auto& tw = celestial::Visuals::get().tweaks;
    const auto* sv = celestial::Visuals::get().find (processor.sceneKey());
    const float pathLen = sv != nullptr ? sv->pathLen.or_ (tw.pathLen) : tw.pathLen;
    const float pathFade = sv != nullptr ? sv->pathFade.or_ (tw.pathFade) : tw.pathFade;
    const bool worldFrame = sv != nullptr && sv->pathFrame.set && sv->pathFrame.v < 0.5f;
    const double span = processor.trailSimTime() * trailScale * (double) pathLen;
    if (span <= 0 || tw.pathAlpha <= 0.001f) return;
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count, (int) trails.size());
    const V3 eye { camTarget.x + camPos.x, camTarget.y + camPos.y, camTarget.z + camPos.z };

    auto hidden = [&] (V3 p)
    {
        const V3 d { p.x - eye.x, p.y - eye.y, p.z - eye.z };
        const float dd = d.x * d.x + d.y * d.y + d.z * d.z;
        for (int j = 0; j < n; ++j)
        {
            const float R = visRadius[j];
            if (R <= 0) continue;
            const V3 c { snap.bodies[j].x - eye.x, snap.bodies[j].y - eye.y, snap.bodies[j].z - eye.z };
            const V3 in { d.x - c.x, d.y - c.y, d.z - c.z };
            if (in.x * in.x + in.y * in.y + in.z * in.z < R * R) return true; // внутри тела
            if (dd < 1e-6f) continue;
            const float t = (c.x * d.x + c.y * d.y + c.z * d.z) / dd;
            if (t <= 0.0f || t >= 1.0f) continue;
            const V3 q { c.x - d.x * t, c.y - d.y * t, c.z - d.z * t };
            if (q.x * q.x + q.y * q.y + q.z * q.z < R * R) return true;       // за телом
        }
        return false;
    };

    // носители на экране: траектории других тел не заходят на их диск (ни перед ним, ни за ним)
    struct Disc { float x, y, r; int body; };
    std::vector<Disc> discs;
    if (tw.pathClear > 0.0f)
        for (int j = 0; j < n; ++j)
        {
            if (snap.bodies[j].role != tb::Role::Carrier || visRadius[j] <= 0) continue;
            const auto pr = project ({ snap.bodies[j].x, snap.bodies[j].y, snap.bodies[j].z });
            if (pr.visible) discs.push_back ({ pr.x, pr.y, visRadius[j] * pr.scale * tw.pathClear, j });
        }
    // 0 — на диске носителя, 1 — далеко от него; между — плавно (линия у диска тает, а не обрывается)
    auto clearOf = [&] (float x, float y, int self)
    {
        float k = 1.0f;
        for (const auto& dc : discs)
        {
            if (dc.body == self) continue;
            const float dist = std::sqrt ((x - dc.x) * (x - dc.x) + (y - dc.y) * (y - dc.y));
            const float t = juce::jlimit (0.0f, 1.0f, (dist - dc.r) / (0.9f * dc.r));
            k = juce::jmin (k, t * t * (3.0f - 2.0f * t));
        }
        return k;
    };

    struct Pt { float x, y, age; double time; bool ok; float k; };
    std::vector<Pt> smoothPts;
    std::vector<Pt> pts;
    const double spanAll = span;
    const float lineW = juce::jmax (0.5f, tw.pathWidth * pxScale);
    constexpr int kBuckets = 28;
    const float fadeK = juce::jlimit (0.0f, 1.0f, pathFade);

    for (int i = 0; i < n; ++i)
    {
        const auto& buf = trails[(size_t) i];
        const auto& times = trailTimes[(size_t) i];
        const int cap = (int) buf.size(), head = trailHead[(size_t) i], size = trailSize[(size_t) i];
        if ((int) times.size() != cap || size < 2) continue;
        // длина линии — по времени, но не больше pathTurns витков своей орбиты: у быстрых ближних тел она иначе
        // обматывает звезду, а штрихи (они тоже по времени) растягиваются на полвитка. Период — по большой полуоси.
        double span = spanAll;
        if (tw.pathTurns > 0.0f && snap.bodies[i].orbitA > 0 && ! snap.bodies[i].orbitLoose)
        {
            double mSum = 0;
            for (int b = 0; b < n; ++b)
                if (b != i && ((snap.bodies[i].orbitAround >> b) & 1u) != 0) mSum += (double) snap.bodies[b].mass;
            if (mSum > 0)
            {
                // период держим постоянным: полуось «дышит» от соседних планет, а от длины зависит шаг штрихов —
                // при каждом её сдвиге весь пунктир ехал бы (дрожание). Берём заданную орбиту, пересчёт — только
                // когда она заметно изменилась.
                const double a = (double) (snap.bodies[i].targetA > 0 ? snap.bodies[i].targetA : snap.bodies[i].orbitA);
                const double period = juce::MathConstants<double>::twoPi * std::sqrt (a * a * a / mSum);
                double& kept = pathPeriod[(size_t) i];
                if (kept <= 0 || std::abs (period - kept) > 0.12 * kept) kept = period;
                span = juce::jmin (span, (double) tw.pathTurns * kept);
            }
        }
        const double dotEvery = span / (double) juce::jmax (4.0f, tw.pathDots);
        // от старых точек к новым; последняя — само тело сейчас
        pts.clear();
        int count = 0;
        while (count < size && snap.simTime - times[(size_t) ((head - 1 - count + 2 * cap) % cap)] <= span) ++count;
        // Траектория — относительно того, вокруг чего тело летит (центр его орбиты: носитель или пара тел): это сама
        // орбита — замкнутая линия вокруг центра, по которой тело идёт. В мире центр сам движется, и путь тела
        // получался бы растянутой петлёй, уходящей от носителя.
        std::uint32_t around = snap.bodies[i].orbitAround & ~(1u << i);
        if (around == 0 && snap.bodies[i].ringCarrier >= 0 && snap.bodies[i].ringCarrier != i) around = 1u << snap.bodies[i].ringCarrier;
        auto centre = [&] (int j, V3& out) // j — номер точки в буфере, −1 — сейчас
        {
            double mSum = 0, x = 0, y = 0, z = 0;
            for (int b = 0; b < n; ++b)
            {
                if (((around >> b) & 1u) == 0) continue;
                const V3 q = j >= 0 ? trails[(size_t) b][(size_t) j] : V3 { snap.bodies[b].x, snap.bodies[b].y, snap.bodies[b].z };
                const double mb = juce::jmax (1e-9, (double) snap.bodies[b].mass);
                mSum += mb; x += mb * q.x; y += mb * q.y; z += mb * q.z;
            }
            if (mSum <= 0) return false;
            out = { (float) (x / mSum), (float) (y / mSum), (float) (z / mSum) };
            return true;
        };
        V3 cNow;
        const bool relative = ! worldFrame && around != 0 && centre (-1, cNow);
        if (! worldFrame && ! relative) continue; // у тела нет центра орбиты (сам носитель): в этом режиме траектории нет
        if (! worldFrame && visStar[i]) continue;  // звезда пары «кружит» вокруг своего спутника — эта петля у диска только мешает
        for (int k = count - 1; k >= -1; --k)
        {
            V3 p;
            double tm;
            if (k >= 0)
            {
                const int j = (head - 1 - k + 2 * cap) % cap;
                p = buf[(size_t) j]; tm = times[(size_t) j];
                V3 c;
                if (relative && centre (j, c)) p = { p.x - c.x + cNow.x, p.y - c.y + cNow.y, p.z - c.z + cNow.z };
            }
            else { p = { snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z }; tm = snap.simTime; }
            const auto pr = project (p);
            const float age = (float) juce::jlimit (0.0, 1.0, 1.0 - (snap.simTime - tm) / span); // 0 — хвост, 1 — тело
            pts.push_back ({ pr.x, pr.y, age, tm, pr.visible && ! hidden (p), k >= 0 ? clearOf (pr.x, pr.y, i) : 1.0f });
        }
        if (pts.size() < 2) continue;
        // Сглаживание: точки следа пишутся с равным шагом по времени, и на быстром крутом повороте между соседними —
        // длинный прямой отрезок (линия ломалась «полигонами»). Длинные отрезки дробим кривой через соседние точки
        // (Катмулл — Ром на экране): поворот получается дугой.
        if (pts.size() >= 3)
        {
            smoothPts.clear();
            const int np = (int) pts.size();
            for (int k = 0; k + 1 < np; ++k)
            {
                const Pt& p1 = pts[(size_t) k]; const Pt& p2 = pts[(size_t) (k + 1)];
                smoothPts.push_back (p1);
                if (! (p1.ok && p2.ok)) continue;
                const float len = std::hypot (p2.x - p1.x, p2.y - p1.y);
                if (len < 5.0f || len > 600.0f) continue;
                const Pt& p0 = k > 0 && pts[(size_t) (k - 1)].ok ? pts[(size_t) (k - 1)] : p1;
                const Pt& p3 = k + 2 < np && pts[(size_t) (k + 2)].ok ? pts[(size_t) (k + 2)] : p2;
                const int sub = juce::jlimit (1, 10, (int) (len / 4.0f));
                for (int q = 1; q <= sub; ++q)
                {
                    const float t = (float) q / (float) (sub + 1), t2 = t * t, t3 = t2 * t;
                    auto cr = [&] (float a, float b, float c, float d)
                    { return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t2 + (3.0f * b - a - 3.0f * c + d) * t3); };
                    Pt m = p1;
                    m.x = cr (p0.x, p1.x, p2.x, p3.x); m.y = cr (p0.y, p1.y, p2.y, p3.y);
                    m.age = p1.age + (p2.age - p1.age) * t; m.time = p1.time + (p2.time - p1.time) * (double) t;
                    m.k = p1.k + (p2.k - p1.k) * t;
                    smoothPts.push_back (m);
                }
            }
            smoothPts.push_back (pts.back());
            pts.swap (smoothPts);
        }
        // у диска носителя линия тает; что старше места, где она растаяла, — не рисуется (без оторванных кусков)
        {
            float k = 1.0f;
            for (int q = (int) pts.size() - 1; q >= 0; --q)
            {
                k = juce::jmin (k, pts[(size_t) q].k);
                pts[(size_t) q].k = k;
                if (k <= 0.001f) pts[(size_t) q].ok = false;
            }
        }

        const bool carrier = snap.bodies[i].role == tb::Role::Carrier;
        const auto col = bodyColour (base[i]).interpolatedWith (juce::Colours::white, 0.45f)
                             .interpolatedWith (juce::Colour (0xffd6e4ff), juce::jlimit (0.0f, 1.0f, tw.mono))
                             .interpolatedWith (juce::Colours::white, juce::jlimit (0.0f, 1.0f, tw.pathTone));
        const auto headCol = juce::Colour (0xff7fe9ff); // «голова» линии у тела — светящийся циан
        const float alphaK = tw.pathAlpha * (carrier && ! worldFrame ? 0.6f : 1.0f); // в мире все тела идут по одной кривой — носитель не тусклее

        // линия — группами по возрасту (своя прозрачность у каждой)
        const int m = (int) pts.size();
        for (int bucket = 0; bucket < kBuckets; ++bucket)
        {
            const int from = bucket * (m - 1) / kBuckets, to = (bucket + 1) * (m - 1) / kBuckets;
            if (to <= from) continue;
            juce::Path path;
            bool drawing = false;
            for (int k = from; k <= to; ++k)
            {
                const auto& p = pts[(size_t) k];
                const double ph = p.time / dotEvery;
                if (! p.ok || (tw.pathDash > 0.0f && ph - std::floor (ph) < (double) tw.pathDash)) { drawing = false; continue; }
                if (! drawing) { path.startNewSubPath (p.x, p.y); drawing = true; }
                else path.lineTo (p.x, p.y);
            }
            const float age = ((float) bucket + 0.5f) / (float) kBuckets;
            const float clearK = pts[(size_t) ((from + to) / 2)].k;
            const float head = tw.pathHead > 0.0f ? tw.pathHead * juce::jlimit (0.0f, 1.0f, (age - 0.82f) / 0.18f) : 0.0f;
            g.setColour (col.interpolatedWith (headCol, head)
                            .withAlpha (juce::jlimit (0.0f, 1.0f, clearK * alphaK * (0.55f + 0.45f * head) * (1.0f - fadeK * (1.0f - std::pow (age, 1.3f))))));
            g.strokePath (path, juce::PathStrokeType (lineW * (1.0f + 1.2f * head), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        // точки — через равные промежутки времени симуляции (стоят на месте в пространстве); каждая пятая — крупнее
        // там, где тело летит медленно, отметки сбиваются в кучу — не ближе нескольких пикселей друг к другу
        float lastDotX = -1e9f, lastDotY = -1e9f, lastChevX = -1e9f, lastChevY = -1e9f;
        const float dotGap = 5.0f * pxScale, chevGap = 34.0f * pxScale;
        for (int k = 1; k < m; ++k)
        {
            const auto& p = pts[(size_t) k];
            const auto tick = (juce::int64) std::floor (p.time / dotEvery);
            if (! p.ok || tick == (juce::int64) std::floor (pts[(size_t) k - 1].time / dotEvery)) continue;
            if (std::hypot (p.x - lastDotX, p.y - lastDotY) < dotGap) continue;
            lastDotX = p.x; lastDotY = p.y;
            const bool major = tick % 5 == 0 && std::hypot (p.x - lastChevX, p.y - lastChevY) >= chevGap;
            if (major) { lastChevX = p.x; lastChevY = p.y; }
            if (major && tw.pathChevron > 0.5f)
            {
                // стрелки направления: две «галочки» остриём по ходу тела
                const auto& q = pts[(size_t) k - 1];
                float dx = p.x - q.x, dy = p.y - q.y;
                const float len = std::sqrt (dx * dx + dy * dy);
                if (len > 1e-3f)
                {
                    dx /= len; dy /= len;
                    const float sz = 3.2f * tw.pathDotSize * pxScale * 0.5f;
                    g.setColour (col.interpolatedWith (juce::Colours::white, 0.5f)
                                    .withAlpha (juce::jlimit (0.0f, 1.0f, p.k * alphaK * (1.0f - fadeK * (1.0f - std::pow (p.age, 0.8f))))));
                    for (int c = 0; c < 2; ++c)
                    {
                        const float tx = p.x - dx * sz * 1.1f * (float) c, ty = p.y - dy * sz * 1.1f * (float) c;
                        juce::Path chev;
                        chev.startNewSubPath (tx - dx * sz - dy * sz * 0.8f, ty - dy * sz + dx * sz * 0.8f);
                        chev.lineTo (tx, ty);
                        chev.lineTo (tx - dx * sz + dy * sz * 0.8f, ty - dy * sz - dx * sz * 0.8f);
                        g.strokePath (chev, juce::PathStrokeType (juce::jmax (1.0f, lineW), juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
                    }
                }
                continue;
            }
            const float r = tw.pathDotSize * pxScale * 0.5f * (major ? 1.7f : 1.0f) * (0.6f + 0.4f * p.age);
            g.setColour (col.interpolatedWith (juce::Colours::white, major ? 0.5f : 0.2f)
                            .withAlpha (juce::jlimit (0.0f, 1.0f, p.k * alphaK * (major ? 1.0f : 0.8f) * (1.0f - fadeK * (1.0f - std::pow (p.age, 0.8f))))));
            g.fillEllipse (p.x - r, p.y - r, 2.0f * r, 2.0f * r);
        }
    }
}

// Мягкое пятно, вытянутое вдоль направления: круг радиуса along (экранные пиксели), сжатый поперёк и повёрнутый.
static void softBlob (juce::Graphics& g, juce::Point<float> at, juce::Point<float> dir, float along, float across, juce::Colour inner, float alpha)
{
    if (alpha <= 0.003f || along <= 0.5f || across <= 0.5f) return;
    const juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::scale (1.0f, across / along, at.x, at.y).rotated (std::atan2 (dir.y, dir.x), at.x, at.y));
    juce::ColourGradient gr (inner.withAlpha (juce::jmin (1.0f, alpha)), at.x, at.y, inner.withAlpha (0.0f), at.x + along, at.y, true);
    gr.addColour (0.35, inner.withAlpha (alpha * 0.45f));
    gr.addColour (0.70, inner.withAlpha (alpha * 0.10f));
    g.setGradientFill (gr);
    g.fillEllipse (at.x - along, at.y - along, along * 2.0f, along * 2.0f);
}

// Хвост кометы: светящийся газ тянется за ядром по пройденному пути (как шлейф), расширяется и тает; чем ближе к
// звезде, тем он длиннее и ярче. У ядра по спирали кружат два-три мелких обломка. Только мягкие пятна, без рёбер.
void SceneView::drawTails (juce::Graphics& g)
{
    const double t = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    for (int i = 0; i < snap.count && i < (int) trails.size(); ++i)
    {
        if (visTail[i] <= 0.01f || visRadius[i] <= 0.0f) continue;
        const V3 c { snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z };
        // ближайшая звезда: рядом с ней хвост длиннее и ярче; путь считается относительно неё
        int star = -1;
        float dist = 1e30f;
        for (int j = 0; j < snap.count; ++j)
        {
            if (j == i || ! visStar[j]) continue;
            const float l = std::sqrt ((c.x - snap.bodies[j].x) * (c.x - snap.bodies[j].x) + (c.y - snap.bodies[j].y) * (c.y - snap.bodies[j].y)
                                       + (c.z - snap.bodies[j].z) * (c.z - snap.bodies[j].z));
            if (l < dist) { dist = l; star = j; }
        }
        const auto pc = project (c);
        if (! pc.visible) continue;
        const float R = visRadius[i] * pc.scale;
        // у звезды хвост лишь чуть ярче; длина почти не меняется (иначе на быстром облёте он раздувался и опоясывал звезду)
        const float nearK = star >= 0 ? juce::jlimit (0.6f, 1.25f, 22.0f / juce::jmax (1.0f, dist)) : 1.0f;
        const float want = visTail[i] * visRadius[i] * juce::jlimit (0.85f, 1.1f, nearK); // длина хвоста вдоль пути, в единицах сцены

        // пройденный путь: от ядра назад по буферу траектории, пока не наберётся длина хвоста
        struct Node { juce::Point<float> p; float u; };
        std::vector<Node> path;
        path.push_back ({ { pc.x, pc.y }, 0.0f });
        {
            const auto& buf = trails[(size_t) i];
            const int cap = (int) buf.size(), head = trailHead[(size_t) i], size = trailSize[(size_t) i];
            const bool rel = star >= 0 && star < (int) trails.size() && (int) trails[(size_t) star].size() == cap;
            V3 prev = c;
            float acc = 0.0f;
            V3 d0 {};      // направление первого куска пути: хвост обрывается, когда путь отвернул от него больше ~70°
            bool hasD0 = false;
            for (int k = 0; k < size && acc < want; ++k)
            {
                const int j = (head - 1 - k + 2 * cap) % cap;
                V3 q = buf[(size_t) j];
                if (rel) // звезда сама движется — путь кометы берём вокруг неё
                {
                    const V3 sp = trails[(size_t) star][(size_t) j];
                    q = { q.x - sp.x + snap.bodies[star].x, q.y - sp.y + snap.bodies[star].y, q.z - sp.z + snap.bodies[star].z };
                }
                const float seg = std::sqrt ((q.x - prev.x) * (q.x - prev.x) + (q.y - prev.y) * (q.y - prev.y) + (q.z - prev.z) * (q.z - prev.z));
                if (seg < 1e-4f) continue;
                {
                    const V3 dn { (q.x - prev.x) / seg, (q.y - prev.y) / seg, (q.z - prev.z) / seg };
                    if (! hasD0) { d0 = dn; hasD0 = true; }
                    else if (dn.x * d0.x + dn.y * d0.y + dn.z * d0.z < 0.34f) break;
                }
                if (acc + seg > want) // последний кусок — ровно до длины хвоста
                {
                    const float f = (want - acc) / seg;
                    q = { prev.x + (q.x - prev.x) * f, prev.y + (q.y - prev.y) * f, prev.z + (q.z - prev.z) * f };
                    acc = want;
                }
                else acc += seg;
                const auto pq = project (q);
                if (! pq.visible) break;
                path.push_back ({ { pq.x, pq.y }, acc / want });
                prev = q;
            }
            // длина хвоста меняется плавно: на остром повороте путь обрывается по углу сразу, и хвост «перещёлкивался»
            // с длинного на короткий — теперь он за секунду втягивается и так же отрастает
            {
                float& keptLen = tailLen[(size_t) i];
                if (keptLen <= 0.0f || keptLen > want * 1.5f) keptLen = acc;
                keptLen += (acc - keptLen) * 0.06f;
                const float lim = juce::jmin (acc, keptLen) / juce::jmax (1e-4f, want);
                while (path.size() > 2 && path[path.size() - 2].u > lim) path.pop_back();
                acc = juce::jmin (acc, juce::jmax (keptLen, 1e-3f));
            }
            if (acc > 1e-4f && acc < want) for (auto& nd : path) nd.u *= want / acc; // буфер короче хвоста — растянуть u до 1
        }
        // точка и направление на пути по доле u (0 — ядро, 1 — конец хвоста)
        auto at = [&path] (float u, juce::Point<float>& dir)
        {
            for (size_t k = 1; k < path.size(); ++k)
                if (u <= path[k].u || k + 1 == path.size())
                {
                    const auto& n0 = path[k - 1]; const auto& n1 = path[k];
                    const float f = juce::jlimit (0.0f, 1.0f, (u - n0.u) / juce::jmax (1e-5f, n1.u - n0.u));
                    const auto d = n1.p - n0.p;
                    const float l = d.getDistanceFromOrigin();
                    dir = l > 1e-3f ? d / l : juce::Point<float> (1.0f, 0.0f);
                    return n0.p + d * f;
                }
            dir = { 1.0f, 0.0f };
            return path.front().p;
        };

        const auto white = juce::Colours::white;
        const auto gas = visHue[i] >= 0.0f ? visTint[i].interpolatedWith (white, 0.2f) : visTint[i].interpolatedWith (juce::Colour (0xff9fe4ff), 0.7f);
        const float power = juce::jlimit (0.0f, 3.0f, celestial::Visuals::get().tweaks.jetK) * (0.6f + 0.4f * nearK);
        const float wide = 1.6f * juce::jlimit (0.2f, 4.0f, celestial::Visuals::get().tweaks.jetWidth); // ширина хвоста ×

        // глубина: тела ближе к камере закрывают хвост; диск самого ядра тоже исключён — газ светится вокруг него и
        // за ним, а не поверх
        g.saveState();
        {
            // каждый диск вырезается отдельно: в одном контуре «чёт-нечет» два наложившихся выреза (ядро кометы за
            // планетой) давали обратно видимое пятно — комету было видно сквозь тело перед ней
            const auto whole = frame.getBounds().toFloat().expanded (4.0f);
            auto cut = [&] (float cx, float cy, float r)
            {
                juce::Path keep;
                keep.setUsingNonZeroWinding (false);
                keep.addRectangle (whole);
                keep.addEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
                g.reduceClipRegion (keep);
            };
            if (visRockPair[i] > 0.0f) // пара камней: вырез под каждый (числа — как в Scene3D)
            {
                const float ca = std::cos (visRockAngle[i]), sa = std::sin (visRockAngle[i]), rw = visRockPair[i];
                const float orb[2] { 0.45f, -0.95f }, sc[2] { 0.62f, 0.42f };
                for (int k = 0; k < 2; ++k)
                {
                    const auto q = project ({ c.x + ca * orb[k] * rw, c.y + sa * 0.55f * orb[k] * rw, c.z + sa * 0.835f * orb[k] * rw });
                    if (! q.visible) continue;
                    cut (q.x, q.y, sc[k] * rw * q.scale * 0.84f);
                }
            }
            else cut (pc.x, pc.y, R * 0.94f);
            for (int j = 0; j < snap.count; ++j)
            {
                if (j == i || visRadius[j] <= 0.0f) continue;
                const auto q = project ({ snap.bodies[j].x, snap.bodies[j].y, snap.bodies[j].z });
                if (! q.visible || q.depth >= pc.depth) continue;
                // тело впереди закрывает и ореол кометы: вырез шире самого диска, если комета прямо за ним
                cut (q.x, q.y, visRadius[j] * q.scale);
            }
        }

        if (path.size() >= 2)
        {
            float screenLen = 0.0f;
            for (size_t k = 1; k < path.size(); ++k) screenLen += path[k].p.getDistanceFrom (path[k - 1].p);
            // тело хвоста: цепочка перекрывающихся пятен вдоль пути — у ядра узких и ярких, дальше широких и слабых
            // пятна не вытягиваем в «палки»: длина пятна — не больше ~2.5 ширины, а чтобы не было разрывов, пятен больше
            const int steps = juce::jlimit (26, 52, (int) (screenLen / juce::jmax (1.0f, R * 1.4f)));
            const float stride = screenLen / (float) steps;
            for (int k = steps; k >= 0; --k)
            {
                const float u = (float) k / (float) steps;
                juce::Point<float> dir;
                const auto p = at (u, dir);
                const float fade = (1.0f - u) * (1.0f - u);
                const float acrossA = R * (1.5f + 2.8f * u) * wide, acrossB = R * (0.6f + 0.5f * u) * wide;
                softBlob (g, p, dir, juce::jmin (juce::jmax (stride * 2.4f, R * 0.8f), acrossA * 2.5f), acrossA, gas, 0.16f * fade * power * 26.0f / (float) steps);
                if (u < 0.4f) softBlob (g, p, dir, juce::jmin (juce::jmax (stride * 2.0f, R * 0.6f), acrossB * 2.5f), acrossB, gas.interpolatedWith (white, 0.6f), 0.30f * (1.0f - u / 0.4f) * power * 26.0f / (float) steps);
            }
            // сгустки газа отстают от ядра: скользят по пути назад, расходятся и тают
            for (int q = 0; q < 14; ++q)
            {
                const float ph = (float) q * 0.6180339f, sp = 0.10f + 0.10f * (float) std::fmod (ph * 5.3f, 1.0f);
                const float u = (float) std::fmod (t * (double) sp + (double) ph, 1.0);
                juce::Point<float> dir;
                auto p = at (u, dir);
                p += juce::Point<float> (-dir.y, dir.x) * ((float) std::sin (q * 2.1 + u * 4.0) * R * (0.1f + 1.3f * u) * wide);
                softBlob (g, p, dir, R * (0.5f + 1.0f * u) * wide, R * (0.3f + 0.8f * u) * wide, q % 4 == 0 ? white : gas,
                          0.26f * (1.0f - u) * (1.0f - u) * juce::jmin (1.0f, u * 10.0f) * power);
            }
        }
        {
            const float ck = juce::jlimit (0.2f, 8.0f, celestial::Visuals::get().tweaks.coma);
            softBlob (g, { pc.x, pc.y }, { 1.0f, 0.0f }, R * 2.6f * ck, R * 2.6f * ck, gas, 0.5f * power); // кома
            if (ck > 1.01f) softBlob (g, { pc.x, pc.y }, { 1.0f, 0.0f }, R * 2.0f, R * 2.0f, gas.interpolatedWith (white, 0.5f), 0.45f * power); // яркая сердцевина
        }
        g.restoreState();

        // ядро — не шар, а глыба: неровный камень с гранями, освещён со стороны звезды, медленно кувыркается
        // (рисуется поверх маленького шара-тела сцены); если телу назначена модель астероида — камень уже объёмный
        if (! visRock[i])
        {
            juce::Point<float> lightDir (-0.7f, -0.7f);
            if (star >= 0)
                if (const auto ps = project ({ snap.bodies[star].x, snap.bodies[star].y, snap.bodies[star].z }); ps.visible)
                {
                    const juce::Point<float> d (ps.x - pc.x, ps.y - pc.y);
                    if (d.getDistanceFromOrigin() > 1.0f) lightDir = d / d.getDistanceFromOrigin();
                }
            const float rr = juce::jmax (3.0f, R * 1.25f), spin = (float) (t * 0.35);
            juce::Point<float> rim[11];
            juce::Path rock;
            for (int v = 0; v < 11; ++v)
            {
                const float va = (float) v * (juce::MathConstants<float>::twoPi / 11.0f) + spin;
                const float vr = rr * (0.78f + 0.22f * std::sin ((float) v * 2.9f + 1.3f) + 0.10f * std::sin ((float) v * 5.3f));
                rim[v] = { pc.x + std::cos (va) * vr, pc.y + std::sin (va) * vr * 0.86f };
                if (v == 0) rock.startNewSubPath (rim[v]); else rock.lineTo (rim[v]);
            }
            rock.closeSubPath();
            juce::ColourGradient body (juce::Colour (0xffd8cfc0), pc.x + lightDir.x * rr, pc.y + lightDir.y * rr,
                                       juce::Colour (0xff15161d), pc.x - lightDir.x * rr, pc.y - lightDir.y * rr, false);
            body.addColour (0.45, juce::Colour (0xff6d665f));
            g.setGradientFill (body);
            g.fillPath (rock);
            // грани: несколько клиньев от смещённого центра — то светлее, то темнее
            const juce::Point<float> hub (pc.x - lightDir.x * rr * 0.15f, pc.y - lightDir.y * rr * 0.15f);
            for (int v = 0; v < 11; v += 2)
            {
                juce::Path facet;
                facet.addTriangle (hub, rim[v], rim[(v + 1) % 11]);
                const auto mid = (rim[v] + rim[(v + 1) % 11]) * 0.5f - juce::Point<float> (pc.x, pc.y);
                const float lit = (mid.x * lightDir.x + mid.y * lightDir.y) / juce::jmax (1.0f, rr);
                g.setColour (lit > 0 ? juce::Colours::white.withAlpha (0.16f * lit) : juce::Colours::black.withAlpha (-0.30f * lit));
                g.fillPath (facet);
            }
        }

        // обломки у ядра: мелкие камни кружат по спирали вокруг него (за ядром — темнее и мельче)
        for (int q = 0; q < 3 && ! visRock[i]; ++q)
        {
            const float ang = (float) (t * (0.9 + 0.35 * q) + q * 2.3);
            const float orb = juce::jmax (3.0f, R * 1.25f) * (1.7f + 0.5f * (float) q), tilt = 0.45f + 0.2f * (float) q;
            const float ox = std::cos (ang) * orb, oy = std::sin (ang) * orb * tilt, back = std::sin (ang); // > 0 — перед ядром
            const float sz = juce::jmax (1.4f, R * (0.24f + 0.07f * (float) q) * (0.8f + 0.2f * back));
            const juce::Point<float> rp (pc.x + ox, pc.y + oy);
            if (back < 0.0f && rp.getDistanceFrom ({ pc.x, pc.y }) < R * 1.2f) continue; // прошёл за ядро
            juce::Path rock;
            for (int v = 0; v < 6; ++v)
            {
                const float va = (float) v * 1.0472f + ang * 1.7f, vr = sz * (0.75f + 0.25f * std::sin ((float) v * 2.4f + (float) q));
                const juce::Point<float> vp (rp.x + std::cos (va) * vr, rp.y + std::sin (va) * vr);
                if (v == 0) rock.startNewSubPath (vp); else rock.lineTo (vp);
            }
            rock.closeSubPath();
            juce::ColourGradient rg (juce::Colour (0xffcfd6e4).withAlpha (0.95f), rp.x - sz, rp.y - sz, juce::Colour (0xff3a4156).withAlpha (0.95f), rp.x + sz, rp.y + sz, false);
            g.setGradientFill (rg);
            g.fillPath (rock);
        }
    }
}

// Джет системы (пульсары): один на всю систему — из точки между звёздами, у которых задан jet, вверх и вниз от
// плоскости орбит. Рисуется в плоскости экрана только мягкими пятнами (без многоугольников — у них видны рёбра):
// вытянутое свечение вдоль оси, быстрый поток сгустков от центра наружу, тонкая дрожащая нить; всё бьётся в ритме.
void SceneView::drawJets (juce::Graphics& out)
{
    V3 c {};
    float rad = 0.0f, lenK = 0.0f;
    int count = 0;
    juce::Colour col = juce::Colours::white;
    for (int i = 0; i < snap.count; ++i)
    {
        if (visJet[i] <= 0.01f || visRadius[i] <= 0.0f) continue;
        c.x += snap.bodies[i].x; c.y += snap.bodies[i].y; c.z += snap.bodies[i].z;
        rad += visRadius[i]; lenK = juce::jmax (lenK, visJet[i]);
        col = count == 0 ? visTint[i] : col.interpolatedWith (visTint[i], 0.5f);
        ++count;
    }
    if (count == 0) return;
    c.x /= (float) count; c.y /= (float) count; c.z /= (float) count;
    rad /= (float) count;
    const auto pc = project (c);
    if (! pc.visible) return;
    const float R = rad * pc.scale * juce::jlimit (0.2f, 4.0f, celestial::Visuals::get().tweaks.jetWidth), len = lenK * rad;
    const double t = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    col = col.interpolatedWith (juce::Colours::white, 0.35f);
    // удар пульсара: ~0.9 раза в секунду короткая вспышка, между ними джет не гаснет совсем
    const float beat = (float) std::pow (0.5 + 0.5 * std::sin (t * juce::MathConstants<double>::twoPi * 0.9), 3.0);
    const auto& jt = celestial::Visuals::get().tweaks;
    const float power = (0.62f + 0.38f * beat) * juce::jlimit (0.0f, 4.0f, jt.jetK);

    // Глубина: тела ближе к камере, чем ось джета, закрывают его. Их диски исключаются из области рисования
    // (обрезка по контуру «всё, кроме дисков») — джет рисуется прямо в кадр, без отдельного слоя.
    juce::Graphics& g = out;
    const juce::Graphics::ScopedSaveState clipState (g);
    {
        for (int i = 0; i < snap.count; ++i)
        {
            if (visRadius[i] <= 0.0f) continue;
            const auto q = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
            if (! q.visible || q.depth >= pc.depth) continue;
            const float rq = visRadius[i] * q.scale;
            juce::Path keep; // по одному вырезу на контур: наложившиеся диски в общем контуре «чёт-нечет» отменяли друг друга
            keep.setUsingNonZeroWinding (false);
            keep.addRectangle (frame.getBounds().toFloat().expanded (4.0f));
            keep.addEllipse (q.x - rq, q.y - rq, rq * 2.0f, rq * 2.0f);
            g.reduceClipRegion (keep);
        }
    }

    // мягкое пятно, вытянутое вдоль оси: круг с радиальным градиентом под растяжением и поворотом
    auto blob = [&g] (juce::Point<float> at, juce::Point<float> dir, float along, float across, juce::Colour inner, float alpha)
    {
        if (alpha <= 0.003f || along <= 0.5f || across <= 0.5f) return;
        // круг радиуса along в экранных пикселях, сжатый поперёк оси и повёрнутый вдоль неё (градиент сжимается вместе с ним)
        const juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.0f, across / along, at.x, at.y).rotated (std::atan2 (dir.y, dir.x), at.x, at.y));
        juce::ColourGradient gr (inner.withAlpha (juce::jmin (1.0f, alpha)), at.x, at.y, inner.withAlpha (0.0f), at.x + along, at.y, true);
        gr.addColour (0.35, inner.withAlpha (alpha * 0.45f));
        gr.addColour (0.70, inner.withAlpha (alpha * 0.10f));
        g.setGradientFill (gr);
        g.fillEllipse (at.x - along, at.y - along, along * 2.0f, along * 2.0f);
    };

    for (int side = 0; side < 2; ++side)
    {
        const float sgn = side == 0 ? 1.0f : -1.0f;
        const auto pe = project ({ c.x, c.y + sgn * len, c.z });
        if (! pe.visible) continue;
        const juce::Point<float> a (pc.x, pc.y), b (pe.x, pe.y);
        const float L = a.getDistanceFrom (b);
        if (L < R * 1.5f) continue; // смотрим почти вдоль оси
        const juce::Point<float> d = (b - a) / L, nrm (-d.y, d.x);

        // свечение вдоль оси: широкое и узкое, ярче у основания
        blob (a + d * (L * 0.30f), d, L * 0.62f, R * 1.9f, col, 0.10f * power);
        blob (a + d * (L * 0.22f), d, L * 0.42f, R * 0.75f, col, 0.22f * power);
        blob (a + d * (L * 0.10f), d, L * 0.20f, R * 0.40f, juce::Colours::white, 0.30f * power);

        // поток: сгустки быстро летят наружу, слегка гуляют поперёк, растягиваются и тают
        for (int q = 0; q < 16; ++q)
        {
            const float ph = (float) q * 0.6180339f, sp = 0.55f + 0.5f * (float) std::fmod (ph * 7.31f, 1.0f);
            const float u = (float) std::fmod (t * (double) sp + (double) ph + side * 0.37, 1.0);
            const float wob = (float) std::sin (q * 1.7 + u * 5.0) * R * (0.04f + 0.75f * u); // расходятся конусом, не мечутся
            const auto at = a + d * (L * 0.96f * std::pow (u, 0.85f)) + nrm * wob;
            const float wave = 0.65f + 0.35f * (float) std::sin (u * 14.0 - t * 11.0); // бегущая рябь яркости
            const float al = 0.40f * (1.0f - u) * (1.0f - u) * juce::jmin (1.0f, u * 12.0f) * wave * power;
            blob (at, d, R * (0.55f + 1.7f * u), R * (0.10f + 0.85f * u), q % 3 == 0 ? juce::Colours::white : col, al);
        }

        // яркий узкий луч у основания — ровный, без дрожания; дальше джет расходится мягким конусом
        blob (a + d * (L * 0.16f), d, L * 0.34f, R * 0.13f, juce::Colours::white, 0.85f * power);
        blob (a + d * (L * 0.30f), d, L * 0.50f, R * 0.26f, col.interpolatedWith (juce::Colours::white, 0.5f), 0.40f * power);
        blob (a + d * (L * 0.72f), d, L * 0.40f, R * 2.6f, col, 0.07f * power);
    }
    // вспышка в точке между звёздами — в такт удару
    blob ({ pc.x, pc.y }, { 1.0f, 0.0f }, R * (1.3f + 0.9f * beat), R * (1.3f + 0.9f * beat), juce::Colours::white, 0.22f + 0.30f * beat);
}

// Блики объектива от звезды (фейк, в плоскости экрана): цепочка мягких пятен и колец по оси, проходящей через
// звезду и «оптический центр» кадра, плюс тонкая горизонтальная полоска. Тело перед звездой гасит блики.
void SceneView::drawLensFlare (juce::Graphics& g)
{
    const float k = juce::jlimit (0.0f, 2.0f, celestial::Visuals::get().tweaks.lensFlare);
    if (k <= 0.001f) return;
    const float W = (float) frame.getWidth(), H = (float) frame.getHeight();
    // блики — от одной звезды: самой крупной на экране (две цепочки бликов в кадре — уже шум)
    int lead = -1; float leadR = 0.0f;
    for (int i = 0; i < snap.count; ++i)
    {
        if (! visStar[i]) continue;
        const auto q = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
        if (q.visible && visRadius[i] * q.scale > leadR) { leadR = visRadius[i] * q.scale; lead = i; }
    }
    for (int i = 0; i < snap.count; ++i)
    {
        if (i != lead) continue;
        const auto p = project ({ snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z });
        if (! p.visible) continue;
        const float R = juce::jmax (4.0f, visRadius[i] * p.scale);
        // видимость звезды: тела ближе к камере закрывают её диск
        float vis = 1.0f;
        for (int j = 0; j < snap.count; ++j)
        {
            if (j == i || visRadius[j] <= 0) continue;
            const auto q = project ({ snap.bodies[j].x, snap.bodies[j].y, snap.bodies[j].z });
            if (! q.visible || q.depth >= p.depth) continue;
            const float rq = visRadius[j] * q.scale;
            const float dd = std::hypot (q.x - p.x, q.y - p.y);
            vis *= juce::jlimit (0.0f, 1.0f, (dd - (rq - R)) / (2.0f * R)); // 0 — закрыта целиком, 1 — диски не касаются
        }
        // у края кадра звезда уходит из объектива — блики тают
        const float inFrame = juce::jlimit (0.0f, 1.0f, juce::jmin (p.x, W - p.x, juce::jmin (p.y, H - p.y)) / (0.06f * W) + 0.5f);
        const float a = k * vis * inFrame;
        if (a <= 0.003f) continue;

        // ось бликов: от звезды в левый нижний угол кадра — цепочка заполняет тёмное поле вокруг композиции
        float ax = (W * 0.05f - p.x) / 4.0f, ay = (H * 0.93f - p.y) / 4.0f;

        struct Ghost { float t, size; juce::uint32 rgb; float alpha; int kind; }; // kind: 0 — мягкое пятно, 1 — кольцо, 2 — шестиугольник
        static const Ghost ghosts[] = {
            { -1.10f, 0.026f, 0xff7a30u, 0.22f, 0 }, { -0.50f, 0.010f, 0xffc060u, 0.30f, 0 },
            {  0.65f, 0.014f, 0x40b8ffu, 0.30f, 0 }, {  1.10f, 0.034f, 0xff8a3cu, 0.10f, 2 },
            {  1.60f, 0.020f, 0x38e0c0u, 0.24f, 0 }, {  2.20f, 0.060f, 0x4a7cffu, 0.14f, 1 },
            {  2.70f, 0.028f, 0xffa050u, 0.11f, 2 }, {  3.25f, 0.100f, 0x8a5cffu, 0.10f, 1 },
            {  3.50f, 0.016f, 0xffe0a0u, 0.30f, 0 }, {  4.10f, 0.045f, 0x30a0ffu, 0.12f, 0 } };
        for (const auto& gh : ghosts)
        {
            const float x = p.x + ax * gh.t, y = p.y + ay * gh.t, r = gh.size * W;
            const auto col = juce::Colour (0xff000000u | gh.rgb);
            const float ga = juce::jlimit (0.0f, 1.0f, gh.alpha * a);
            if (gh.kind == 0)
            {
                juce::ColourGradient cg (col.withAlpha (ga), x, y, col.withAlpha (0.0f), x + r, y, true);
                cg.addColour (0.45, col.withAlpha (ga * 0.45f));
                g.setGradientFill (cg);
                g.fillEllipse (x - r, y - r, 2 * r, 2 * r);
            }
            else if (gh.kind == 1)
            {
                // кольцо: слабая заливка и чуть более яркий край, размытый в обе стороны
                juce::ColourGradient cg (col.withAlpha (ga * 0.25f), x, y, col.withAlpha (0.0f), x + r, y, true);
                cg.addColour (0.80, col.withAlpha (ga * 0.35f));
                cg.addColour (0.93, col.withAlpha (ga));
                g.setGradientFill (cg);
                g.fillEllipse (x - r, y - r, 2 * r, 2 * r);
            }
            else
            {
                juce::Path hex;
                hex.addPolygon ({ x, y }, 6, r, 0.3f);
                juce::ColourGradient cg (col.withAlpha (ga * 0.35f), x, y, col.withAlpha (ga), x + r, y, true);
                g.setGradientFill (cg);
                g.fillPath (hex);
            }
        }
        // тонкая горизонтальная полоска через звезду (анаморфный блик): длинная, тает к концам
        const float len = 0.24f * W;
        for (int layer = 0; layer < 3; ++layer)
        {
            const float th = (layer == 0 ? 1.5f : layer == 1 ? 4.0f : 10.0f) * pxScale;
            const float la = a * (layer == 0 ? 0.16f : layer == 1 ? 0.09f : 0.05f);
            const auto col = juce::Colour (0xff9fc8ffu);
            juce::ColourGradient sg (col.withAlpha (0.0f), p.x - len, p.y, col.withAlpha (0.0f), p.x + len, p.y, false);
            sg.addColour (0.5, col.withAlpha (juce::jlimit (0.0f, 1.0f, la)));
            g.setGradientFill (sg);
            g.fillRect (juce::Rectangle<float> (p.x - len, p.y - th * 0.5f, 2 * len, th));
        }
    }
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
    // шрифт подписей нот: тонкий гротеск с разрядкой (нет в системе — шрифт по умолчанию)
    auto noteFont = [] (float height, const char* style, float kerning)
    {
        return theme::font (height, juce::String (style) == "Medium" ? theme::Weight::Bold : theme::Weight::Medium, kerning);
    };
    g.setFont (noteFont (11.0f, "Regular", 0.10f));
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
            // подпись есть всегда: когда кольца на экране сжимаются (носитель далеко), она мельче и тише, но не пропадает
            const float gapPx = std::hypot (p1.x - p0.x, p1.y - p0.y);
            const float fit = juce::jlimit (0.0f, 1.0f, (gapPx - 3.0f) / 11.0f);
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
            juce::ignoreUnused (lastLabel);
            const int note = L.note[k];
            const auto area = juce::Rectangle<float> (pm.x - 14.0f, pm.y - 7.0f, 28.0f, 14.0f);
            const juce::Graphics::ScopedSaveState state (g);
            g.addTransform (juce::AffineTransform::scale (0.62f + 0.38f * fit, 0.62f + 0.38f * fit, pm.x, pm.y));
            g.setColour (juce::Colours::black.withAlpha (0.55f * (0.5f + 0.5f * fit)));
            g.drawText (names[((note % 12) + 12) % 12], area.translated (1.0f, 1.0f), juce::Justification::centred, false);
            g.setColour (colour.withMultipliedAlpha (0.55f + 0.45f * fit));
            g.drawText (names[((note % 12) + 12) % 12], area, juce::Justification::centred, false);
        }
    };

    float styleMono = 0.0f;
#if THREEBODY_FILAMENT
    styleMono = juce::jlimit (0.0f, 1.0f, celestial::Visuals::get().tweaks.mono);
#endif
    int carrierNo = 0;
    for (int i = 0; i < n && showRings; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Carrier || b.fieldRadius <= 0) continue;
        ringLabels ({ b.x, b.y, b.z }, b.rings, -0.6f + 1.9f * (float) carrierNo++, bodyRadius (i),
                    bodyColour (base[i]).interpolatedWith (juce::Colours::white, 0.6f).interpolatedWith (juce::Colour (0xffd6e4ff), styleMono).withAlpha (0.7f));
    }
    if (showRings && snap.spaceMode == tb::SpaceMode::Sequence)
        ringLabels ({}, snap.spaceRings, 2.5f, 0.0f,
                    juce::Colour::fromFloatRGBA (0.85f, 0.85f, 0.95f, 0.55f));

    g.setFont (noteFont (16.0f, "Medium", 0.16f));

    for (int i = 0; i < n; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Extractor) continue;
        const auto p = project ({ b.x, b.y, b.z });
        if (! p.visible) continue;

        // только имя ноты (в пересечении полей — все ноты тела через точку); молчит — подписи нет
        juce::String text;
        if (b.sounding)
        {
            const int count = juce::jmax (1, b.noteCount);
            for (int k = 0; k < count; ++k)
            {
                const int note = juce::roundToInt (b.noteCount > 0 ? b.pitches[k] : b.pitch);
                if (k > 0) text << " " << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) << " ";
                text << names[((note % 12) + 12) % 12];
            }
        }

        // над телом, по центру, с небольшим зазором (3D — по видимому размеру тела)
        float r = juce::jmax (1.5f, bodyRadius (i) * p.scale);
#if THREEBODY_FILAMENT
        if (visRadius[i] > 0) r = juce::jmax (r, visRadius[i] * p.scale);
#endif
        const auto area = juce::Rectangle<float> (p.x - 80.0f, p.y - r - 30.0f, 160.0f, 20.0f);
        // нота сменилась — подпись «рождается» из вспышки: крупнее и ярче, за ~0.5 с садится на место
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (text != labelText[i])
        {
            labelText[i] = text;      // буква меняется сразу
            labelAt[i] = nowMs;
            labelPop0[i] = labelPop[i]; // свечение продолжается с текущего уровня — без скачка при частой смене нот
        }
        float noteTime = 1.6f, notePop = 0.22f, noteGlow = 0.35f, noteHeat = 0.8f;
#if THREEBODY_FILAMENT
        {
            const auto& nt = celestial::Visuals::get().tweaks;
            noteTime = nt.noteTime; notePop = nt.notePop; noteGlow = nt.noteGlow; noteHeat = nt.noteHeat;
        }
#endif
        const float age = labelAt[i] > 0 ? (float) juce::jlimit (0.0, 1.0, (nowMs - labelAt[i]) / (1000.0 * juce::jmax (0.05f, noteTime))) : 1.0f;
        // мягкая волна: плавно поднимается (пик — на трети времени) и плавно сходит; начинается и кончается с нуля
        // очень плавно: нарастает ~40 % времени и так же мягко сходит (обе ветви — с нулевой скоростью на концах);
        // если нота сменилась посреди свечения — оно не обнуляется, а перетекает с прежнего уровня
        auto ease = [] (float x) { x = juce::jlimit (0.0f, 1.0f, x); return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f); };
        const float rise = ease (age / 0.4f), fall = 1.0f - ease ((age - 0.4f) / 0.6f);
        const float env = text.isNotEmpty() && labelAt[i] > 0 && age < 1.0f ? rise * fall : 0.0f;
        const float pop = juce::jmax (env, labelPop0[i] * (1.0f - rise));
        labelPop[i] = pop;
        const juce::Graphics::ScopedSaveState state (g);
        const auto tint = bodyColour (base[i]).interpolatedWith (juce::Colours::white, 0.5f).interpolatedWith (juce::Colour (0xffe2ecff), styleMono);
        const auto hot = juce::Colour (0xffff6a3a).interpolatedWith (juce::Colours::white, styleMono); // во время смены подпись теплеет (в моно — белеет)
        const auto shown = tint.interpolatedWith (hot, juce::jlimit (0.0f, 1.0f, noteHeat * pop));
        if (pop > 0.002f)
        {
            const float tw = 11.0f * (float) juce::jmax (1, text.length()) + 14.0f;
            const float gx = area.getCentreX(), gy = area.getCentreY(), gr = tw * 1.25f;
            // свечение — мягкое пятно без видимого края: овал получен сжатием круга (градиент сжимается вместе с ним),
            // яркость спадает к краю плавно, в несколько ступеней
            const juce::Graphics::ScopedSaveState glowState (g);
            g.addTransform (juce::AffineTransform::scale (1.0f, 0.55f, gx, gy));
            const float ga = juce::jlimit (0.0f, 1.0f, noteGlow * pop);
            juce::ColourGradient glow (shown.withAlpha (ga), gx, gy, shown.withAlpha (0.0f), gx + gr, gy, true);
            glow.addColour (0.25, shown.withAlpha (ga * 0.55f));
            glow.addColour (0.50, shown.withAlpha (ga * 0.20f));
            glow.addColour (0.75, shown.withAlpha (ga * 0.05f));
            g.setGradientFill (glow);
            g.fillEllipse (gx - gr, gy - gr, gr * 2.0f, gr * 2.0f);
        }
        if (text.isNotEmpty())
        {
            g.addTransform (juce::AffineTransform::scale (1.0f + notePop * pop, 1.0f + notePop * pop, area.getCentreX(), area.getCentreY()));
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.drawText (text, area.translated (0.0f, 1.0f), juce::Justification::centred, false);
            g.setColour (shown);
            g.drawText (text, area, juce::Justification::centred, false);
        }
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
    auto area = getLocalBounds().withTrimmedBottom (bottomInset).removeFromBottom (122).removeFromRight (190).reduced (10);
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
#if THREEBODY_FILAMENT
    liveStatusDue = true;
#endif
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
#if THREEBODY_FILAMENT
    liveStatusDue = true;
#endif
}
