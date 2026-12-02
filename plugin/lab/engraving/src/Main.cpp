// Engraving Lab: планета, луна и «Спутник-1» в стиле гравюры. Свободная камера,
// dev-панель ручек облика, материалы пересобираются при сохранении .mat (и по F5).
//
// Мышь: левая — вращать, правая — сдвигать, колесо — ближе/дальше, двойной клик — исходный вид.
// Клавиши: F5 — пересобрать материалы, пробел — пауза, S — снимок в ~/Pictures/EngravingLab,
//          F / Tab — фокус камеры на следующее тело (Shift+Tab — назад), 1…4 — Солнце/Планета/Луна/Спутник,
//          клик по телу — фокус на нём, H — скрыть строку статуса.
// Командная строка (для снимков без рук): --shot file.png | --shot-ui file.png (окно с панелью)
//   [--cam yaw,pitch,dist] [--time t] [--focus 0..3] [--size WxH] [--set id=value,id=value]
// Снимки берут значения по умолчанию из Look.h (сохранённый облик не читают) плюс --set.

#include <juce_gui_extra/juce_gui_extra.h>
#include "LabRenderer.h"

#include <cmath>
#include <cstdio>

namespace {
constexpr float kPi = juce::MathConstants<float>::pi;
constexpr float kDeg = kPi / 180.0f;

juce::File settingsFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("EngravingLab").getChildFile ("look.xml");
}

void saveLook (const EngraveLook& L)
{
    juce::XmlElement x ("EngraveLook");
    for (auto& p : lookParams()) x.setAttribute (p.id, (double) (L.*p.field));
    settingsFile().getParentDirectory().createDirectory();
    x.writeTo (settingsFile());
}

void loadLook (EngraveLook& L)
{
    if (auto x = juce::parseXML (settingsFile()))
        for (auto& p : lookParams())
            if (x->hasAttribute (p.id)) L.*p.field = (float) x->getDoubleAttribute (p.id, L.*p.field);
}

struct V3 { float x, y, z; };
V3 operator+ (V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator- (V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator* (V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
V3 cross (V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
float len (V3 a) { return std::sqrt (a.x * a.x + a.y * a.y + a.z * a.z); }
V3 norm (V3 a) { const float l = len (a); return l > 1e-9f ? a * (1.0f / l) : V3 { 1, 0, 0 }; }
void put (float* d, V3 v) { d[0] = v.x; d[1] = v.y; d[2] = v.z; }

// Точка орбиты в своей плоскости (x, z) → наклон incl вокруг X, долгота узла node вокруг Y.
V3 orient (float x, float z, float incl, float node)
{
    const V3 a { x, -z * std::sin (incl), z * std::cos (incl) };
    return { a.x * std::cos (node) + a.z * std::sin (node), a.y, -a.x * std::sin (node) + a.z * std::cos (node) };
}

// Кеплеров эллипс: позиция и направление скорости в момент t.
void kepler (float a, float e, float period, float incl, float node, double t, V3& pos, V3& vel)
{
    const float M = (float) std::fmod (t / period, 1.0) * 2.0f * kPi;
    float E = M;
    for (int k = 0; k < 8; ++k) E -= (E - e * std::sin (E) - M) / (1.0f - e * std::cos (E));
    const float b = a * std::sqrt (1.0f - e * e);
    pos = orient (a * (std::cos (E) - e), b * std::sin (E), incl, node);
    vel = norm (orient (-a * std::sin (E), b * std::cos (E), incl, node));
}
} // namespace

// ───────────────────────────── вид ─────────────────────────────
class LabView : public juce::Component
{
public:
    explicit LabView (EngraveLook& l) : look (l) {}

    std::function<void()> onFrame;

    float yaw = 0, pitch = 22, dist = 42;
    // фокус камеры: 0 — солнце (вся система), 1 — планета, 2 — Луна, 3 — Спутник; переход — плавный
    static constexpr int kFocusCount = 4;
    static const char* focusName (int i) { static const char* n[] { "Sun", "Planet", "Moon", "Sputnik" }; return n[juce::jlimit (0, kFocusCount - 1, i)]; }
    static float focusDist (int i) { static const float d[] { 42.0f, 10.0f, 2.6f, 0.9f }; return d[juce::jlimit (0, kFocusCount - 1, i)]; }
    int focusIdx = 0;
    void setFocus (int i)
    {
        i = ((i % kFocusCount) + kFocusCount) % kFocusCount;
        fromFocus = focus + target; // откуда летим — текущая точка взгляда (со сдвигом)
        fromDist = dist;
        target = { 0, 0, 0 };
        focusIdx = i;
        blend = 0;
    }
    V3 target { 0, 0, 0 };
    double simTime = 0;
    bool paused = false;
    juce::String status, error;

    void resetCamera() { yaw = 0; pitch = focusIdx == 0 ? 22.0f : 16.0f; dist = focusDist (focusIdx); target = { 0, 0, 0 }; blend = 1; }

    void tick (double dt)
    {
        lastDt = dt;
        if (! paused) simTime += dt * look.timeScale;
        renderFrame();
        repaint();
        if (onFrame) onFrame();
    }

    void renderFrame()
    {
        if (! renderer.ok()) return;
        const float scale = (float) juce::Component::getApproximateScaleFactorForComponent (this);
        const int w = juce::jmax (16, juce::roundToInt ((float) getWidth() * scale));
        const int h = juce::jmax (16, juce::roundToInt ((float) getHeight() * scale));
        if (! image.isValid() || image.getWidth() != w || image.getHeight() != h)
            image = juce::Image (juce::Image::RGB, w, h, false);

        LabRenderer::Frame f;
        // планета — по эллипсу вокруг солнца (в центре), Луна и Спутник — вокруг планеты
        V3 P, Pv;
        kepler (look.orbitA, juce::jlimit (0.0f, 0.95f, look.orbitE), juce::jmax (1.0f, look.orbitPeriod), 3 * kDeg, 0, simTime, P, Pv);
        const double moonPh = std::fmod (simTime / 40.0, 1.0);
        const V3 moonPos = P + orient (3.6f * std::cos ((float) moonPh * 2 * kPi), 3.6f * std::sin ((float) moonPh * 2 * kPi), 6 * kDeg, 0);
        V3 satPos, satVel;
        kepler (2.0f, 0.35f, 9.0f, 28 * kDeg, 40 * kDeg, simTime, satPos, satVel);
        satPos = P + satPos;
        const V3 objPos[kFocusCount] { { 0, 0, 0 }, P, moonPos, satPos };
        pickPos[0] = objPos[0]; pickPos[1] = P; pickPos[2] = moonPos; pickPos[3] = satPos;
        pickRad[0] = look.sunRadius; pickRad[1] = 1.0f; pickRad[2] = 0.27f; pickRad[3] = 0.06f;

        // камера: к выбранному телу — плавно (0.6 с), дальше — следом за ним
        if (blend < 1)
        {
            blend = juce::jmin (1.0f, blend + (float) lastDt / 0.6f);
            const float k = blend * blend * (3.0f - 2.0f * blend);
            const V3 to = objPos[focusIdx];
            focus = fromFocus + (to - fromFocus) * k;
            dist = fromDist + (focusDist (focusIdx) - fromDist) * k;
        }
        else
            focus = objPos[focusIdx];
        const V3 eye = eyePos();
        lastEye = eye;
        put (f.eye, eye);
        put (f.target, focus + target);
        f.fovDeg = 30;
        put (f.sunPos, V3 { 0, 0, 0 });
        f.sunRadius = look.sunRadius;

        const auto tint = [] (float hh, float ss) { return juce::Colour::fromHSV (hh, ss, 1.0f, 1.0f); };
        const double clock = juce::Time::getMillisecondCounterHiRes() * 0.001 + clockOffset;
        // солнце — гравюрный шар, светится само; протуберанцы — 3D-кривые на его поверхности
        {
            LabRenderer::Body sun;
            sun.radius = look.sunRadius;
            sun.spin = (float) std::fmod (simTime / juce::jmax (1.0f, look.starDay), 1.0);
            sun.surface = LabRenderer::Sun;
            sun.selfLit = true;
            sun.tint = tint (look.sunH, look.sunS);
            f.bodies.push_back (sun);
            addProminences (f, sun.radius, sun.spin, clock);
        }
        // планета
        LabRenderer::Body planet;
        put (planet.pos, P);
        planet.radius = 1.0f;
        planet.spin = (float) std::fmod (simTime / 60.0, 1.0);
        planet.surface = LabRenderer::Earth;
        planet.tint = tint (look.planetH, look.planetS);
        f.bodies.push_back (planet);
        // луна: приливный захват — всегда одной стороной к планете
        {
            const double ph = moonPh;
            LabRenderer::Body moon;
            put (moon.pos, moonPos);
            moon.radius = 0.27f;
            moon.spin = (float) -ph;
            moon.surface = LabRenderer::Moon;
            moon.tint = tint (look.moonH, look.moonS);
            f.bodies.push_back (moon);
        }
        // «Спутник-1»: шар и четыре уса, отведённые назад против хода
        {
            const V3 p = satPos, v = satVel;
            LabRenderer::Body sat;
            put (sat.pos, p);
            sat.radius = 0.06f;
            sat.surface = LabRenderer::Metal;
            sat.tint = juce::Colours::white;
            f.bodies.push_back (sat);
            const V3 u1 = norm (cross (v, std::abs (v.y) < 0.9f ? V3 { 0, 1, 0 } : V3 { 1, 0, 0 })), u2 = cross (v, u1);
            const float sweep = 35 * kDeg, r = sat.radius, length = 4.2f * r;
            for (V3 side : { u1, u1 * -1.0f, u2, u2 * -1.0f })
            {
                const V3 root = p + norm (v * 0.5f + side) * (r * 0.95f);
                const V3 dir = norm (v * -std::cos (sweep) + side * std::sin (sweep));
                LabRenderer::Segment s;
                put (s.a, root);
                put (s.b, root + dir * length);
                s.widthPx = look.antennaPx;
                f.segments.push_back (s);
            }
        }

        f.clock = clock;
        f.pxScale = scale;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        renderer.render (f, look, image);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        avgMs = avgMs * 0.9 + ms * 0.1;
        ++frames;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - fpsStart > 1000) { fps = frames * 1000.0 / (now - fpsStart); frames = 0; fpsStart = now; }
    }

    const juce::Image& frameImage() const { return image; }
    LabRenderer& lab() { return renderer; }

    void paint (juce::Graphics& g) override
    {
        if (image.isValid()) g.drawImage (image, getLocalBounds().toFloat());
        else g.fillAll (juce::Colours::black);
        if (! renderer.ok())
        {
            g.setColour (juce::Colours::white);
            g.drawText ("Filament did not start", getLocalBounds(), juce::Justification::centred);
            return;
        }
        if (! showHud) return;
        g.setFont (juce::FontOptions (13.0f));
        g.setColour (juce::Colour (0xaa2b2620));
        g.drawText (renderer.backendName() + juce::String::formatted ("  %.0f fps  %.1f ms", fps, avgMs)
                        + (paused ? "  [paused]" : "") + ("  [focus: " + juce::String (focusName (focusIdx)) + "]") + "   " + status,
                    10, 8, getWidth() - 20, 18, juce::Justification::left);
        if (error.isNotEmpty())
        {
            auto r = getLocalBounds().reduced (10).removeFromBottom (juce::jmin (260, getHeight() / 2));
            g.setColour (juce::Colour (0xe0200808));
            g.fillRect (r);
            g.setColour (juce::Colour (0xffff9a8a));
            g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
            g.drawFittedText (error, r.reduced (8), juce::Justification::topLeft, 40);
        }
    }

    bool showHud = true;
    double clockOffset = 0; // снимки: одинаковый рисунок при одинаковом --time

    void mouseDown (const juce::MouseEvent& e) override { last = e.position; grabKeyboardFocus(); }
    // клик по телу (без перетаскивания) — камера летит к нему
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mouseWasDraggedSinceMouseDown() || ! e.mods.isLeftButtonDown()) return;
        const V3 fwd = norm (focus + target - lastEye), right = norm (cross (fwd, { 0, 1, 0 })), up = cross (right, fwd);
        const float focal = 0.5f * (float) getHeight() / std::tan (0.5f * 30.0f * kDeg);
        int best = -1;
        float bestZ = 1e30f;
        for (int i = 0; i < kFocusCount; ++i)
        {
            const V3 d = pickPos[i] - lastEye;
            const float z = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
            if (z < 0.05f) continue;
            const float sx = (d.x * right.x + d.y * right.y + d.z * right.z) / z * focal + 0.5f * (float) getWidth();
            const float sy = -(d.x * up.x + d.y * up.y + d.z * up.z) / z * focal + 0.5f * (float) getHeight();
            const float rpx = juce::jmax (14.0f, pickRad[i] * focal / z);
            if (std::hypot (sx - e.position.x, sy - e.position.y) <= rpx && z < bestZ) { best = i; bestZ = z; }
        }
        if (best >= 0 && best != focusIdx) setFocus (best);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto d = e.position - last;
        last = e.position;
        if (e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown() || e.mods.isShiftDown())
        {
            const V3 fwd = norm (focus + target - eyePos()), right = norm (cross (fwd, { 0, 1, 0 })), up = cross (right, fwd);
            const float k = dist * 0.0015f;
            target = target - right * (d.x * k) + up * (d.y * k);
        }
        else
        {
            yaw -= d.x * 0.3f;
            pitch = juce::jlimit (-89.0f, 89.0f, pitch + d.y * 0.3f);
        }
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        dist = juce::jlimit (1.3f, 200.0f, dist * std::pow (0.85f, w.deltaY * 4.0f));
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { resetCamera(); }

private:
    // Протуберанцы: петли (двойная дуга между двумя точками) и язычки пламени (обведённый контур),
    // закреплены на поверхности и вращаются со звездой; растут/опадают и кипят ступеньками, как штрих.
    void addProminences (LabRenderer::Frame& f, float R, float spin, double clock)
    {
        const int count = juce::jlimit (0, 16, juce::roundToInt (look.promCount));
        if (count == 0) return;
        const double boilT = look.boilFps > 0.01f ? std::floor (clock * look.boilFps) / look.boilFps : clock;
        const float drawing = look.boilFps > 0.01f ? (float) std::floor (clock * look.boilFps) : 0.0f;
        auto h = [] (float x) { const float v = std::sin (x * 12.9898f + 78.233f) * 43758.5453f; return v - std::floor (v); };
        // вращение звезды: долгота растёт на 2π·spin (как сдвиг текстуры в шейдере)
        const float al = spin * 2.0f * kPi;
        auto rotY = [&] (V3 v) { return V3 { v.x * std::cos (al) - v.z * std::sin (al), v.y, v.x * std::sin (al) + v.z * std::cos (al) }; };
        const float width = look.outlinePx * 0.85f;
        auto line = [&] (V3 p0, V3 p1) { LabRenderer::Segment sg; put (sg.a, p0); put (sg.b, p1); sg.widthPx = width; f.segments.push_back (sg); };
        for (int i = 0; i < count; ++i)
        {
            const float fi = (float) i;
            // точка на поверхности: поясами, как пятна
            const float lon = h (fi * 3.7f + 1.0f) * 2.0f * kPi, lat = (h (fi * 5.3f + 2.0f) - 0.5f) * 1.1f;
            const V3 base = rotY ({ std::cos (lat) * std::cos (lon), std::sin (lat), std::cos (lat) * std::sin (lon) });
            const V3 e1 = norm (cross (base, { 0, 1, 0 })), e2 = cross (base, e1);
            const float tilt = h (fi * 7.1f) * kPi;
            const V3 t = e1 * std::cos (tilt) + e2 * std::sin (tilt);
            const float breathe = 0.6f + 0.4f * (float) std::sin (boilT * 0.5 + fi * 1.7);
            const float hh = look.promHeight * breathe * (0.7f + 0.6f * h (fi * 2.9f));
            auto jit = [&] (int k) { return (h (drawing * 0.37f + fi * 11.0f + (float) k * 1.3f) - 0.5f) * 0.012f * look.wobble; };
            auto at = [&] (V3 dir, float lift) { return norm (dir) * (R * (1.01f + lift)); };
            const int n = 16;
            if (i % 2 == 0)
            {
                // петля: две дуги — наружная и внутренняя
                const float w = 0.1f + 0.08f * h (fi * 4.1f);
                for (int arc = 0; arc < 2; ++arc)
                {
                    const float wk = arc == 0 ? w : w * 0.62f, hk = arc == 0 ? hh : hh * 0.62f;
                    V3 prev {};
                    for (int k = 0; k <= n; ++k)
                    {
                        const float u = ((float) k / (float) n - 0.5f) * 2.0f;
                        const V3 dir = base + t * (wk * u) + e2 * jit (k + arc * 40);
                        const V3 pnt = at (dir, hk * std::sqrt (std::max (0.0f, 1.0f - u * u)));
                        if (k > 0) line (prev, pnt);
                        prev = pnt;
                    }
                }
            }
            else
            {
                // язычок пламени: два края сходятся к кончику, кончик извивается
                for (int side = -1; side <= 1; side += 2)
                {
                    V3 prev {};
                    for (int k = 0; k <= n; ++k)
                    {
                        const float u = (float) k / (float) n;
                        const float half = 0.045f * (1.0f - u) * (1.0f + 0.6f * std::sin (u * kPi));
                        const float wave = look.promWave * 0.06f * (float) std::sin (u * 2.0f * kPi * 1.2f - boilT * 3.0 + fi) * u;
                        const V3 dir = base + t * ((float) side * half + wave) + e2 * jit (k + side * 40);
                        const V3 pnt = at (dir, hh * 1.3f * u);
                        if (k > 0) line (prev, pnt);
                        prev = pnt;
                    }
                }
            }
        }
    }

    V3 eyePos() const
    {
        const float cy = std::cos (pitch * kDeg), sy = std::sin (pitch * kDeg);
        return focus + target + V3 { cy * std::sin (yaw * kDeg), sy, cy * std::cos (yaw * kDeg) } * dist;
    }
    V3 focus { 0, 0, 0 }, fromFocus { 0, 0, 0 }, lastEye { 0, 0, 1 };
    float fromDist = 42, blend = 1;
    double lastDt = 0;
    V3 pickPos[kFocusCount] {};
    float pickRad[kFocusCount] {};

    EngraveLook& look;
    LabRenderer renderer;
    juce::Image image;
    juce::Point<float> last;
    double avgMs = 0, fps = 0, fpsStart = 0;
    int frames = 0;
};

// ───────────────────────────── dev-панель ─────────────────────────────
class DevPanel : public juce::Component
{
public:
    DevPanel (EngraveLook& l, std::function<void()> changed, std::function<void()> reload)
        : look (l), onChanged (std::move (changed))
    {
        addAndMakeVisible (resetBtn);
        addAndMakeVisible (copyBtn);
        addAndMakeVisible (reloadBtn);
        resetBtn.onClick = [this] { look = EngraveLook(); syncFromLook(); onChanged(); };
        copyBtn.onClick = [this]
        {
            juce::String s;
            for (auto& p : lookParams()) s << p.id << " = " << juce::String (look.*p.field, 4) << "f;\n";
            juce::SystemClipboard::copyTextToClipboard (s);
        };
        reloadBtn.onClick = std::move (reload);

        const char* group = "";
        for (auto& p : lookParams())
        {
            if (juce::String (group) != p.group)
            {
                group = p.group;
                auto* h = headers.add (new juce::Label ({}, group));
                h->setFont (juce::FontOptions (14.0f, juce::Font::bold));
                h->setColour (juce::Label::textColourId, juce::Colour (0xffd8c8a8));
                content.addAndMakeVisible (h);
                rows.push_back ({ h, nullptr, nullptr });
            }
            auto* lab = labels.add (new juce::Label ({}, juce::String::fromUTF8 (p.label)));
            lab->setFont (juce::FontOptions (12.5f));
            auto* s = sliders.add (new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight));
            s->setRange (p.lo, p.hi, 0.0);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 18);
            s->setNumDecimalPlacesToDisplay (3);
            s->setValue (look.*p.field, juce::dontSendNotification);
            const auto field = p.field;
            s->onValueChange = [this, s, field] { look.*field = (float) s->getValue(); onChanged(); };
            content.addAndMakeVisible (lab);
            content.addAndMakeVisible (s);
            rows.push_back ({ nullptr, lab, s });
        }
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);
    }

    void syncFromLook()
    {
        int i = 0;
        for (auto& p : lookParams()) sliders[i++]->setValue (look.*p.field, juce::dontSendNotification);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1c1a17)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (26);
        const int bw = (top.getWidth() - 8) / 3;
        resetBtn.setBounds (top.removeFromLeft (bw)); top.removeFromLeft (4);
        copyBtn.setBounds (top.removeFromLeft (bw)); top.removeFromLeft (4);
        reloadBtn.setBounds (top);
        r.removeFromTop (6);
        viewport.setBounds (r);
        const int cw = r.getWidth() - viewport.getScrollBarThickness();
        int y = 0;
        for (auto& row : rows)
        {
            if (row.header) { row.header->setBounds (0, y + 6, cw, 20); y += 28; continue; }
            row.label->setBounds (0, y, cw, 16);
            row.slider->setBounds (0, y + 16, cw, 20);
            y += 40;
        }
        content.setSize (cw, y + 8);
    }

private:
    struct Row { juce::Label* header; juce::Label* label; juce::Slider* slider; };
    EngraveLook& look;
    std::function<void()> onChanged;
    juce::TextButton resetBtn { "Reset" }, copyBtn { "Copy values" }, reloadBtn { "Reload (F5)" };
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<juce::Label> headers, labels;
    juce::OwnedArray<juce::Slider> sliders;
    std::vector<Row> rows;
};

// ───────────────────────────── окно ─────────────────────────────
class LabContent : public juce::Component, private juce::Timer
{
public:
    explicit LabContent (const juce::StringArray& args)
    {
        const bool shooting = args.contains ("--shot") || args.contains ("--shot-ui");
        if (! shooting) loadLook (look);
        const int seti = args.indexOf ("--set");
        if (seti >= 0 && seti + 1 < args.size())
            for (auto& kv : juce::StringArray::fromTokens (args[seti + 1], ",", ""))
                for (auto& p : lookParams())
                    if (kv.upToFirstOccurrenceOf ("=", false, false) == p.id)
                        look.*p.field = kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
        view = std::make_unique<LabView> (look);
        panel = std::make_unique<DevPanel> (look, [this] { dirty = true; }, [this] { rebuildMaterials (true); });
        addAndMakeVisible (*view);
        addAndMakeVisible (*panel);
        setWantsKeyboardFocus (true);

        // командная строка: снимок без рук
        const int si = args.indexOf ("--shot");
        if (si >= 0 && si + 1 < args.size()) shotPath = args[si + 1];
        const int ui = args.indexOf ("--shot-ui");
        if (ui >= 0 && ui + 1 < args.size()) { shotPath = args[ui + 1]; shotUi = true; }
        const int ci = args.indexOf ("--cam");
        if (ci >= 0 && ci + 1 < args.size())
        {
            auto v = juce::StringArray::fromTokens (args[ci + 1], ",", "");
            if (v.size() >= 3) { view->yaw = v[0].getFloatValue(); view->pitch = v[1].getFloatValue(); view->dist = v[2].getFloatValue(); }
        }
        if (args.contains ("--follow")) { view->focusIdx = 1; view->resetCamera(); }
        const int fi = args.indexOf ("--focus");
        if (fi >= 0 && fi + 1 < args.size()) { view->focusIdx = juce::jlimit (0, 3, args[fi + 1].getIntValue()); view->resetCamera(); }
        const int ti = args.indexOf ("--time");
        if (ti >= 0 && ti + 1 < args.size()) { view->simTime = args[ti + 1].getDoubleValue(); view->paused = true; }
        if (shooting) view->clockOffset = view->simTime - juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (shotPath.isNotEmpty() && ! shotUi) { view->showHud = false; panelWidth = 0; }

        for (auto& f : watched()) stamps.set (f.getFullPathName(), f.getLastModificationTime().toMilliseconds());
        view->status = "materials: OK";
        vblank = std::make_unique<juce::VBlankAttachment> (this, [this] (double t) { frame (t); });
        startTimer (400);
    }

    int panelWidth = 340;

    void resized() override
    {
        auto r = getLocalBounds();
        panel->setBounds (r.removeFromRight (panelWidth));
        panel->setVisible (panelWidth > 0);
        view->setBounds (r);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::F5Key) { rebuildMaterials (true); return true; }
        if (k == juce::KeyPress::spaceKey) { view->paused = ! view->paused; return true; }
        if (k.getTextCharacter() == 's' || k.getTextCharacter() == 'S') { saveShot ({}); return true; }
        if (k.getTextCharacter() == 'h' || k.getTextCharacter() == 'H') { view->showHud = ! view->showHud; return true; }
        // фокус камеры: F / Tab — следующее тело, Shift+Tab — предыдущее, 1…4 — сразу; клик по телу — тоже
        if (k.getTextCharacter() == 'f' || k.getTextCharacter() == 'F' || k == juce::KeyPress::tabKey)
        {
            view->setFocus (view->focusIdx + (k.getModifiers().isShiftDown() ? -1 : 1));
            return true;
        }
        if (k.getTextCharacter() >= '1' && k.getTextCharacter() <= '4') { view->setFocus (k.getTextCharacter() - '1'); return true; }
        return false;
    }

private:
    void frame (double t)
    {
        const double dt = lastT > 0 ? juce::jlimit (0.0, 0.1, t - lastT) : 0.0;
        lastT = t;
        view->tick (dt);
        if (shotPath.isNotEmpty() && ++shotFrames == (shotUi ? 150 : 10)) // окно — после ~2 с, чтобы fps успел посчитаться
        {
            if (shotUi)
            {
                juce::File f (shotPath);
                f.deleteFile();
                juce::FileOutputStream out (f);
                juce::PNGImageFormat png;
                if (out.openedOk()) png.writeImageToStream (createComponentSnapshot (getLocalBounds()), out);
            }
            else
                saveShot (juce::File (shotPath));
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }
    }

    void saveShot (juce::File f)
    {
        if (f == juce::File())
        {
            auto dir = juce::File::getSpecialLocation (juce::File::userPicturesDirectory).getChildFile ("EngravingLab");
            dir.createDirectory();
            f = dir.getChildFile ("shot-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S") + ".png");
        }
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat png;
        if (out.openedOk()) png.writeImageToStream (view->frameImage(), out);
        view->status = "saved " + f.getFileName();
    }

    static juce::Array<juce::File> matSources()
    {
        return juce::File (LAB_MAT_SRC).findChildFiles (juce::File::findFiles, false, "*.mat");
    }
    static juce::Array<juce::File> watched() // .mat и общие .glsl
    {
        return juce::File (LAB_MAT_SRC).findChildFiles (juce::File::findFiles, false, "*.mat;*.glsl");
    }

    void timerCallback() override
    {
        if (dirty) { dirty = false; saveLook (look); }
        bool changed = false;
        for (auto& f : watched())
        {
            const auto t = f.getLastModificationTime().toMilliseconds();
            if (stamps[f.getFullPathName()] != t) { stamps.set (f.getFullPathName(), t); changed = true; }
        }
        if (changed) rebuildMaterials (false);
    }

    // matc для всех .mat → перечитать; ошибка — текст поверх кадра, старые материалы остаются
    void rebuildMaterials (bool manual)
    {
        juce::String log;
        bool ok = true;
        for (auto& f : matSources())
        {
            juce::StringArray cmd { LAB_MATC, "-p", "desktop" };
            cmd.addTokens (LAB_MAT_API, " ", "");
            cmd.add ("-o");
            cmd.add (juce::File (LAB_MAT_OUT).getChildFile (f.getFileNameWithoutExtension() + ".filamat").getFullPathName());
            cmd.add (f.getFullPathName());
            juce::ChildProcess p;
            if (! p.start (cmd)) { ok = false; log << "cannot run matc\n"; break; }
            const auto out = p.readAllProcessOutput();
            if (p.getExitCode() != 0) { ok = false; log << f.getFileName() << ":\n" << out.trim() << "\n"; }
        }
        juce::String err;
        if (ok && ! view->lab().reloadMaterials (err)) { ok = false; log << err; }
        view->error = ok ? juce::String() : log.trim();
        view->status = ok ? "materials: reloaded " + juce::Time::getCurrentTime().formatted ("%H:%M:%S")
                          : "materials: ERROR";
        std::fprintf (stderr, "[lab] %s%s\n", view->status.toRawUTF8(), ok ? "" : ("\n" + log).toRawUTF8());
        juce::ignoreUnused (manual);
    }

    EngraveLook look;
    std::unique_ptr<LabView> view;
    std::unique_ptr<DevPanel> panel;
    std::unique_ptr<juce::VBlankAttachment> vblank;
    juce::HashMap<juce::String, juce::int64> stamps;
    bool dirty = false;
    double lastT = 0;
    juce::String shotPath;
    bool shotUi = false;
    int shotFrames = 0;
};

class LabApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Engraving Lab"; }
    const juce::String getApplicationVersion() override { return "0.1"; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String& cmd) override
    {
        auto args = juce::StringArray::fromTokens (cmd, true);
        int w = 1500, h = 860;
        const int zi = args.indexOf ("--size");
        if (zi >= 0 && zi + 1 < args.size())
        {
            auto v = juce::StringArray::fromTokens (args[zi + 1], "x", "");
            if (v.size() == 2) { w = v[0].getIntValue(); h = v[1].getIntValue(); }
        }
        window = std::make_unique<Window> (args, w, h);
    }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window : juce::DocumentWindow
    {
        Window (const juce::StringArray& args, int w, int h)
            : juce::DocumentWindow ("Engraving Lab", juce::Colour (0xff1c1a17), juce::DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* c = new LabContent (args);
            c->setSize (w, h);
            setContentOwned (c, true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            c->grabKeyboardFocus();
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (LabApp)
