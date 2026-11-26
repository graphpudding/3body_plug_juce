#include "SceneView.h"
#include "Theme.h"
#include "Raster.h"
#include "core/Music.h"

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
    startTimerHz (60);
}

SceneView::~SceneView()
{
    stopTimer();
}

void SceneView::syncFromViewState()
{
    auto v = processor.getViewState();
    showTrails = v.getProperty ("trails", true);
    showGrid = v.getProperty ("grid", true);
    topView = v.getProperty ("topView", false);
    const int len = v.getProperty ("trailLength", 260);
    alpha = (float) (double) v.getProperty ("camAlpha", (double) alpha);
    beta = (float) (double) v.getProperty ("camBeta", (double) beta);
    radius = (float) (double) v.getProperty ("camRadius", (double) radius);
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
    trails.assign ((size_t) tb::kMaxBodies, std::vector<V3> ((size_t) juce::jmax (1, trailLength)));
    trailHead.assign ((size_t) tb::kMaxBodies, 0);
    trailSize.assign ((size_t) tb::kMaxBodies, 0);
}

void SceneView::timerCallback()
{
    processor.copySnapshot (snap);

    if (snap.generation != lastGeneration)
    {
        lastGeneration = snap.generation;
        clearTrails();
    }

    // новая точка следа — только если время симуляции шло (на паузе след стоит)
    if (std::abs (snap.simTime - lastSimTime) > 0 && trailLength > 0)
    {
        lastSimTime = snap.simTime;
        for (int i = 0; i < snap.count; ++i)
        {
            auto& buf = trails[(size_t) i];
            int& head = trailHead[(size_t) i];
            buf[(size_t) head] = { snap.bodies[i].x, snap.bodies[i].y, snap.bodies[i].z };
            head = (head + 1) % (int) buf.size();
            trailSize[(size_t) i] = juce::jmin (trailSize[(size_t) i] + 1, (int) buf.size());
        }
    }

    // всё, кроме прямоугольника под непрозрачной панелью
    const auto all = getLocalBounds();
    if (panelBounds.isEmpty())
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

    focal = (float) getHeight() * 0.5f / std::tan (kFov * 0.5f);
    // центр кадра — посередине свободной от панели области
    cx = (float) leftInset + (float) (getWidth() - leftInset) * 0.5f;
    cy = (float) getHeight() * 0.5f;
}

SceneView::V3 SceneView::toCamera (V3 p) const
{
    const V3 d { p.x - camPos.x, p.y - camPos.y, p.z - camPos.z };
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
#if THREEBODY_DEV_HOOKS
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    double tp = t0;
    auto lap = [&] (int i) { const double t = juce::Time::getMillisecondCounterHiRes(); sectionMs[i] += t - tp; tp = t; };
#else
    auto lap = [] (int) {};
#endif
    updateCamera();
    if (! frame.isValid() || frame.getWidth() != getWidth() || frame.getHeight() != getHeight())
        frame = juce::Image (juce::Image::RGB, juce::jmax (1, getWidth()), juce::jmax (1, getHeight()), false,
                             juce::SoftwareImageType());

    // 1) фон, сетка и неактивные кольца — прямо в пиксели
    {
        juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readWrite);
        const raster::Canvas cv (bd);
        raster::fill (cv, juce::Colour::fromFloatRGBA (0.02f, 0.025f, 0.05f, 1.0f));
        if (showGrid) drawGrid (cv);
        lap (0);
        drawFieldEdges (cv);
    }
    // 2) активные кольца, следы, тела — через juce::Graphics (их мало)
    {
        juce::Graphics fg (frame);
        lap (1);
        if (showTrails)
        {
            drawTrails (fg, 3.0f, 0.22f); // мягкое свечение следа (вместо bloom — дешевле)
            drawTrails (fg, 1.0f, 1.0f);
        }
        lap (2);
        drawBodies (fg, false);
        lap (3);
    }
    // 3) bloom: уменьшенная копия ярких элементов, блюр, аддитивно поверх кадра
    drawBloom();
    lap (4);

    g.drawImageAt (frame, 0, 0);
    drawLabels (g);
    drawReadout (g);
    lap (5);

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

    const int n = (int) (2 * half / stepSize);
    juce::Point<float> pa, pb;
    for (int i = 0; i <= n; ++i)
    {
        const float t = -half + (float) i * stepSize;
        const auto& col = (i % 5 == 0) ? major : minor;
        if (projectSegment ({ t, 0, -half }, { t, 0, half }, pa, pb)) raster::line (cv, pa.x, pa.y, pb.x, pb.y, col);
        if (projectSegment ({ -half, 0, t }, { half, 0, t }, pa, pb)) raster::line (cv, pa.x, pa.y, pb.x, pb.y, col);
    }
}

// Граница поля каждого носителя (в плоскости XZ): внутри — ноты лада, снаружи —
// пустота. Сами кольца нот не рисуем — так сцена читается чище.
void SceneView::drawFieldEdges (const raster::Canvas& cv)
{
    const auto fp = processor.getFieldParams();
    const float bandScale = fp.bandScale;
    const float field = fp.fieldRadius;
    const int root = fp.root;
    const auto col = raster::rgba (juce::Colour::fromFloatRGBA (0.5f, 0.52f, 0.6f, 0.3f));

    for (int i = 0; i < snap.count; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Carrier) continue;
        const V3 c { b.x, b.y, b.z };
        const float r = b.fieldRadius > 0 ? b.fieldRadius
                                          : (float) tb::effectiveFieldRadius (b.mass, bandScale, field, root, b.scale);
        const auto pc = project (c);
        const int seg = juce::jlimit (32, 160, pc.visible ? (int) (r * pc.scale * 0.35f) : 64);

        juce::Point<float> p0, p1;
        V3 prev { c.x + r, c.y, c.z };
        for (int k = 1; k <= seg; ++k)
        {
            const float a = juce::MathConstants<float>::twoPi * (float) k / (float) seg;
            const V3 w { c.x + r * std::cos (a), c.y, c.z + r * std::sin (a) };
            if (projectSegment (prev, w, p0, p1))
                raster::line (cv, p0.x, p0.y, p1.x, p1.y, col);
            prev = w;
        }
    }
}

void SceneView::drawTrails (juce::Graphics& g, float widthScale, float alphaScale)
{
    const auto& base = processor.getBaseSystem();
    const int n = juce::jmin (snap.count, base.count);

    for (int i = 0; i < n; ++i)
    {
        const int size = trailSize[(size_t) i];
        if (size < 2) continue;
        const auto& buf = trails[(size_t) i];
        const int cap = (int) buf.size();
        const int oldest = (trailHead[(size_t) i] - size + cap) % cap;
        const juce::Colour col = bodyColour (base[i]);
        const float worldWidth = base[i].radius * 0.28f * 2.0f; // как TrailMesh в Babylon (диаметр)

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
                const auto p = project (buf[(size_t) ((oldest + j) % cap)]);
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
        const float r = juce::jmax (1.5f, body.radius * p.scale);
        const juce::Colour col = bodyColour (body);

        // ореол
        const float halo = r * (extractor ? 4.0f : 3.0f);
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
    }
}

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
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

    for (int i = 0; i < n; ++i)
    {
        const auto& b = snap.bodies[i];
        if (b.role != tb::Role::Extractor) continue;
        const auto p = project ({ b.x, b.y, b.z });
        if (! p.visible) continue;

        juce::String text;
        if (! b.sounding) text = "-";
        else if (b.isVoid) text = "space";
        else
        {
            // в пересечении полей (MPE) — все ноты тела, ближний носитель первым
            const int count = juce::jmax (1, b.noteCount);
            for (int k = 0; k < count; ++k)
            {
                const int note = juce::roundToInt (b.noteCount > 0 ? b.pitches[k] : b.pitch);
                const int iv = note - snap.root;
                if (k > 0) text << "  ";
                text << names[((note % 12) + 12) % 12] << " " << (iv > 0 ? "+" : "") << iv;
            }
        }

        const float r = juce::jmax (1.5f, base[i].radius * p.scale);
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

    auto area = getLocalBounds().removeFromBottom (90).removeFromRight (170).reduced (10);
    g.setColour (theme::dim);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
    g.drawMultiLineText (s, area.getX(), area.getY() + 12, area.getWidth());
}

// ── мышь ─────────────────────────────────────────────────────────────────────

void SceneView::mouseDown (const juce::MouseEvent& e)
{
    lastMouse = e.position;
}

void SceneView::mouseDrag (const juce::MouseEvent& e)
{
    const auto d = e.position - lastMouse;
    lastMouse = e.position;
    if (topView) return;
    alpha -= d.x * 0.008f;
    beta = juce::jlimit (kBetaMin, juce::MathConstants<float>::pi - kBetaMin, beta - d.y * 0.008f);
}

void SceneView::mouseUp (const juce::MouseEvent&)
{
    saveCamera();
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
