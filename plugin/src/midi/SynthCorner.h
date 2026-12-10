#pragma once

// 3Body MIDI: блок синта выделенного извлекателя — колонка у правого края окна, под значками вида, над нижней панелью
// (нижняя панель и транспорт при этом не двигаются).
// Слева — выбор синта (цветная квадратная иконка, по клику — список). Дальше десять крутилок; над каждой — дуга из
// пяти значков «от чего в полёте зависит эта ручка»: скорость, расстояние до носителя, повороты, положение
// слева-справа, фаза на орбите. Значков можно включить несколько; у привязанной ручки вокруг дуги значения появляется
// вторая дуга с бегущим огоньком.
// Крутилки и привязки — пока макет: живут только в окне, на звук не влияют. Выбор синта — настоящий.

#include "MidiProcessor.h"
#include "FieldWidgets.h"
#if THREEBODY_SOUND
 #include "SoundBank.h"
#endif
#include "ui/Theme.h"

class SynthCorner : public juce::Component, private juce::Timer
{
public:
    explicit SynthCorner (ThreeBodyMidiProcessor& p) : processor (p)
    {
        setVisible (false);
        startTimerHz (30);
    }
    ~SynthCorner() override { stopTimer(); }

    static constexpr int kW = 236;
    void setFooterHeight (int h) { footerH = h; }
    // место колонки задаёт редактор; появляется и уходит она сама — выезжает справа и проявляется
    void setTarget (juce::Rectangle<int> r)
    {
        target = r;
        if (isVisible() && ! hiding && ! juce::Desktop::getInstance().getAnimator().isAnimating (this)) setBounds (r);
    } // нижняя часть колонки (на высоту нижней панели): тумблеры и график полёта
    std::function<void()> onShownChanged;  // блок появился / исчез — редактор переставляет панель и транспорт
    std::function<void()> onSynthChanged;  // выбран другой синт — панель перестраивает карточку
    void setSuppressed (bool s) { suppressed = s; refresh(); } // поверх открыто меню систем
    bool wanted() const { return want; }

    void paint (juce::Graphics& g) override
    {
        // подложка — как у нижней панели: тёмная плашка без рамки
        juce::ColourGradient fill (juce::Colour (0xff111930).withAlpha (0.90f), 0.0f, 0.0f, juce::Colour (0xff0a0f1f).withAlpha (0.94f), 0.0f, (float) getHeight(), false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 14.0f);

        // заголовок; справа — подсказка, к чему привязывает значок под курсором
        g.setColour (tint.withAlpha (0.9f));
        g.fillRoundedRectangle (14.0f, 13.0f, 3.0f, 9.0f, 1.5f);
        g.setColour (theme::text.withAlpha (0.85f));
        g.setFont (theme::font (10.5f, theme::Weight::Bold, 0.22f));
        g.drawText ("SYNTH", 23, 9, 60, 16, juce::Justification::centredLeft);
        {
            static const char* const names[] { "speed", "distance to carrier", "turns", "left-right position", "orbit phase" };
            g.setFont (theme::font (10.0f, theme::Weight::Medium, 0.04f));
            g.setColour (hoverSource >= 0 ? green() : theme::dim.withAlpha (0.7f));
            g.drawText (hoverSource >= 0 ? juce::String ("follows ") + names[hoverSource] : juce::String ("icons: follow the flight"),
                        80, 9, getWidth() - 92, 16, juce::Justification::centredRight);
        }

        // выбор синта: иконка и название в строку
        {
            const auto pk = pickArea();
            g.setColour (juce::Colour (pickHover ? 0xff26365f : 0xff161f3c).withAlpha (0.9f));
            g.fillRoundedRectangle (pk, 12.0f);
            const float sz = pk.getHeight() - 14.0f;
            const juce::Rectangle<float> icon (pk.getX() + 8.0f, pk.getY() + 7.0f, sz, sz);
            SynthMock::drawSynthIcon (g, icon, synth);
            g.setColour (theme::text);
            g.setFont (theme::font (13.5f, theme::Weight::Bold, 0.02f));
            g.drawText (SynthMock::synthName (synth), juce::Rectangle<float> (icon.getRight() + 12.0f, pk.getY() + 9.0f, 120.0f, 18.0f), juce::Justification::centredLeft, false);
            g.setColour (theme::dim);
            g.setFont (theme::font (9.5f, theme::Weight::Medium, 0.1f));
            g.drawText (bodyName.toUpperCase(), juce::Rectangle<float> (icon.getRight() + 12.0f, pk.getY() + 28.0f, 120.0f, 12.0f), juce::Justification::centredLeft, false);
            juce::Path ch;
            const float cx = pk.getRight() - 16.0f, cy = pk.getCentreY();
            ch.startNewSubPath (cx - 4.0f, cy - 2.0f); ch.lineTo (cx, cy + 2.0f); ch.lineTo (cx + 4.0f, cy - 2.0f);
            g.setColour (theme::text.withAlpha (pickHover ? 1.0f : 0.55f));
            g.strokePath (ch, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        static const char* const names[] { "REVERB", "DELAY", "TREMOLO", "MOVEMENT", "DRIVE", "CHORUS", "ATTACK", "RELEASE", "CUTOFF", "WIDTH" };
        const float t = (float) (juce::Time::getMillisecondCounterHiRes() * 0.001);
        for (int k = 0; k < kKnobs; ++k)
        {
            const auto c = knobCentre (k);
            // появление: ручки всплывают по очереди, сверху вниз
            const float ap = juce::jlimit (0.0f, 1.0f, (shownFor - 0.10f - 0.035f * (float) k) / 0.26f), ae = ap * ap * (3.0f - 2.0f * ap);
            const FadeScope fade (g, ae, 10.0f);
            const float R = kR, a0 = -2.36f, a1 = 2.36f, v = st().value[(size_t) k];
            const bool hasLed = k < 6, on = ! hasLed || st().on[(size_t) k];
            const auto arcCol = (on ? tint : theme::dim).withMultipliedSaturation (0.8f);
            const unsigned links = st().links[(size_t) k];

            // значки привязок — дугой над ручкой
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
            {
                const auto p = sourcePos (k, sIdx);
                const bool sel = (links >> sIdx) & 1u, hot = hoverKnob == k && hoverSource == sIdx;
                if (sel)
                {
                    g.setColour (green().withAlpha (0.20f));
                    g.fillEllipse (p.x - 9.0f, p.y - 9.0f, 18.0f, 18.0f);
                }
                else if (hot)
                {
                    g.setColour (juce::Colour (0xff2a3b68));
                    g.fillEllipse (p.x - 9.0f, p.y - 9.0f, 18.0f, 18.0f);
                }
                drawSource (g, sIdx, p, sel ? green() : theme::dim.withAlpha (hot ? 1.0f : on ? 0.55f : 0.3f));
            }

            // ручка: корпус, дуга значения, указатель
            juce::ColourGradient body (juce::Colour (0xff2c3963), c.x, c.y - R, juce::Colour (0xff10172c), c.x, c.y + R, false);
            g.setGradientFill (body);
            g.fillEllipse (c.x - R + 5.0f, c.y - R + 5.0f, (R - 5.0f) * 2, (R - 5.0f) * 2);
            juce::Path track, val;
            track.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a1, true);
            val.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a0 + (a1 - a0) * v, true);
            const juce::PathStrokeType pen (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour (juce::Colour (0xff25304f));
            g.strokePath (track, pen);
            g.setColour (arcCol.withAlpha (on ? 0.95f : 0.5f));
            g.strokePath (val, pen);
            const float a = a0 + (a1 - a0) * v;
            g.setColour (theme::text.withAlpha (on ? 0.95f : 0.5f));
            g.drawLine (c.x + std::sin (a) * (R * 0.25f), c.y - std::cos (a) * (R * 0.25f), c.x + std::sin (a) * (R * 0.6f), c.y - std::cos (a) * (R * 0.6f), 1.8f);

            // привязана к полёту: внешняя дуга — диапазон, по ней бегает огонёк
            if (links != 0 && on)
            {
                const float lo = juce::jmax (0.0f, v - 0.18f), hi = juce::jmin (1.0f, v + 0.18f);
                juce::Path range;
                range.addCentredArc (c.x, c.y, R + 4.5f, R + 4.5f, 0.0f, a0 + (a1 - a0) * lo, a0 + (a1 - a0) * hi, true);
                g.setColour (green().withAlpha (0.8f));
                g.strokePath (range, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                const float w = 0.5f + 0.5f * std::sin (t * (1.1f + 0.23f * (float) k) + (float) k);
                const float am = a0 + (a1 - a0) * (lo + (hi - lo) * w);
                const juce::Point<float> d (c.x + std::sin (am) * (R + 4.5f), c.y - std::cos (am) * (R + 4.5f));
                g.setColour (juce::Colours::white);
                g.fillEllipse (d.x - 2.2f, d.y - 2.2f, 4.4f, 4.4f);
            }

            // название; у эффектов перед ним — точка-выключатель (клик по названию)
            const auto label = ledOf (k);
            g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.14f));
            const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), names[k]);
            const float lx = label.getCentreX() - (tw + (hasLed ? 10.0f : 0.0f)) * 0.5f;
            if (hasLed)
            {
                g.setColour (on ? green() : juce::Colour (0xff34406a));
                g.fillEllipse (lx, label.getCentreY() - 2.5f, 5.0f, 5.0f);
            }
            g.setColour (theme::text.withAlpha (on ? 0.8f : 0.4f));
            g.drawText (names[k], juce::Rectangle<float> (lx + (hasLed ? 10.0f : 0.0f), label.getY(), tw + 4.0f, label.getHeight()), juce::Justification::centredLeft, false);
        }

        // ── низ колонки: три тумблера (макет) и живой график полёта тела ──
        static const char* const toggles[] { "MONO", "GLIDE", "SYNC" };
        for (int q = 0; q < kToggles; ++q)
        {
            const auto r = toggleArea (q);
            const bool on = st().toggle[(size_t) q];
            if (on)
            {
                juce::ColourGradient tf (juce::Colour (0xff38e0a8).withAlpha (0.50f), r.getX(), r.getY(), juce::Colour (0xff0f7f86).withAlpha (0.34f), r.getRight(), r.getBottom(), false);
                g.setGradientFill (tf);
            }
            else g.setColour (juce::Colour (hoverToggle == q ? 0xff2a3b68 : 0xff18223f));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (on ? green().interpolatedWith (juce::Colours::white, 0.8f) : theme::text.withAlpha (0.6f));
            g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.16f));
            g.drawText (toggles[q], r, juce::Justification::centred, false);
        }
        {
            // расстояние до центра сцены (зелёная линия) и скорость (синяя) за последние секунды — то, за чем
            // «следят» привязанные ручки
            const auto sc = scopeArea();
            juce::ColourGradient back (juce::Colour (0xff101a34), sc.getX(), sc.getY(), juce::Colour (0xff070b18), sc.getX(), sc.getBottom(), false);
            g.setGradientFill (back);
            g.fillRoundedRectangle (sc, 8.0f);
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.18f));
            g.setColour (theme::dim.withAlpha (0.8f));
            g.drawText ("FLIGHT", sc.reduced (8.0f, 5.0f).withHeight (10.0f), juce::Justification::centredLeft, false);
            g.setColour (green().withAlpha (0.9f));
            g.drawText ("distance", sc.reduced (8.0f, 5.0f).withHeight (10.0f).withTrimmedLeft (58.0f), juce::Justification::centredLeft, false);
            g.setColour (theme::accent.withAlpha (0.9f));
            g.drawText ("speed", sc.reduced (8.0f, 5.0f).withHeight (10.0f), juce::Justification::centredRight, false);
            const auto plot = sc.reduced (8.0f, 6.0f).withTrimmedTop (14.0f);
            for (int q = 1; q < 4; ++q)
            {
                g.setColour (theme::accent.withAlpha (0.10f));
                g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getY() + plot.getHeight() * (float) q / 4.0f, plot.getWidth(), 1.0f));
            }
            auto trace = [&] (const std::array<float, kHist>& h, juce::Colour col, float width)
            {
                float mx = 1e-6f;
                for (float v : h) mx = juce::jmax (mx, v);
                juce::Path pth;
                for (int q = 0; q < kHist; ++q)
                {
                    const float v = h[(size_t) ((histPos + q) % kHist)] / mx;
                    const float x = plot.getX() + plot.getWidth() * (float) q / (float) (kHist - 1), y = plot.getBottom() - v * plot.getHeight() * 0.94f;
                    if (q == 0) pth.startNewSubPath (x, y); else pth.lineTo (x, y);
                }
                g.setColour (col.withAlpha (0.16f));
                g.strokePath (pth, juce::PathStrokeType (width + 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (col);
                g.strokePath (pth, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            trace (histSpeed, theme::accent.withAlpha (0.85f), 1.0f);
            trace (histDist, green(), 1.4f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool ph = pickArea().contains (e.position);
        int hk = -1, hs = -1;
        for (int k = 0; k < kKnobs && hk < 0; ++k)
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
                if (sourcePos (k, sIdx).getDistanceFrom (e.position) < 9.5f) { hk = k; hs = sIdx; break; }
        bool hand = ph || hk >= 0;
        for (int k = 0; k < kKnobs; ++k) hand = hand || (k < 6 && ledOf (k).contains (e.position));
        int ht = -1;
        for (int q = 0; q < kToggles; ++q) if (toggleArea (q).contains (e.position)) ht = q;
        hand = hand || ht >= 0;
        pickHover = ph; hoverKnob = hk; hoverSource = hs; hoverToggle = ht;
        setMouseCursor (hand ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { pickHover = false; hoverKnob = hoverSource = hoverToggle = -1; }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = -1;
        if (pickArea().contains (e.position)) { showSynthMenu(); return; }
        for (int q = 0; q < kToggles; ++q) if (toggleArea (q).contains (e.position)) { st().toggle[(size_t) q] = ! st().toggle[(size_t) q]; return; }
        for (int k = 0; k < kKnobs; ++k)
        {
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
                if (sourcePos (k, sIdx).getDistanceFrom (e.position) < 9.5f) { st().links[(size_t) k] ^= 1u << sIdx; return; }
            if (k < 6 && ledOf (k).contains (e.position)) { st().on[(size_t) k] = ! st().on[(size_t) k]; return; }
            if (knobCentre (k).getDistanceFrom (e.position) < kR + 6.0f) { drag = k; start = st().value[(size_t) k]; return; }
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag >= 0) st().value[(size_t) drag] = juce::jlimit (0.0f, 1.0f, start - (float) e.getDistanceFromDragStartY() / 120.0f);
    }

private:
    static constexpr int kKnobs = 10, kSources = 5, kToggles = 3, kHist = 160;
    static constexpr float kR = 18.0f;
    static juce::Colour green() { return juce::Colour (0xff4fe3a0); }

    struct State
    {
        std::array<float, kKnobs> value { 0.35f, 0.25f, 0.0f, 0.5f, 0.15f, 0.3f, 0.1f, 0.45f, 0.7f, 0.6f };
        std::array<bool, kKnobs> on { true, true, false, true, false, true, true, true, true, true };
        std::array<unsigned, kKnobs> links { 0u, 2u, 0u, 1u, 0u, 0u, 0u, 0u, 5u, 8u }; // биты — источники
        std::array<bool, 3> toggle { false, true, false };
    };
    static State& st() { static State s; return s; }

    juce::Rectangle<float> pickArea() const { return { 10.0f, 32.0f, (float) getWidth() - 20.0f, 54.0f }; }
    juce::Point<float> knobCentre (int k) const // две колонки по пять
    {
        const float top = 92.0f, w = ((float) getWidth() - 16.0f) / 2.0f, h = ((float) (getHeight() - footerH) - top - 4.0f) / 5.0f;
        return { 8.0f + ((float) (k % 2) + 0.5f) * w, top + (float) (k / 2) * h + juce::jmin (46.0f, h * 0.56f) };
    }
    juce::Point<float> sourcePos (int k, int sIdx) const
    {
        const auto c = knobCentre (k);
        const float a = ((float) sIdx - 2.0f) * 0.54f; // веер над ручкой
        return { c.x + std::sin (a) * (kR + 17.0f), c.y - std::cos (a) * (kR + 17.0f) };
    }
    juce::Rectangle<float> toggleArea (int q) const
    {
        const float y = (float) (getHeight() - footerH) + 8.0f, w = ((float) getWidth() - 20.0f - 12.0f) / 3.0f;
        return { 10.0f + (float) q * (w + 6.0f), y, w, 20.0f };
    }
    juce::Rectangle<float> scopeArea() const
    {
        const float y = (float) (getHeight() - footerH) + 36.0f;
        return { 10.0f, y, (float) getWidth() - 20.0f, juce::jmax (30.0f, (float) getHeight() - y - 10.0f) };
    }
    juce::Rectangle<float> ledOf (int k) const // строка названия (у эффектов — с точкой-выключателем)
    {
        const auto c = knobCentre (k);
        return { c.x - 48.0f, c.y + kR + 5.0f, 96.0f, 12.0f };
    }

    // значки источников: скорость, расстояние до носителя, повороты, положение слева-справа, фаза на орбите
    static void drawSource (juce::Graphics& g, int sIdx, juce::Point<float> c, juce::Colour col)
    {
        g.setColour (col);
        const juce::PathStrokeType pen (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path p;
        switch (sIdx)
        {
            case 0: for (float dx : { -4.5f, 0.5f }) { p.startNewSubPath (c.x + dx, c.y - 4.0f); p.lineTo (c.x + dx + 3.5f, c.y); p.lineTo (c.x + dx, c.y + 4.0f); }
                    g.strokePath (p, pen); break;
            case 1: g.fillEllipse (c.x - 6.0f, c.y - 2.6f, 5.2f, 5.2f); g.drawLine (c.x - 0.5f, c.y, c.x + 3.5f, c.y, 1.2f);
                    g.fillEllipse (c.x + 3.5f, c.y - 1.5f, 3.0f, 3.0f); break;
            case 2: p.addCentredArc (c.x, c.y + 1.0f, 4.6f, 4.6f, 0.0f, -2.2f, 1.1f, true); g.strokePath (p, pen);
                    g.fillEllipse (c.x + 2.6f, c.y - 4.6f, 3.0f, 3.0f); break;
            case 3: g.drawLine (c.x - 6.0f, c.y, c.x + 6.0f, c.y, 1.2f);
                    p.startNewSubPath (c.x - 3.5f, c.y - 2.6f); p.lineTo (c.x - 6.0f, c.y); p.lineTo (c.x - 3.5f, c.y + 2.6f);
                    p.startNewSubPath (c.x + 3.5f, c.y - 2.6f); p.lineTo (c.x + 6.0f, c.y); p.lineTo (c.x + 3.5f, c.y + 2.6f);
                    g.strokePath (p, pen); break;
            default: g.drawEllipse (c.x - 6.0f, c.y - 3.6f, 12.0f, 7.2f, 1.2f); g.fillEllipse (c.x + 3.2f, c.y - 4.2f, 3.2f, 3.2f); break;
        }
    }

    void showSynthMenu()
    {
        juce::PopupMenu m;
        for (int t = 0; t < 2; ++t)
        {
            juce::Image img (juce::Image::ARGB, 44, 44, true);
            { juce::Graphics ig (img); SynthMock::drawSynthIcon (ig, { 2.0f, 2.0f, 40.0f, 40.0f }, t); }
            m.addItem (t + 1, SynthMock::synthName (t), true, t == synth, std::make_unique<juce::DrawableImage> (img));
        }
        juce::Component::SafePointer<SynthCorner> self (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (pickArea().toNearestInt()))
                             .withStandardItemHeight (34).withMinimumWidth (170),
                         [self] (int id)
                         {
                             if (self == nullptr || id <= 0 || id - 1 == self->synth) return;
#if THREEBODY_SOUND
                             self->processor.soundBank().setType (self->body, self->field, id - 1);
#endif
                             self->refresh();
                             if (self->onSynthChanged) self->onSynthChanged();
                         });
    }

    // чей синт показываем: выделенное тело — извлекатель; поле — как в карточке (выбранное или первый носитель)
    void refresh()
    {
        const auto& sys = processor.getBaseSystem();
        const int sel = processor.selectedBody();
        bool w = sel >= 0 && sel < sys.count && sys[sel].role == tb::Role::Extractor;
#if ! THREEBODY_SOUND
        w = false;
#endif
        if (w)
        {
            body = sel;
            bodyName = sys[sel].name;
            tint = juce::Colour::fromFloatRGBA (sys[sel].color[0], sys[sel].color[1], sys[sel].color[2], 1.0f);
#if THREEBODY_SOUND
            std::vector<int> fields;
            for (int c = 0; c < sys.count; ++c) if (sys[c].role == tb::Role::Carrier) fields.push_back (c);
            fields.push_back (SoundBank::kSpaceField);
            field = processor.getViewState().getProperty (juce::Identifier ("soundField" + juce::String (sel)), fields.front());
            if (std::find (fields.begin(), fields.end(), field) == fields.end()) field = fields.front();
            synth = processor.soundBank().typeOf (sel, field);
#endif
        }
        want = w;
        const bool show = w && ! suppressed;
        if (show != shownState)
        {
            shownState = show;
            auto& an = juce::Desktop::getInstance().getAnimator();
            if (show)
            {
                hiding = false;
                shownFor = 0.0f;
                setBounds (target.translated (28, 0));
                setAlpha (0.0f);
                setVisible (true);
                an.animateComponent (this, target, 1.0f, 280, false, 0.0, 0.3);
            }
            else if (isVisible())
            {
                hiding = true;
                an.animateComponent (this, target.translated (28, 0), 0.0f, 200, false, 0.3, 0.0);
            }
            if (onShownChanged) onShownChanged();
        }
    }

    void timerCallback() override
    {
        if (++tick % 6 == 0) refresh();
        if (hiding && ! juce::Desktop::getInstance().getAnimator().isAnimating (this)) { hiding = false; setVisible (false); }
        if (! isVisible()) return;
        shownFor += 1.0f / 30.0f;
        if (tick % 2 == 0 && body >= 0) // история полёта тела: расстояние до центра сцены и скорость
        {
            processor.copySnapshot (snap);
            if (body < snap.count)
            {
                const auto& b = snap.bodies[body];
                const float d = std::sqrt (b.x * b.x + b.y * b.y + b.z * b.z);
                const float v = havePrev ? std::sqrt ((b.x - px) * (b.x - px) + (b.y - py) * (b.y - py) + (b.z - pz) * (b.z - pz)) : 0.0f;
                px = b.x; py = b.y; pz = b.z; havePrev = true;
                histDist[(size_t) histPos] = d;
                histSpeed[(size_t) histPos] = histSpeed[(size_t) ((histPos + kHist - 1) % kHist)] * 0.6f + v * 0.4f; // слегка сгладить
                histPos = (histPos + 1) % kHist;
            }
        }
        repaint();
    }

    ThreeBodyMidiProcessor& processor;
    juce::String bodyName;
    juce::Colour tint { juce::Colours::white };
    int body = -1, field = 0, synth = 0, tick = 0;
    int drag = -1, hoverKnob = -1, hoverSource = -1;
    float start = 0.0f;
    bool pickHover = false, suppressed = false, want = false, havePrev = false, shownState = false, hiding = false;
    float shownFor = 10.0f;
    juce::Rectangle<int> target;
    int footerH = 0, hoverToggle = -1, histPos = 0;
    float px = 0, py = 0, pz = 0;
    SceneSnapshot snap;
    std::array<float, kHist> histDist {}, histSpeed {};
};
