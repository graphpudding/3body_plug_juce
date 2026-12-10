#pragma once

#include <JuceHeader.h>
#include "Fonts.h"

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

// Плавное появление части рисунка: до конца области видимости всё рисуется с прозрачностью e и сдвигом вниз,
// который сходит на нет вместе с проявлением (e = 1 — обычное рисование, без слоя).
struct FadeScope
{
    FadeScope (juce::Graphics& gr, float e, float rise = 9.0f) : g (gr), layer (e < 1.0f)
    {
        g.saveState();
        if (layer)
        {
            g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - e) * rise));
            g.beginTransparencyLayer (juce::jlimit (0.0f, 1.0f, e));
        }
    }
    ~FadeScope()
    {
        if (layer) g.endTransparencyLayer();
        g.restoreState();
    }
    juce::Graphics& g;
    bool layer;
};

class ThemeLookAndFeel : public juce::LookAndFeel_V4
{
public:
    // Ползунок — как деталь прибора: тонкая шкала с рисками, пройденная часть светится, ручка — капсула с огоньком.
    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float minPos, float maxPos,
                           juce::Slider::SliderStyle style, juce::Slider& s) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minPos, maxPos, style, s);
            return;
        }
        const float cy = (float) y + (float) height * 0.5f, x0 = (float) x, x1 = (float) (x + width);
        const bool live = s.isEnabled();
        const bool hot = live && (s.isMouseOverOrDragging());
        const auto glow = live ? theme::accent : theme::dim;
        g.setColour (juce::Colour (0xff25304f));
        g.fillRoundedRectangle (x0, cy - 1.0f, x1 - x0, 2.0f, 1.0f);
        for (int k = 0; k <= 10; ++k)
        {
            const float tx = x0 + (x1 - x0) * (float) k / 10.0f;
            g.setColour ((tx <= sliderPos ? glow : juce::Colour (0xff3a4770)).withAlpha (k % 5 == 0 ? 0.75f : 0.4f));
            g.fillRect (juce::Rectangle<float> (tx - 0.5f, cy + 4.0f, 1.0f, k % 5 == 0 ? 4.0f : 2.5f));
        }
        juce::ColourGradient done (glow.withAlpha (0.25f), x0, cy, glow.brighter (0.3f).withAlpha (0.95f), sliderPos, cy, false);
        g.setGradientFill (done);
        g.fillRoundedRectangle (x0, cy - 1.0f, juce::jmax (0.0f, sliderPos - x0), 2.0f, 1.0f);
        // ручка
        const float hw = 7.0f, hh = hot ? 17.0f : 15.0f;
        g.setColour (glow.withAlpha (hot ? 0.30f : 0.16f));
        g.fillEllipse (sliderPos - 11.0f, cy - 11.0f, 22.0f, 22.0f);
        const juce::Rectangle<float> cap (sliderPos - hw * 0.5f, cy - hh * 0.5f, hw, hh);
        juce::ColourGradient body (juce::Colour (0xffdfe7ff), cap.getX(), cap.getY(), juce::Colour (0xff8794bd), cap.getX(), cap.getBottom(), false);
        g.setGradientFill (body);
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (glow.darker (0.2f));
        g.fillRoundedRectangle (sliderPos - 0.75f, cy - hh * 0.5f + 3.0f, 1.5f, hh - 6.0f, 0.75f);
    }
    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = juce::LookAndFeel_V4::createSliderTextBox (s);
        for (int id : { (int) juce::Label::outlineColourId, (int) juce::Label::backgroundColourId, (int) juce::Label::outlineWhenEditingColourId,
                        (int) juce::TextEditor::outlineColourId, (int) juce::TextEditor::focusedOutlineColourId })
            l->setColour (id, juce::Colours::transparentBlack);
        l->setColour (juce::Label::backgroundWhenEditingColourId, juce::Colour (0xff0b1122));
        l->setFont (theme::font (12.5f, theme::Weight::Bold));
        return l;
    }
    // число у ползунка: без рамки и подложки, изумрудным — как активные значки
    void drawLabel (juce::Graphics& g, juce::Label& l) override
    {
        if (dynamic_cast<juce::Slider*> (l.getParentComponent()) == nullptr)
        {
            juce::LookAndFeel_V4::drawLabel (g, l);
            return;
        }
        if (l.isBeingEdited()) return;
        g.setColour (juce::Colour (0xff4fe3a0).interpolatedWith (juce::Colours::white, 0.25f).withAlpha (l.isEnabled() ? 0.95f : 0.45f));
        g.setFont (theme::font (12.5f, theme::Weight::Bold));
        g.drawFittedText (l.getText(), l.getLocalBounds().reduced (4, 0), juce::Justification::centredLeft, 1, 0.8f);
    }
    // весь текст «шрифтом по умолчанию» — вшитым Quicksand (жирный — его Bold)
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
    {
        if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
            if (auto t = theme::typeface (f.isBold() ? theme::Weight::Bold : theme::Weight::Medium))
                return t;
        return juce::LookAndFeel_V4::getTypefaceForFont (f);
    }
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
};
