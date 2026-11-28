#pragma once

// 3Body MIDI: полоса тел вдоль верха окна — плашка на каждое тело (цвет, имя, роль, у
// извлекателя — что играет). Клик — выделить тело: им управляет блок слева.

#include "MidiProcessor.h"
#include "ui/Theme.h"

class BodyStrip : public juce::Component, private juce::Timer
{
public:
    explicit BodyStrip (ThreeBodyMidiProcessor& p) : processor (p) { startTimerHz (15); }
    ~BodyStrip() override { stopTimer(); }

    std::function<void()> onSelect;

    void paint (juce::Graphics& g) override
    {
        const auto& base = processor.getBaseSystem();
        const int sel = processor.selectedBody();
        chips.clear();
        ids.clear();
        float x = 0;
        for (int i = 0; i <= base.count; ++i)
        {
            const bool centre = i == base.count; // последняя плашка — поле центра масс
            const int id = centre ? ThreeBodyMidiProcessor::kCentre : i;
            const auto& b = centre ? base.centre : base[i];
            const auto& live = snap.bodies[centre ? 0 : i];
            const bool extractor = ! centre && b.role == tb::Role::Extractor;
            juce::String sub = centre ? juce::String (processor.centreOn() ? "field on" : "field off")
                             : b.pinned ? "pinned star" : b.role == tb::Role::Carrier ? "carrier"
                             : b.role == tb::Role::Mute ? "mute" : "extractor";
            if (! centre && extractor && i < snap.count && live.sounding && ! live.isVoid)
            {
                sub.clear();
                const int count = juce::jmax (1, live.noteCount);
                for (int k = 0; k < count; ++k)
                    sub << (k ? " " : "") << mid::noteName (juce::roundToInt (live.noteCount > 0 ? live.pitches[k] : live.pitch));
            }
            const juce::String name (centre ? "Centre" : b.name);
            const float w = 34.0f + juce::jmax (juce::GlyphArrangement::getStringWidth (juce::FontOptions (13.0f, juce::Font::bold), name),
                                                 juce::GlyphArrangement::getStringWidth (juce::FontOptions (11.0f), sub));
            const juce::Rectangle<float> r (x, 0, w, (float) getHeight());
            chips.push_back (r);
            ids.push_back (id);
            x += w + 6;

            const auto col = centre ? juce::Colour (0xffd8d8e6) : juce::Colour::fromFloatRGBA (b.color[0], b.color[1], b.color[2], 1.0f);
            g.setColour (theme::panelSolid.withAlpha (0.92f));
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (id == sel ? col : theme::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, id == sel ? 2.0f : 1.0f);
            g.setColour (col);
            if (centre) g.drawEllipse (r.getX() + 10, r.getCentreY() - 5, 10, 10, 1.5f); // кольцо — поле вокруг центра
            else g.fillEllipse (r.getX() + 10, r.getCentreY() - 5, 10, 10);
            g.setColour (id == sel ? theme::text : theme::text.withAlpha (0.8f));
            g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            g.drawText (name, (int) r.getX() + 26, 3, (int) w - 30, 16, juce::Justification::centredLeft);
            g.setColour (extractor ? col.interpolatedWith (juce::Colours::white, 0.5f) : theme::dim);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText (sub, (int) r.getX() + 26, 18, (int) w - 30, 14, juce::Justification::centredLeft);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (size_t i = 0; i < chips.size(); ++i)
            if (chips[i].contains (e.position))
            {
                processor.selectBody (ids[i]);
                repaint();
                if (onSelect) onSelect();
                return;
            }
    }

private:
    void timerCallback() override
    {
        processor.copySnapshot (snap);
        repaint();
    }

    ThreeBodyMidiProcessor& processor;
    SceneSnapshot snap;
    std::vector<juce::Rectangle<float>> chips;
    std::vector<int> ids;
};
