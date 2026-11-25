#pragma once

#include <JuceHeader.h>

// Тёмная тема, близкая к веб-версии (style.css).
namespace theme {
inline const juce::Colour bg      { 0xff05060d };
inline const juce::Colour panelSolid { 0xff0d1120 };
inline const juce::Colour line    { 0x387896dc };
inline const juce::Colour text    { 0xffcdd6f4 };
inline const juce::Colour dim     { 0xff8790b0 };
inline const juce::Colour accent  { 0xff7aa2ff };
inline const juce::Colour control { 0xff1a2036 };
} // namespace theme

class ThemeLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ThemeLookAndFeel()
    {
        using namespace juce;
        setColourScheme ({ theme::control, theme::bg, theme::control, theme::line,
                           theme::text, theme::accent, Colours::black, theme::accent, theme::text });

        setColour (Slider::thumbColourId, theme::accent);
        setColour (Slider::trackColourId, theme::accent.withAlpha (0.55f));
        setColour (Slider::backgroundColourId, theme::control);
        setColour (Slider::textBoxTextColourId, theme::text);
        setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        setColour (Slider::textBoxBackgroundColourId, Colours::transparentBlack);
        setColour (Label::textColourId, theme::text);
        setColour (ComboBox::backgroundColourId, theme::control);
        setColour (ComboBox::outlineColourId, theme::line);
        setColour (ComboBox::textColourId, theme::text);
        setColour (ComboBox::arrowColourId, theme::dim);
        setColour (PopupMenu::backgroundColourId, Colour (0xff111628));
        setColour (PopupMenu::highlightedBackgroundColourId, theme::accent.withAlpha (0.35f));
        setColour (PopupMenu::textColourId, theme::text);
        setColour (TextButton::buttonColourId, theme::control);
        setColour (TextButton::buttonOnColourId, theme::accent.withAlpha (0.45f));
        setColour (TextButton::textColourOffId, theme::text);
        setColour (TextButton::textColourOnId, theme::text);
        setColour (ToggleButton::textColourId, theme::text);
        setColour (ToggleButton::tickColourId, theme::accent);
        setColour (ToggleButton::tickDisabledColourId, theme::dim);
        setColour (ScrollBar::thumbColourId, theme::line.withAlpha (0.6f));
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override  { return juce::FontOptions (13.0f); }
    juce::Font getPopupMenuFont() override                 { return juce::FontOptions (13.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::FontOptions (13.0f); }
    juce::Font getLabelFont (juce::Label&) override        { return juce::FontOptions (12.5f); }

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float, float, juce::Slider::SliderStyle, juce::Slider& s) override
    {
        const float cy = (float) y + (float) height * 0.5f;
        const juce::Rectangle<float> track ((float) x, cy - 2.0f, (float) width, 4.0f);
        g.setColour (s.findColour (juce::Slider::backgroundColourId));
        g.fillRoundedRectangle (track, 2.0f);
        g.setColour (s.findColour (juce::Slider::trackColourId));
        g.fillRoundedRectangle (track.withRight (sliderPos), 2.0f);
        g.setColour (s.findColour (juce::Slider::thumbColourId));
        g.fillEllipse (sliderPos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    }
};
