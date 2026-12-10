#pragma once

// 3Body MIDI: выбор системы. SystemButton — кнопка слева сверху (схемка и имя текущей системы); SystemPicker —
// меню поверх сцены: карточки всех систем со схемками их орбит, разделы, крестик справа сверху (или Esc).
// Схемка — настоящая траектория: система коротко просчитывается тем же движком и рисуется видом сверху.

#include "MidiProcessor.h"
#include "core/Simulation.h"
#include "core/Scenarios.h"
#include "ui/Theme.h"
#if THREEBODY_FILAMENT
 #include "ui3d/Celestial.h"
#endif

namespace sysui {

struct Glyph
{
    struct Track { juce::Path path; juce::Colour colour; juce::Point<float> head; float dot = 2.0f; bool star = false; };
    std::vector<Track> tracks; // в единичном квадрате 0…1
    bool ready = false;
};

// траектории системы в единичном квадрате (считается один раз на сценарий)
inline const Glyph& glyph (int scenario)
{
    static std::array<Glyph, (size_t) tb::kNumScenarios> cache;
    auto& gl = cache[(size_t) juce::jlimit (0, tb::kNumScenarios - 1, scenario)];
    if (gl.ready) return gl;
    gl.ready = true;

    tb::Simulation sim;
    sim.setSystem (tb::buildScenario ((tb::Scenario) scenario, false, 1, true));
    const int n = sim.system().count;
    if (n <= 0) return gl;

    // центр масс и размер системы
    auto centre = [&]
    {
        tb::Vec3 c; double m = 0;
        for (int i = 0; i < n; ++i) { c += sim.system()[i].position * sim.system()[i].mass; m += sim.system()[i].mass; }
        return m > 0 ? c * (1.0 / m) : c;
    };
    const tb::Vec3 c0 = centre();
    double extent = 1e-6;
    std::vector<double> need ((size_t) n), gone ((size_t) n, 0.0);
    for (int i = 0; i < n; ++i)
    {
        const auto d = sim.system()[i].position - c0;
        const double r = std::sqrt (d.x * d.x + d.y * d.y + d.z * d.z);
        extent = std::max (extent, r);
        need[(size_t) i] = 6.6 * r; // чуть больше одного оборота вокруг центра
    }
    std::vector<std::vector<tb::Vec3>> pts ((size_t) n);
    std::vector<tb::Vec3> last ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        last[(size_t) i] = sim.system()[i].position;
        pts[(size_t) i].push_back (last[(size_t) i]);
    }
    const double dt = tb::SimConstants::dt;
    const double ts = std::max (1e-9, sim.system().timeScale);
    const int loopSteps = sim.system().loopPeriod > 0 ? (int) std::ceil (sim.system().loopPeriod / (dt * ts)) : 0;
    const int maxSteps = loopSteps > 0 ? std::min (loopSteps, 200000) : 60000;
    const double sample = extent / 90.0;
    for (int s = 0; s < maxSteps; ++s)
    {
        sim.step (dt);
        bool done = loopSteps == 0;
        for (int i = 0; i < n; ++i)
        {
            const auto p = sim.system()[i].position;
            const auto d = p - last[(size_t) i];
            const double l = std::sqrt (d.x * d.x + d.y * d.y + d.z * d.z);
            if (l >= sample && pts[(size_t) i].size() < 900)
            {
                gone[(size_t) i] += l;
                last[(size_t) i] = p;
                pts[(size_t) i].push_back (p);
            }
            if (! sim.system()[i].pinned && need[(size_t) i] > sample * 4 && gone[(size_t) i] < need[(size_t) i]) done = false;
        }
        if (done && s > 200) break;
    }

    // вид на плоскость орбит: из трёх осей отбрасывается та, вдоль которой система тоньше всего
    tb::Vec3 lo = pts[0][0], hi = pts[0][0];
    for (const auto& v : pts)
        for (const auto& p : v)
        {
            lo = { std::min (lo.x, p.x), std::min (lo.y, p.y), std::min (lo.z, p.z) };
            hi = { std::max (hi.x, p.x), std::max (hi.y, p.y), std::max (hi.z, p.z) };
        }
    const double ex = hi.x - lo.x, ey = hi.y - lo.y, ez = hi.z - lo.z;
    const int drop = ey <= ex && ey <= ez ? 1 : (ez <= ex ? 2 : 0);
    auto flat = [drop] (const tb::Vec3& p)
    {
        return drop == 1 ? juce::Point<float> ((float) p.x, (float) p.z)
             : drop == 2 ? juce::Point<float> ((float) p.x, (float) -p.y) : juce::Point<float> ((float) p.z, (float) -p.y);
    };
    // вписать в квадрат с полями
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const auto& v : pts)
        for (const auto& p3 : v)
        {
            const auto p = flat (p3);
            x0 = juce::jmin (x0, p.x); y0 = juce::jmin (y0, p.y); x1 = juce::jmax (x1, p.x); y1 = juce::jmax (y1, p.y);
        }
    const juce::Rectangle<float> box (x0, y0, x1 - x0, y1 - y0);
    const float side = juce::jmax (box.getWidth(), box.getHeight(), 1e-4f);
    const float k = 0.78f / side;
    auto fit = [&] (const tb::Vec3& p3)
    {
        const auto p = flat (p3);
        return juce::Point<float> (0.5f + (p.x - box.getCentreX()) * k, 0.5f + (p.y - box.getCentreY()) * k);
    };
    double maxMass = 1e-9;
    for (int i = 0; i < n; ++i) maxMass = std::max (maxMass, sim.system()[i].mass);
    for (int i = 0; i < n; ++i)
    {
        const auto& b = sim.system()[i];
        Glyph::Track t;
        t.colour = juce::Colour::fromFloatRGBA (b.color[0], b.color[1], b.color[2], 1.0f);
        t.star = b.star || b.pinned;
        t.dot = 1.6f + 2.4f * (float) std::cbrt (b.mass / maxMass);
        const auto& v = pts[(size_t) i];
        for (size_t q = 0; q < v.size(); ++q)
        {
            const auto p = fit (v[q]);
            if (q == 0) t.path.startNewSubPath (p); else t.path.lineTo (p);
        }
        t.head = fit (v.front());
        gl.tracks.push_back (std::move (t));
    }
    return gl;
}

inline void drawGlyph (juce::Graphics& g, int scenario, juce::Rectangle<float> area, float alpha, float stroke)
{
    const auto& gl = glyph (scenario);
    const float s = juce::jmin (area.getWidth(), area.getHeight());
    const auto sq = juce::Rectangle<float> (s, s).withCentre (area.getCentre());
    const auto tf = juce::AffineTransform::scale (s).translated (sq.getX(), sq.getY());
    for (const auto& t : gl.tracks)
    {
        // цвет тела — приглушённо, к общему холодному тону интерфейса
        const auto col = t.colour.interpolatedWith (juce::Colour (0xffbcd0ff), 0.35f);
        g.setColour (col.withAlpha (0.78f * alpha));
        auto path = t.path; // толщина линии — в пикселях экрана, поэтому сначала перенос, потом обводка
        path.applyTransform (tf);
        g.strokePath (path, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    for (const auto& t : gl.tracks)
    {
        const auto p = t.head.transformedBy (tf);
        const float r = t.dot * s / 96.0f * (t.star ? 1.25f : 1.0f);
        const auto col = t.colour.interpolatedWith (juce::Colours::white, 0.35f);
        if (t.star)
        {
            juce::ColourGradient halo (col.withAlpha (0.55f * alpha), p.x, p.y, col.withAlpha (0.0f), p.x + r * 3.2f, p.y, true);
            g.setGradientFill (halo);
            g.fillEllipse (p.x - r * 3.2f, p.y - r * 3.2f, r * 6.4f, r * 6.4f);
        }
        g.setColour (col.withAlpha (alpha));
        g.fillEllipse (p.x - r, p.y - r, r * 2, r * 2);
    }
}

} // namespace sysui

// ── кнопка слева сверху: текущая система ─────────────────────────────────────────────────────────────────────────────
class SystemButton : public juce::Component, private juce::Timer
{
public:
    explicit SystemButton (ThreeBodyMidiProcessor& p) : processor (p)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        startTimerHz (5);
    }
    ~SystemButton() override { stopTimer(); }

    std::function<void()> onClick;

    int idealWidth() const
    {
        const juce::String name (tb::scenarioLabel (processor.getConfig().scenario));
        return juce::roundToInt (52.0f + juce::GlyphArrangement::getStringWidth (theme::font (15.0f, theme::Weight::Bold, 0.04f), name) + 34.0f);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        juce::ColourGradient fill (juce::Colour (hover ? 0xff26365f : 0xff16203c).withAlpha (hover ? 0.92f : 0.72f), 0.0f, 0.0f,
                                   juce::Colour (hover ? 0xff16213f : 0xff0b1226).withAlpha (hover ? 0.92f : 0.72f), 0.0f, (float) getHeight(), false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (r, 14.0f);
        const int sc = (int) processor.getConfig().scenario;
        sysui::drawGlyph (g, sc, juce::Rectangle<float> (8.0f, 5.0f, 36.0f, (float) getHeight() - 10.0f), 1.0f, 1.0f);
        g.setColour (theme::dim);
        g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.22f));
        g.drawText ("SYSTEM", 52, 6, getWidth() - 80, 12, juce::Justification::centredLeft);
        g.setColour (theme::text);
        g.setFont (theme::font (15.0f, theme::Weight::Bold, 0.04f));
        g.drawText (tb::scenarioLabel ((tb::Scenario) sc), 52, 18, getWidth() - 76, 20, juce::Justification::centredLeft);
        // шеврон «раскрыть»
        juce::Path ch;
        const float cx = (float) getWidth() - 18.0f, cy = (float) getHeight() * 0.5f;
        ch.startNewSubPath (cx - 4.0f, cy - 2.0f); ch.lineTo (cx, cy + 2.5f); ch.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (theme::text.withAlpha (hover ? 1.0f : 0.6f));
        g.strokePath (ch, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }

    std::function<void()> onSystemChanged; // сменилась система — редактор подгоняет ширину кнопки

private:
    void timerCallback() override
    {
        const int sc = (int) processor.getConfig().scenario;
        if (sc != shown) { shown = sc; if (onSystemChanged) onSystemChanged(); repaint(); }
    }

    ThreeBodyMidiProcessor& processor;
    int shown = -1;
    bool hover = false;
};

// ── меню поверх сцены ────────────────────────────────────────────────────────────────────────────────────────────────
class SystemPicker : public juce::Component, private juce::Timer
{
public:
    explicit SystemPicker (ThreeBodyMidiProcessor& p) : processor (p), grid (*this)
    {
        setWantsKeyboardFocus (true);
        view.setViewedComponent (&grid, false);
        view.setScrollBarsShown (true, false);
        view.setScrollBarThickness (8);
        addAndMakeVisible (view);
        setVisible (false);
    }

    std::function<void (int)> onChoose;
    std::function<void (bool)> onOpenChanged; // меню открыто / закрыто — редактор прячет нижнюю панель

    void open()
    {
        rebuild();
        startTimerHz (30);
        if (onOpenChanged) onOpenChanged (true);
        setVisible (true);
        setAlpha (0.0f);
        toFront (true);
        juce::Desktop::getInstance().getAnimator().fadeIn (this, 160);
        grabKeyboardFocus();
    }

    void close()
    {
        juce::Desktop::getInstance().getAnimator().fadeOut (this, 140);
        stopTimer();
        if (onOpenChanged) onOpenChanged (false);
    }

    void paint (juce::Graphics& g) override
    {
        // сцена едва просвечивает: меню — «вместо» вьюпорта
        g.fillAll (juce::Colour (0xff060914).withAlpha (0.95f));
        g.setColour (theme::text);
        g.setFont (theme::font (20.0f, theme::Weight::Bold, 0.16f));
        g.drawText ("SELECT SYSTEM", kPad, 18, 400, 26, juce::Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::font (12.0f, theme::Weight::Medium, 0.06f));
        g.drawText (juce::String (tb::kNumScenarios) + " systems  " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + "  orbit diagrams, top view",
                    kPad + 230, 22, 400, 20, juce::Justification::centredLeft);
        // крестик
        const auto c = closeArea().toFloat();
        g.setColour (juce::Colour (closeHover ? 0xff2a3b68 : 0xff18223f));
        g.fillEllipse (c);
        g.setColour (theme::text.withAlpha (closeHover ? 1.0f : 0.75f));
        const auto x = c.reduced (11.0f);
        g.drawLine (x.getX(), x.getY(), x.getRight(), x.getBottom(), 1.5f);
        g.drawLine (x.getRight(), x.getY(), x.getX(), x.getBottom(), 1.5f);
    }

    void resized() override
    {
        view.setBounds (0, kTop, getWidth(), getHeight() - kTop);
        layout();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool h = closeArea().contains (e.getPosition());
        if (h != closeHover) { closeHover = h; repaint(); }
        setMouseCursor (h ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (closeArea().contains (e.getPosition())) close(); }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { close(); return true; }
        return false;
    }

private:
    void timerCallback() override { grid.repaint(); } // лёгкая пульсация выбранной карточки

    static constexpr int kPad = 28, kTop = 62, kCardW = 148, kCardH = 132, kGap = 10, kHead = 34;

    struct Card { int scenario = 0; juce::Rectangle<int> area; };
    struct Head { juce::String text; juce::Rectangle<int> area; };
    struct Section { juce::String title; std::vector<int> items; };

    juce::Rectangle<int> closeArea() const { return { getWidth() - kPad - 34, 14, 34, 34 }; }

    struct Grid : juce::Component
    {
        explicit Grid (SystemPicker& o) : owner (o) {}
        void paint (juce::Graphics& g) override
        {
            const int current = (int) owner.processor.getConfig().scenario;
            for (const auto& h : owner.heads)
            {
                g.setColour (theme::accent.interpolatedWith (theme::text, 0.3f));
                g.setFont (theme::font (11.5f, theme::Weight::Bold, 0.22f));
                g.drawText (h.text, h.area, juce::Justification::centredLeft);
            }
            const auto clip = g.getClipBounds();
            for (size_t i = 0; i < owner.cards.size(); ++i)
            {
                const auto& c = owner.cards[i];
                if (! c.area.intersects (clip)) continue;
                const bool on = c.scenario == current, hover = (int) i == hoverCard;
                const auto r = c.area.toFloat().reduced (0.5f);
                const auto green = juce::Colour (0xff4fe3a0);
                // только заливки, без рамок. Выбранная — два оттенка зелёного, которые медленно переливаются
                // (градиент поворачивается и «дышит»); под курсором плашка просто светлеет.
                if (on)
                {
                    const float t = (float) (juce::Time::getMillisecondCounterHiRes() * 0.001);
                    const float pulse = 0.5f + 0.5f * std::sin (t * 2.4f);
                    const float ang = t * 0.9f;
                    const auto cc = r.getCentre();
                    const float rad = r.getWidth() * 0.75f;
                    const juce::Point<float> p1 (cc.x + std::cos (ang) * rad, cc.y + std::sin (ang) * rad), p2 (cc.x - std::cos (ang) * rad, cc.y - std::sin (ang) * rad);
                    juce::ColourGradient glow (green.withAlpha (0.10f + 0.08f * pulse), cc.x, cc.y, green.withAlpha (0.0f), cc.x + r.getWidth() * 0.78f, cc.y, true);
                    g.setGradientFill (glow);
                    g.fillRoundedRectangle (r.expanded (10.0f), 20.0f);
                    juce::ColourGradient fill (juce::Colour (0xff38e0a8).withAlpha (0.46f + 0.10f * pulse), p1, juce::Colour (0xff0f7f86).withAlpha (0.30f), p2, false);
                    fill.addColour (0.5, juce::Colour (0xff1fb890).withAlpha (0.30f + 0.08f * pulse));
                    g.setGradientFill (fill);
                    g.fillRoundedRectangle (r, 14.0f);
                }
                else
                {
                    juce::ColourGradient fill (juce::Colour (hover ? 0xff26365f : 0xff131c36).withAlpha (hover ? 0.95f : 0.70f), r.getX(), r.getY(),
                                               juce::Colour (hover ? 0xff16213f : 0xff0b1226).withAlpha (hover ? 0.95f : 0.70f), r.getX(), r.getBottom(), false);
                    g.setGradientFill (fill);
                    g.fillRoundedRectangle (r, 14.0f);
                }
                sysui::drawGlyph (g, c.scenario, r.withTrimmedBottom (30.0f).reduced (6.0f), hover || on ? 1.0f : 0.85f, 1.15f);
                g.setColour (on ? green.interpolatedWith (juce::Colours::white, 0.6f) : theme::text.withAlpha (hover ? 1.0f : 0.8f));
                g.setFont (theme::font (12.5f, theme::Weight::Bold, 0.02f));
                g.drawFittedText (tb::scenarioLabel ((tb::Scenario) c.scenario), c.area.withTop (c.area.getBottom() - 32).reduced (8, 2),
                                  juce::Justification::centred, 2, 0.85f);
            }
        }
        void mouseMove (const juce::MouseEvent& e) override
        {
            int h = -1;
            for (size_t i = 0; i < owner.cards.size(); ++i) if (owner.cards[i].area.contains (e.getPosition())) h = (int) i;
            if (h != hoverCard) { hoverCard = h; repaint(); }
            setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
        void mouseExit (const juce::MouseEvent&) override { hoverCard = -1; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mouseWasDraggedSinceMouseDown()) return;
            for (const auto& c : owner.cards)
                if (c.area.contains (e.getPosition()))
                {
                    if (owner.onChoose) owner.onChoose (c.scenario);
                    owner.close();
                    return;
                }
        }
        SystemPicker& owner;
        int hoverCard = -1;
    };

    // разделы: списки Planets и Math (их раскладывает dev-панель Scene), дальше — остальные по старым разделам
    void rebuild()
    {
        sections.clear();
        std::vector<bool> listed ((size_t) tb::kNumScenarios, false);
#if THREEBODY_FILAMENT
        const auto& vis = celestial::Visuals::get();
        for (const auto& [title, l] : { std::pair { "PLANETS", &vis.planets }, std::pair { "MATH", &vis.math } })
        {
            Section s { title, {} };
            for (const int i : *l)
                if (i >= 0 && i < tb::kNumScenarios && ! listed[(size_t) i]) { s.items.push_back (i); listed[(size_t) i] = true; }
            if (! s.items.empty()) sections.push_back (std::move (s));
        }
#endif
        const std::pair<int, const char*> groups[] { { 0, "CLASSIC" }, { tb::kFirstFigure, "THREE-BODY FIGURES" }, { tb::kFirstMusic, "MUSIC SYSTEMS" },
                                                     { tb::kFirstBetween, "BETWEEN STARS" }, { tb::kFirstCosmic, "COSMIC FIGURES" } };
        for (size_t q = 0; q < std::size (groups); ++q)
        {
            Section s { groups[q].second, {} };
            const int end = q + 1 < std::size (groups) ? groups[q + 1].first : tb::kNumScenarios;
            for (int i = groups[q].first; i < end; ++i) if (! listed[(size_t) i]) s.items.push_back (i);
            if (! s.items.empty()) sections.push_back (std::move (s));
        }
        layout();
    }

    void layout()
    {
        cards.clear();
        heads.clear();
        const int w = juce::jmax (kCardW + 2 * kPad, getWidth() - 8);
        const int cols = juce::jmax (1, (w - 2 * kPad + kGap) / (kCardW + kGap));
        int y = 6;
        for (const auto& s : sections)
        {
            heads.push_back ({ s.title, { kPad, y, w - 2 * kPad, kHead - 8 } });
            y += kHead;
            for (size_t i = 0; i < s.items.size(); ++i)
            {
                const int col = (int) i % cols, row = (int) i / cols;
                cards.push_back ({ s.items[i], { kPad + col * (kCardW + kGap), y + row * (kCardH + kGap), kCardW, kCardH } });
            }
            y += (((int) s.items.size() + cols - 1) / cols) * (kCardH + kGap) + 10;
        }
        grid.setSize (w, y + 16);
        grid.repaint();
    }

    ThreeBodyMidiProcessor& processor;
    std::vector<Section> sections;
    std::vector<Card> cards;
    std::vector<Head> heads;
    Grid grid;
    juce::Viewport view;
    bool closeHover = false;
};
