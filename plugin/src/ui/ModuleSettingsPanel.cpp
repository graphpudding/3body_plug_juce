#include "ModuleSettingsPanel.h"
#include "Theme.h"

namespace {
juce::String fmtSeconds (double v) { return v < 1.0 ? juce::String (juce::roundToInt (v * 1000.0)) + " ms" : juce::String (v, 2) + " s"; }
juce::String fmtPercent (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; }
} // namespace

ModuleSettingsPanel::ModuleSettingsPanel (ThreeBodyPadProcessor& p) : processor (p)
{
    setVisible (false);
    closeButton.onClick = [this] { close(); };
    addAndMakeVisible (closeButton);
    processor.addChangeListener (this);
}

ModuleSettingsPanel::~ModuleSettingsPanel()
{
    processor.removeChangeListener (this);
}

void ModuleSettingsPanel::open (int bodyIndex)
{
    body = bodyIndex;
    rebuild();
    setVisible (true);
    toFront (false);
}

void ModuleSettingsPanel::close()
{
    body = -1;
    setVisible (false);
}

void ModuleSettingsPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // сценарий сменился или тело больше не извлекатель — окно закрываем
    const auto& base = processor.getBaseSystem();
    if (body < 0) return;
    if (body >= base.count || base[body].role != tb::Role::Extractor)
        close();
    else
        rebuild();
}

void ModuleSettingsPanel::rebuild()
{
    sliders.clear();
    params.clear();
    if (body < 0) return;

    const auto& m = processor.getConfig().modules[(size_t) body];
    shownType = m.type;

    if (m.type == tb::ModuleType::Bend)
    {
        auto st = [] (double v) { return (v > 0.005 ? "+" : "") + juce::String (v, 2) + " st"; };
        params = {
            { "Amount",   &tb::ModuleSettings::bendAmount,   -12.0, 12.0, 0.0, st },
            { "Curve",    &tb::ModuleSettings::bendCurve,    0.0, 1.0, 0.5,
              [] (double v) { return v < 0.02 ? juce::String ("linear") : juce::String (juce::roundToInt (v * 100.0)) + " %"; } },
            { "Response", &tb::ModuleSettings::bendResponse, 0.005, 2.0, 0.2, fmtSeconds },
            { "Vibrato depth", &tb::ModuleSettings::vibDepth, 0.0, 1.0, 0.3, st },
            { "Vibrato rate",  &tb::ModuleSettings::vibRate,  0.5, 12.0, 5.0,
              [] (double v) { return juce::String (v, 1) + " Hz"; } },
            { "Grain",    &tb::ModuleSettings::grainMs, 10.0, 300.0, 80.0, [] (double v) { return juce::String (juce::roundToInt (v)) + " ms"; } },
        };
    }
    else if (m.type == tb::ModuleType::Shift)
    {
        params = {
            { "Grain",   &tb::ModuleSettings::grainMs, 10.0, 300.0, 80.0, [] (double v) { return juce::String (juce::roundToInt (v)) + " ms"; } },
            { "Spread",  &tb::ModuleSettings::spread,  0.0, 1.0, 0.5, fmtPercent },
            { "Range",   &tb::ModuleSettings::rangeOct, 1.0, 4.0, 2.5, [] (double v) { const int o = juce::roundToInt (v); return juce::String (o) + (o == 1 ? " octave" : " octaves"); } },
            { "Attack",  &tb::ModuleSettings::attack,  0.005, 5.0, 0.5, fmtSeconds },
            { "Release", &tb::ModuleSettings::release, 0.05, 10.0, 1.5, fmtSeconds },
        };
    }
    else if (m.type == tb::ModuleType::Resonator)
    {
            params = {
                { juce::String (juce::CharPointer_UTF8 ("Focus (Color \xe2\x86\x92 Ring)")), &tb::ModuleSettings::focus, 0.0, 1.0, 0.5,
                  [] (double v) { return v < 0.02 ? juce::String ("Color") : v > 0.98 ? juce::String ("Ring") : juce::String (juce::roundToInt (v * 100.0)) + " %"; } },
                { "Decay (Ring)", &tb::ModuleSettings::decay,      0.2, 20.0, 3.0, fmtSeconds },
                { "Brightness", &tb::ModuleSettings::brightness, 0.0, 1.0,  0.5, fmtPercent },
                { "Attack",     &tb::ModuleSettings::attack,     0.005, 5.0, 0.5, fmtSeconds },
                { "Release",    &tb::ModuleSettings::release,    0.05, 10.0, 1.5, fmtSeconds },
            };
    }
    // остальные модули — на следующих шагах

    for (const auto& prm : params)
    {
        auto s = std::make_unique<juce::Slider>();
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 22);
        const bool stepped = prm.field == &tb::ModuleSettings::rangeOct; // целые октавы
        s->setRange (prm.min, prm.max, stepped ? 1.0 : 0.0);
        if (! stepped) s->setSkewFactorFromMidPoint (prm.centre);
        s->setValue (m.*(prm.field), juce::dontSendNotification);
        s->textFromValueFunction = prm.format;
        s->updateText();
        auto* raw = s.get();
        auto field = prm.field;
        s->onValueChange = [this, raw, field]
        {
            auto ms = processor.getConfig().modules[(size_t) body];
            ms.*field = (float) raw->getValue();
            processor.setBodyModule (body, ms);
        };
        addAndMakeVisible (*s);
        sliders.push_back (std::move (s));
    }

    const int h = kHeader + 10 + juce::jmax (1, (int) params.size()) * kRow + 8;
    setSize (kWidth, h);
    resized();
    repaint();
}

void ModuleSettingsPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (theme::panelSolid);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (theme::accent.withAlpha (0.5f));
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

    if (body < 0) return;
    const auto& base = processor.getBaseSystem();
    const juce::String title = (body < base.count ? juce::String (base[body].name) : juce::String ("?"))
                             + "  \xe2\x80\x94  " + tb::moduleTypeName (shownType);
    g.setColour (theme::text);
    g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    g.drawText (juce::CharPointer_UTF8 (title.toRawUTF8()), 12, 0, getWidth() - 50, kHeader, juce::Justification::centredLeft);
    g.setColour (theme::line);
    g.drawHorizontalLine (kHeader, 8.0f, (float) getWidth() - 8.0f);

    g.setFont (juce::FontOptions (12.0f));
    if (params.empty())
    {
        g.setColour (theme::dim);
        g.drawText ("Settings for this module are coming soon", 12, kHeader + 10, getWidth() - 24, kRow, juce::Justification::centredLeft);
        return;
    }
    for (size_t i = 0; i < params.size(); ++i)
    {
        g.setColour (theme::dim);
        g.drawText (params[i].label, 12, kHeader + 10 + (int) i * kRow, getWidth() - 24, 14, juce::Justification::centredLeft);
    }
}

void ModuleSettingsPanel::resized()
{
    closeButton.setBounds (getWidth() - 32, 4, 24, 22);
    for (size_t i = 0; i < sliders.size(); ++i)
        sliders[i]->setBounds (12, kHeader + 10 + (int) i * kRow + 15, getWidth() - 24, 22);
}

void ModuleSettingsPanel::mouseDown (const juce::MouseEvent& e)
{
    if (e.y < kHeader) dragger.startDraggingComponent (this, e);
}

void ModuleSettingsPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mouseDownPosition.y < kHeader)
    {
        dragger.dragComponent (this, e, nullptr);
        if (auto* parent = getParentComponent()) // не уводить за край окна
            setTopLeftPosition (juce::jlimit (0, juce::jmax (0, parent->getWidth() - getWidth()), getX()),
                                juce::jlimit (0, juce::jmax (0, parent->getHeight() - kHeader), getY()));
    }
}
