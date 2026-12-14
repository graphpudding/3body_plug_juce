#pragma once

// 3Body MIDI: редакторы поля нот в карточке носителя.
//   KeysRow     — 12 клавиш от тоники: включённые — ноты лада (свой лад).
//   CurveEditor — кривая Безье Spacing: по горизонтали — кольцо от носителя к краю,
//                 по вертикали — расстояние; две ручки тянутся мышью, двойной клик — прямая.

#include <JuceHeader.h>
#include "core/Music.h"
#include "ui/Theme.h"
#include "MidiParams.h"

class KeysRow : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<void (std::uint16_t)> onChange;

    void set (std::uint16_t m, int rootNote, juce::Colour c)
    {
        if (m == mask && rootNote == root && c == colour) return;
        mask = m; root = rootNote; colour = c;
        repaint();
    }

    // Настоящая фортепианная октава C…B: семь белых клавиш, пять чёрных между ними. Нота лада включена — клавиша
    // светится цветом тела; тоника лада отмечена точкой. Бит k маски — нота (root + k) % 12.
    void paint (juce::Graphics& g) override
    {
        static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const auto isOn = [this] (int pc) { return ((mask >> (((pc - root) % 12 + 12) % 12)) & 1u) != 0; };
        for (int w = 0; w < 7; ++w)
        {
            const int pc = whitePc (w);
            const bool on = isOn (pc);
            const auto r = whiteArea (w).reduced (0.75f, 0.0f);
            // приглушённо, в тон космосу: «белые» — сине-серые, включённая нота — цвет тела без пересвета
            const auto lit = colour.withMultipliedSaturation (0.85f);
            juce::ColourGradient fill (on ? lit.withMultipliedBrightness (0.92f) : juce::Colour (0xff36446f), r.getX(), r.getY(),
                                       on ? lit.withMultipliedBrightness (0.55f) : juce::Colour (0xff1f294a), r.getX(), r.getBottom(), false);
            g.setGradientFill (fill);
            juce::Path key;
            key.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 3.0f, 3.0f, false, false, true, true);
            g.fillPath (key);
            g.setColour (on ? juce::Colour (0xff0b1020).withAlpha (0.85f) : juce::Colour (0xffaab6dc).withAlpha (0.7f));
            g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            g.drawText (names[pc], r.withTop (r.getBottom() - 13.0f), juce::Justification::centred, false);
            if (pc == ((root % 12) + 12) % 12) g.fillEllipse (r.getCentreX() - 2.0f, r.getBottom() - 19.0f, 4.0f, 4.0f);
        }
        for (int bk = 0; bk < 5; ++bk)
        {
            const int pc = blackPc (bk);
            const bool on = isOn (pc);
            const auto r = blackArea (bk);
            const auto lit = colour.withMultipliedSaturation (0.85f);
            juce::ColourGradient fill (on ? lit.withMultipliedBrightness (0.80f) : juce::Colour (0xff0d1326), r.getX(), r.getY(),
                                       on ? lit.withMultipliedBrightness (0.40f) : juce::Colour (0xff04060d), r.getX(), r.getBottom(), false);
            g.setGradientFill (fill);
            juce::Path key;
            key.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 2.5f, 2.5f, false, false, true, true);
            g.fillPath (key);
            if (pc == ((root % 12) + 12) % 12)
            {
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.fillEllipse (r.getCentreX() - 1.8f, r.getBottom() - 7.0f, 3.6f, 3.6f);
            }
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        int pc = -1;
        for (int bk = 0; bk < 5 && pc < 0; ++bk) if (blackArea (bk).contains (e.position)) pc = blackPc (bk);
        for (int w = 0; w < 7 && pc < 0; ++w) if (whiteArea (w).contains (e.position)) pc = whitePc (w);
        if (pc < 0) return;
        const int k = ((pc - root) % 12 + 12) % 12;
        const auto next = (std::uint16_t) (mask ^ (1u << k));
        if (next == 0) return; // последнюю ноту лада не выключить — пустого лада нет
        mask = next;
        repaint();
        if (onChange) onChange (mask);
    }

private:
    static int whitePc (int w) { static const int pcs[] { 0, 2, 4, 5, 7, 9, 11 }; return pcs[w]; }
    static int blackPc (int b) { static const int pcs[] { 1, 3, 6, 8, 10 }; return pcs[b]; }
    juce::Rectangle<float> whiteArea (int w) const
    {
        const float ww = (float) getWidth() / 7.0f;
        return { (float) w * ww, 0.0f, ww, (float) getHeight() };
    }
    juce::Rectangle<float> blackArea (int b) const
    {
        static const int after[] { 0, 1, 3, 4, 5 }; // чёрная клавиша — на стыке после этой белой
        const float ww = (float) getWidth() / 7.0f, bw = ww * 0.60f;
        return { (float) (after[b] + 1) * ww - bw * 0.5f, 0.0f, bw, (float) getHeight() * 0.60f };
    }
    std::uint16_t mask = 0;
    int root = 0;
    juce::Colour colour { juce::Colours::white };
};

class CurveEditor : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<void (const float*)> onChange;

    void set (const float* c, const tb::RingLayout& layout, juce::Colour col)
    {
        bool same = true;
        for (int k = 0; k < 4; ++k) same = same && std::abs (c[k] - curve[k]) < 1e-6f;
        if (same && ! dragging && layout.last == rings.last && layout.note[0] == rings.note[0] && layout.note[layout.last] == rings.note[rings.last]
            && col == colour)
            return;
        if (! dragging) for (int k = 0; k < 4; ++k) curve[k] = c[k];
        rings = layout;
        colour = col;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto box = area();
        // поле графика: мягкая заливка без рамки, линии колец — тонкие, к краям тают
        juce::ColourGradient back (juce::Colour (0xff101a34).withAlpha (0.75f), box.getX(), box.getY(), juce::Colour (0xff070b18).withAlpha (0.75f), box.getX(), box.getBottom(), false);
        g.setGradientFill (back);
        g.fillRoundedRectangle (box.expanded (4.0f), 6.0f);

        // кольца: горизонтальные линии на своих расстояниях, справа — нота кольца
        const double r0 = rings.edge[0], r1 = rings.edge[rings.last + 1];
        auto yOf = [&] (double r) { return box.getBottom() - (float) ((r - r0) / juce::jmax (1e-9, r1 - r0)) * box.getHeight(); };
        g.setFont (juce::FontOptions (8.5f));
        for (int k = 0; k <= rings.last + 1; ++k)
        {
            const float y = yOf (rings.edge[k]);
            juce::ColourGradient line (colour.withAlpha (0.0f), box.getX(), y, colour.withAlpha (0.0f), box.getRight(), y, false);
            line.addColour (0.5, colour.interpolatedWith (theme::accent, 0.5f).withAlpha (0.45f));
            g.setGradientFill (line);
            g.fillRect (juce::Rectangle<float> (box.getX(), y - 0.5f, box.getWidth(), 1.0f));
            if (k <= rings.last)
            {
                const float ym = 0.5f * (y + yOf (rings.edge[k + 1]));
                if (yOf (rings.edge[k]) - yOf (rings.edge[k + 1]) >= 7.0f)
                {
                    g.setColour (theme::dim);
                    g.drawText (mid::noteName (rings.note[k]), (int) box.getRight() + 6, (int) ym - 5, 26, 10, juce::Justification::centredLeft);
                }
            }
        }

        // кривая: свечение под ней и вокруг неё, тонкая яркая линия; ручки — ромбы на пунктирных тягах
        juce::Path p;
        const auto p0 = toPx (0, 0), p1 = toPx (curve[0], curve[1]), p2 = toPx (curve[2], curve[3]), p3 = toPx (1, 1);
        p.startNewSubPath (p0);
        p.cubicTo (p1, p2, p3);
        {
            juce::Path under = p;
            under.lineTo (box.getRight(), box.getBottom());
            under.closeSubPath();
            juce::ColourGradient glow (colour.withAlpha (0.22f), box.getX(), box.getY(), colour.withAlpha (0.0f), box.getX(), box.getBottom(), false);
            g.setGradientFill (glow);
            g.fillPath (under);
        }
        g.setColour (colour.withAlpha (0.16f));
        g.strokePath (p, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (colour.interpolatedWith (juce::Colours::white, 0.25f));
        g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        {
            juce::Path rods, dashed;
            rods.startNewSubPath (p0); rods.lineTo (p1);
            rods.startNewSubPath (p3); rods.lineTo (p2);
            const float d[] { 3.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, rods, d, 2);
            g.setColour (theme::dim.withAlpha (0.8f));
            g.fillPath (dashed);
        }
        for (auto h : { p1, p2 })
        {
            g.setColour (colour.withAlpha (0.28f));
            g.fillEllipse (h.x - 9.0f, h.y - 9.0f, 18.0f, 18.0f);
            juce::Path d;
            d.addQuadrilateral (h.x, h.y - 5.0f, h.x + 5.0f, h.y, h.x, h.y + 5.0f, h.x - 5.0f, h.y);
            g.setColour (juce::Colours::white.withAlpha (0.95f));
            g.fillPath (d);
        }
        g.setColour (theme::dim);
        g.setFont (juce::FontOptions (9.0f));
        g.drawText ("centre", (int) box.getX(), (int) box.getBottom() + 4, 40, 10, juce::Justification::centredLeft);
        g.drawText ("edge", (int) box.getRight() - 30, (int) box.getBottom() + 4, 30, 10, juce::Justification::centredRight);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const float d1 = e.position.getDistanceFrom (toPx (curve[0], curve[1]));
        const float d2 = e.position.getDistanceFrom (toPx (curve[2], curve[3]));
        handle = d1 <= d2 ? 0 : 1;
        dragging = true;
        mouseDrag (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto box = area();
        curve[handle * 2]     = juce::jlimit (0.0f, 1.0f, (e.position.x - box.getX()) / box.getWidth());
        curve[handle * 2 + 1] = juce::jlimit (0.0f, 1.0f, (box.getBottom() - e.position.y) / box.getHeight());
        repaint();
        if (onChange) onChange (curve);
    }

    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        const float lin[4] { 1.0f / 3, 1.0f / 3, 2.0f / 3, 2.0f / 3 };
        for (int k = 0; k < 4; ++k) curve[k] = lin[k];
        repaint();
        if (onChange) onChange (curve);
    }

private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (6, 6).withTrimmedRight (26).withTrimmedBottom (8); }
    juce::Point<float> toPx (float x, float y) const
    {
        const auto b = area();
        return { b.getX() + x * b.getWidth(), b.getBottom() - y * b.getHeight() };
    }

    float curve[4] { 1.0f / 3, 1.0f / 3, 2.0f / 3, 2.0f / 3 };
    tb::RingLayout rings;
    juce::Colour colour { juce::Colours::white };
    int handle = 0;
    bool dragging = false;
};

// Блок синта извлекателя: слева — выбор синта (квадратная цветная иконка, по клику — список с иконками), дальше ручки.
// Ручки — пока макет: десять крутилок и выключатели эффектов; значения живут только в окне (звук не меняют).
class SynthMock : public juce::Component
{
public:
    void setColour (juce::Colour c) { colour = c; }
    void setSynth (int type) { synth = type; repaint(); }
    std::function<void (int)> onPickSynth;

    static const char* synthName (int type) { return type == 2 ? "Orbit" : type == 1 ? "Space Noise" : "Space VA"; }

    // иконка синта: цветной квадрат со знаком — волна (VA) или зерно шума (Noise)
    // у инструментов Orbit (type 2) цвет и знак — по семейству: пэд, бас, ритм, клавишные
    static void drawSynthIcon (juce::Graphics& g, juce::Rectangle<float> r, int type, int family = 0)
    {
        if (type == 2)
        {
            static const juce::uint32 cols[6][2] { { 0xffd16cff, 0xff5a2a9a }, { 0xffff9a4a, 0xff9a2a3a }, { 0xffd8e04a, 0xff2a8a5a }, { 0xff4ad0ff, 0xff2a4aa8 },
                                                    { 0xffff7ab8, 0xff6a2a8a }, { 0xffff6a5a, 0xff5a1a5a } };
            const int f = juce::jlimit (0, 5, family);
            const juce::Colour top { cols[f][0] }, bottom { cols[f][1] };
            juce::ColourGradient fill (top, r.getX(), r.getY(), bottom, r.getRight(), r.getBottom(), false);
            g.setGradientFill (fill);
            g.fillRoundedRectangle (r, r.getWidth() * 0.22f);
            g.setColour (juce::Colours::white.withAlpha (0.92f));
            const float w = r.getWidth(), cx = r.getCentreX(), cy = r.getCentreY(), pen = juce::jmax (1.4f, w * 0.055f);
            const juce::PathStrokeType st (pen, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            juce::Path p;
            if (f == 0) // пэд: три мягкие волны одна над другой
                for (int row = -1; row <= 1; ++row)
                    for (int k = 0; k <= 24; ++k)
                    {
                        const float t = (float) k / 24.0f, x = cx + (t - 0.5f) * w * 0.62f;
                        const float y = cy + (float) row * w * 0.17f - std::sin (t * 6.2832f + (float) row) * w * 0.05f;
                        if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                    }
            else if (f == 1) // бас: одна крупная волна
                for (int k = 0; k <= 24; ++k)
                {
                    const float t = (float) k / 24.0f, x = cx + (t - 0.5f) * w * 0.64f, y = cy - std::sin (t * 6.2832f) * w * 0.24f;
                    if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
            else if (f == 2) // ритм: столбики разной высоты
            {
                static const float hs[5] { 0.50f, 0.22f, 0.38f, 0.16f, 0.44f };
                for (int k = 0; k < 5; ++k)
                    g.fillRoundedRectangle (cx + ((float) k - 2.0f) * w * 0.14f - w * 0.04f, cy + w * 0.26f - w * hs[k], w * 0.08f, w * hs[k], w * 0.03f);
            }
            else if (f == 4) // секвенции: ступеньки
            {
                static const float ys[4] { 0.16f, -0.02f, -0.18f, 0.04f };
                for (int k = 0; k < 4; ++k)
                    g.fillRoundedRectangle (cx + ((float) k - 2.0f) * w * 0.16f + w * 0.015f, cy + ys[k] * w - w * 0.045f, w * 0.13f, w * 0.09f, w * 0.03f);
            }
            else if (f == 5) // эффекты: расходящиеся кольца
            {
                for (int k = 0; k < 3; ++k) p.addEllipse (cx - w * (0.08f + 0.1f * (float) k), cy - w * (0.08f + 0.1f * (float) k), w * (0.16f + 0.2f * (float) k), w * (0.16f + 0.2f * (float) k));
            }
            else // клавишные: звезда-искра
            {
                for (int k = 0; k < 4; ++k)
                {
                    const float a = (float) k * 0.7854f, len = (k % 2 == 0 ? 0.30f : 0.17f) * w;
                    p.startNewSubPath (cx - std::cos (a) * len, cy - std::sin (a) * len); p.lineTo (cx + std::cos (a) * len, cy + std::sin (a) * len);
                }
            }
            if (! p.isEmpty()) g.strokePath (p, st);
            return;
        }
        const auto c1 = type == 1 ? juce::Colour (0xff22c7b8) : juce::Colour (0xff8a6cff);
        const auto c2 = type == 1 ? juce::Colour (0xff0e5a8a) : juce::Colour (0xff3a2a9a);
        juce::ColourGradient fill (c1, r.getX(), r.getY(), c2, r.getRight(), r.getBottom(), false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (r, r.getWidth() * 0.22f);
        g.setColour (juce::Colours::white.withAlpha (0.92f));
        const float w = r.getWidth(), cx = r.getCentreX(), cy = r.getCentreY();
        if (type == 1)
        {
            juce::Random rnd (7);
            for (int k = 0; k < 22; ++k)
            {
                const float x = r.getX() + w * (0.18f + 0.64f * rnd.nextFloat()), y = r.getY() + w * (0.18f + 0.64f * rnd.nextFloat());
                const float d = w * (0.035f + 0.05f * rnd.nextFloat());
                g.fillEllipse (x - d * 0.5f, y - d * 0.5f, d, d);
            }
        }
        else
        {
            juce::Path wave;
            for (int k = 0; k <= 32; ++k)
            {
                const float t = (float) k / 32.0f;
                const float x = cx + (t - 0.5f) * w * 0.66f, y = cy - std::sin (t * juce::MathConstants<float>::twoPi * 1.5f) * w * 0.20f;
                if (k == 0) wave.startNewSubPath (x, y); else wave.lineTo (x, y);
            }
            g.strokePath (wave, juce::PathStrokeType (juce::jmax (1.4f, w * 0.055f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    void paint (juce::Graphics& g) override
    {
        // выбор синта
        {
            const auto pk = pickArea();
            g.setColour (juce::Colour (pickHover ? 0xff26365f : 0xff141d38).withAlpha (0.8f));
            g.fillRoundedRectangle (pk, 12.0f);
            const float s = juce::jmin (56.0f, pk.getHeight() - 36.0f);
            const juce::Rectangle<float> icon (pk.getCentreX() - s * 0.5f, pk.getY() + 8.0f, s, s);
            drawSynthIcon (g, icon, synth);
            g.setColour (theme::text);
            g.setFont (theme::font (12.5f, theme::Weight::Bold, 0.02f));
            g.drawText (synthName (synth), pk.withTop (icon.getBottom() + 3.0f).withHeight (16.0f).reduced (10.0f, 0.0f), juce::Justification::centred, false);
            juce::Path ch;
            const float cx = pk.getCentreX(), cy = pk.getBottom() - 7.0f;
            ch.startNewSubPath (cx - 4.0f, cy - 2.0f); ch.lineTo (cx, cy + 2.0f); ch.lineTo (cx + 4.0f, cy - 2.0f);
            g.setColour (theme::text.withAlpha (pickHover ? 1.0f : 0.55f));
            g.strokePath (ch, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        static const char* const names[] { "REVERB", "DELAY", "TREMOLO", "MOVEMENT", "DRIVE", "CHORUS", "ATTACK", "RELEASE", "CUTOFF", "WIDTH" };
        for (int k = 0; k < kCount; ++k)
        {
            const auto cell = cellOf (k);
            const float R = juce::jlimit (12.0f, 19.0f, (cell.getHeight() - 14.0f) * 0.5f - 1.0f);
            const auto c = juce::Point<float> (cell.getCentreX(), cell.getY() + R + 2.0f);
            const float a0 = -2.36f, a1 = 2.36f, v = state().value[(size_t) k];
            const bool hasLed = k < 6, on = ! hasLed || state().on[(size_t) k];
            const auto tint = (on ? colour : theme::dim).withMultipliedSaturation (0.8f);
            // корпус ручки и дуга значения
            juce::ColourGradient body (juce::Colour (0xff2c3963), c.x, c.y - R, juce::Colour (0xff10172c), c.x, c.y + R, false);
            g.setGradientFill (body);
            g.fillEllipse (c.x - R + 4.5f, c.y - R + 4.5f, (R - 4.5f) * 2, (R - 4.5f) * 2);
            juce::Path track, val;
            track.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a1, true);
            val.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a0 + (a1 - a0) * v, true);
            const juce::PathStrokeType pen (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour (juce::Colour (0xff25304f));
            g.strokePath (track, pen);
            g.setColour (tint.withAlpha (on ? 0.95f : 0.5f));
            g.strokePath (val, pen);
            const float a = a0 + (a1 - a0) * v;
            g.setColour (theme::text.withAlpha (on ? 0.95f : 0.5f));
            g.drawLine (c.x + std::sin (a) * (R * 0.28f), c.y - std::cos (a) * (R * 0.28f), c.x + std::sin (a) * (R * 0.62f), c.y - std::cos (a) * (R * 0.62f), 1.8f);
            if (hasLed) // выключатель эффекта: точка-индикатор
            {
                g.setColour (on ? juce::Colour (0xff4fe3a0) : juce::Colour (0xff25304f));
                g.fillEllipse (ledOf (k));
            }
            g.setColour (theme::dim.withAlpha (on ? 0.95f : 0.6f));
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.14f));
            g.drawText (names[k], cell.withTop (c.y + R + 2.0f).withHeight (11.0f), juce::Justification::centred, false);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool h = pickArea().contains (e.position);
        if (h != pickHover) { pickHover = h; repaint(); }
        setMouseCursor (h ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { pickHover = false; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = -1;
        if (pickArea().contains (e.position))
        {
            juce::PopupMenu m;
            for (int t = 0; t < 2; ++t)
            {
                juce::Image img (juce::Image::ARGB, 44, 44, true);
                { juce::Graphics ig (img); drawSynthIcon (ig, { 2.0f, 2.0f, 40.0f, 40.0f }, t); }
                auto icon = std::make_unique<juce::DrawableImage> (img);
                m.addItem (t + 1, synthName (t), true, t == synth, std::move (icon));
            }
            juce::Component::SafePointer<SynthMock> self (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (pickArea().toNearestInt()))
                                 .withStandardItemHeight (34).withMinimumWidth (170),
                             [self] (int id) { if (self != nullptr && id > 0 && id - 1 != self->synth && self->onPickSynth) self->onPickSynth (id - 1); });
            return;
        }
        for (int k = 0; k < kCount; ++k)
        {
            if (k < 6 && ledOf (k).expanded (6.0f).contains (e.position)) { state().on[(size_t) k] = ! state().on[(size_t) k]; repaint(); return; }
            if (cellOf (k).contains (e.position)) { drag = k; start = state().value[(size_t) k]; }
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag < 0) return;
        state().value[(size_t) drag] = juce::jlimit (0.0f, 1.0f, start - (float) e.getDistanceFromDragStartY() / 110.0f);
        repaint();
    }

private:
    static constexpr int kCount = 10;
    struct State { std::array<float, kCount> value { 0.35f, 0.25f, 0.0f, 0.5f, 0.15f, 0.3f, 0.1f, 0.45f, 0.7f, 0.6f };
                   std::array<bool, kCount> on { true, true, false, true, false, true, true, true, true, true }; };
    static State& state() { static State s; return s; }
    juce::Rectangle<float> pickArea() const { return { 0.0f, 0.0f, 118.0f, (float) getHeight() }; }
    juce::Rectangle<float> cellOf (int k) const
    {
        const float x0 = 132.0f, w = ((float) getWidth() - x0) / 5.0f, h = (float) getHeight() / 2.0f;
        return { x0 + (float) (k % 5) * w, (float) (k / 5) * h, w, h };
    }
    juce::Rectangle<float> ledOf (int k) const
    {
        const auto cell = cellOf (k);
        return { cell.getCentreX() + 22.0f, cell.getY() + 2.0f, 6.0f, 6.0f };
    }
    juce::Colour colour { juce::Colours::white };
    int synth = 0, drag = -1;
    float start = 0.0f;
    bool pickHover = false;
};
