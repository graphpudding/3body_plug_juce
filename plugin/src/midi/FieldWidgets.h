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

    void paint (juce::Graphics& g) override
    {
        static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const float w = (float) getWidth() / 12.0f;
        for (int k = 0; k < 12; ++k)
        {
            const int pc = (root + k) % 12;
            const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            const bool on = (mask >> k) & 1u;
            auto r = juce::Rectangle<float> (k * w, 0, w, (float) getHeight()).reduced (1.0f);
            g.setColour (on ? colour.withAlpha (0.85f) : (black ? theme::bg : theme::control));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (on ? colour : theme::line);
            g.drawRoundedRectangle (r, 3.0f, 1.0f);
            g.setColour (on ? juce::Colours::black : theme::dim);
            g.setFont (juce::FontOptions (9.5f, on ? juce::Font::bold : juce::Font::plain));
            g.drawText (names[pc], r, juce::Justification::centred, false);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int k = juce::jlimit (0, 11, (int) (e.position.x / ((float) getWidth() / 12.0f)));
        const auto next = (std::uint16_t) (mask ^ (1u << k));
        if (next == 0) return; // последнюю ноту лада не выключить — пустого лада нет
        mask = next;
        repaint();
        if (onChange) onChange (mask);
    }

private:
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
        g.setColour (theme::bg.withAlpha (0.6f));
        g.fillRoundedRectangle (box.expanded (3), 4.0f);

        // кольца: горизонтальные линии на своих расстояниях, справа — нота кольца
        const double r0 = rings.edge[0], r1 = rings.edge[rings.last + 1];
        auto yOf = [&] (double r) { return box.getBottom() - (float) ((r - r0) / juce::jmax (1e-9, r1 - r0)) * box.getHeight(); };
        g.setFont (juce::FontOptions (8.5f));
        for (int k = 0; k <= rings.last + 1; ++k)
        {
            const float y = yOf (rings.edge[k]);
            g.setColour (theme::line.withAlpha (0.8f));
            g.drawHorizontalLine ((int) y, box.getX(), box.getRight());
            if (k <= rings.last)
            {
                const float ym = 0.5f * (y + yOf (rings.edge[k + 1]));
                if (yOf (rings.edge[k]) - yOf (rings.edge[k + 1]) >= 7.0f)
                {
                    g.setColour (theme::dim);
                    g.drawText (mid::noteName (rings.note[k]), (int) box.getRight() + 4, (int) ym - 5, 26, 10, juce::Justification::centredLeft);
                }
            }
        }

        // кривая и ручки
        juce::Path p;
        const auto p0 = toPx (0, 0), p1 = toPx (curve[0], curve[1]), p2 = toPx (curve[2], curve[3]), p3 = toPx (1, 1);
        p.startNewSubPath (p0);
        p.cubicTo (p1, p2, p3);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (1.8f));
        g.setColour (theme::dim);
        g.drawLine ({ p0, p1 }, 1.0f);
        g.drawLine ({ p3, p2 }, 1.0f);
        for (auto h : { p1, p2 })
        {
            g.setColour (colour);
            g.fillEllipse (h.x - 4.5f, h.y - 4.5f, 9.0f, 9.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawEllipse (h.x - 4.5f, h.y - 4.5f, 9.0f, 9.0f, 1.0f);
        }
        g.setColour (theme::dim);
        g.setFont (juce::FontOptions (9.0f));
        g.drawText ("centre", (int) box.getX(), (int) box.getBottom() + 2, 40, 10, juce::Justification::centredLeft);
        g.drawText ("edge", (int) box.getRight() - 30, (int) box.getBottom() + 2, 30, 10, juce::Justification::centredRight);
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
