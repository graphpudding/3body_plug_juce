#pragma once

// 3Body MIDI 3D, только Standalone: dev-панель облика звезды — ручки Scene3D::StarLook вживую.
// Значения запоминаются в ~/.config/3BodyMIDI3D/star-look.xml (только Standalone, в проекты
// плагина не попадают). «Copy values» — строки C++ в буфер обмена, вставить как значения
// по умолчанию в Scene3D.h.

#include <JuceHeader.h>
#include "Scene3D.h"

class DevStarWindow : public juce::DocumentWindow
{
public:
    DevStarWindow() : juce::DocumentWindow ("Star look (dev)", juce::Colour (0xff15171c), juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content(), true);
        setResizable (true, false);
        centreWithSize (380, 760);
        setAlwaysOnTop (true); // поверх окна плагина — иначе открывается позади и его не видно
        setVisible (true);
    }

    void closeButtonPressed() override { setVisible (false); }

    // загрузить сохранённый облик (вызывать в Standalone при открытии окна плагина)
    static void loadSaved()
    {
        if (auto xml = juce::parseXML (file()))
            for (auto& p : params())
                if (xml->hasAttribute (p.id))
                {
                    if (p.f) *p.f = (float) xml->getDoubleAttribute (p.id, *p.f);
                    if (p.b) *p.b = xml->getBoolAttribute (p.id, *p.b);
                }
    }

private:
    struct Param { const char* id; const char* label; float* f; bool* b; float lo, hi; float def; };

    static juce::File file()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("3BodyMIDI3D").getChildFile ("star-look.xml");
    }

    static std::vector<Param>& params()
    {
        static std::vector<Param> list = []
        {
            auto& L = Scene3D::look();
            const Scene3D::StarLook d;
            std::vector<Param> v {
                { "glow",         "Star glow",          &L.glow, nullptr, 0.2f, 10.0f, d.glow },
                { "tint",         "Body colour mix",    &L.tint, nullptr, 0.0f, 1.0f, d.tint },
                { "uvScale",      "Surface detail",     &L.uvScale, nullptr, 0.5f, 4.0f, d.uvScale },
                { "spin",         "Spin speed",         &L.spin, nullptr, 0.0f, 0.5f, d.spin },
                { "lightMul",     "Light strength",     &L.lightMul, nullptr, 0.1f, 5.0f, d.lightMul },
                { "dayLux",       "Day light (lux)",    &L.dayLux, nullptr, 20000.0f, 300000.0f, d.dayLux },
                { "coronaSize",   "Corona size (R)",    &L.coronaSize, nullptr, 1.1f, 4.0f, d.coronaSize },
                { "coronaGlow",   "Corona brightness",  &L.coronaGlow, nullptr, 0.0f, 6.0f, d.coronaGlow },
                { "halo",         "Halo",               &L.halo, nullptr, 0.0f, 2.0f, d.halo },
                { "tongueLen",    "Tongue length",      &L.tongueLen, nullptr, 0.1f, 4.0f, d.tongueLen },
                { "tongueFreq",   "Tongues around",     &L.tongueFreq, nullptr, 2.0f, 60.0f, d.tongueFreq },
                { "tongueDetail", "Tongue detail",      &L.tongueDetail, nullptr, 8.0f, 160.0f, d.tongueDetail },
                { "tongueSharp",  "Tongue sharpness",   &L.tongueSharp, nullptr, 0.0f, 1.0f, d.tongueSharp },
                { "tongueSpeed",  "Animation speed",    &L.tongueSpeed, nullptr, 0.0f, 5.0f, d.tongueSpeed },
                { "flow",         "Flow outward",       &L.flow, nullptr, 0.0f, 4.0f, d.flow },
                { "flare",        "Flares (bursts)",    &L.flare, nullptr, 0.0f, 3.0f, d.flare },
                { "flareRate",    "Flare rate",         &L.flareRate, nullptr, 0.0f, 1.5f, d.flareRate },
                { "sectors",      "Flare sectors",      &L.sectors, nullptr, 2.0f, 32.0f, d.sectors },
                { "turbulence",   "Turbulence",         &L.turbulence, nullptr, 0.0f, 2.0f, d.turbulence },
                { "bloom",        "Bloom strength",     &L.bloom, nullptr, 0.0f, 1.5f, d.bloom },
                { "bloomLevels",  "Bloom size (levels)", &L.bloomLevels, nullptr, 1.0f, 11.0f, d.bloomLevels },
                { "iso",          "Exposure (ISO)",     &L.iso, nullptr, 25.0f, 800.0f, d.iso },
            };
            v.push_back ({ "bloomThreshold", "Bloom only bright parts", nullptr, &L.bloomThreshold, 0, 1, d.bloomThreshold ? 1.0f : 0.0f });
            v.push_back ({ "lensFlare", "Lens flare", nullptr, &L.lensFlare, 0, 1, d.lensFlare ? 1.0f : 0.0f });
            return v;
        }();
        return list;
    }

    static void save()
    {
        juce::XmlElement xml ("StarLook");
        for (auto& p : params())
        {
            if (p.f) xml.setAttribute (p.id, (double) *p.f);
            if (p.b) xml.setAttribute (p.id, *p.b);
        }
        file().getParentDirectory().createDirectory();
        xml.writeTo (file());
    }

    class Content : public juce::Component
    {
    public:
        Content()
        {
            for (auto& p : params())
            {
                auto row = std::make_unique<Row>();
                row->label.setText (p.label, juce::dontSendNotification);
                row->label.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
                addAndMakeVisible (row->label);
                if (p.f)
                {
                    auto* f = p.f;
                    row->slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    row->slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
                    row->slider.setRange (p.lo, p.hi, (p.hi - p.lo) / 1000.0);
                    if (p.lo > 0 && p.hi / p.lo > 50.0f) row->slider.setSkewFactorFromMidPoint (std::sqrt (p.lo * p.hi)); // только если шкала не от нуля
                    row->slider.setValue (*f, juce::dontSendNotification);
                    row->slider.setDoubleClickReturnValue (true, p.def);
                    row->slider.onValueChange = [f, s = &row->slider] { *f = (float) s->getValue(); save(); };
                    addAndMakeVisible (row->slider);
                }
                else
                {
                    auto* b = p.b;
                    row->toggle.setToggleState (*b, juce::dontSendNotification);
                    row->toggle.onClick = [b, t = &row->toggle] { *b = t->getToggleState(); save(); };
                    addAndMakeVisible (row->toggle);
                }
                rows.push_back (std::move (row));
            }
            copyButton.onClick = []
            {
                juce::String code;
                for (auto& p : params())
                    code << p.id << " = " << (p.f ? juce::String (*p.f, 4) + "f" : juce::String (*p.b ? "true" : "false")) << "; ";
                juce::SystemClipboard::copyTextToClipboard (code.trim());
            };
            resetButton.onClick = [this]
            {
                Scene3D::look() = Scene3D::StarLook {};
                save();
                for (size_t k = 0; k < rows.size(); ++k)
                {
                    const auto& p = params()[k];
                    if (p.f) rows[k]->slider.setValue (*p.f, juce::dontSendNotification);
                    if (p.b) rows[k]->toggle.setToggleState (*p.b, juce::dontSendNotification);
                }
            };
            addAndMakeVisible (copyButton);
            addAndMakeVisible (resetButton);
        }

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff15171c)); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto buttons = r.removeFromBottom (28);
            copyButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
            resetButton.setBounds (buttons.reduced (2, 0));
            r.removeFromBottom (8);
            const int h = juce::jmax (22, r.getHeight() / juce::jmax (1, (int) rows.size()));
            for (auto& row : rows)
            {
                auto line = r.removeFromTop (h);
                row->label.setBounds (line.removeFromLeft (140));
                row->slider.setBounds (line);
                row->toggle.setBounds (line);
            }
        }

    private:
        struct Row { juce::Label label; juce::Slider slider; juce::ToggleButton toggle; };
        std::vector<std::unique_ptr<Row>> rows;
        juce::TextButton copyButton { "Copy values" }, resetButton { "Reset" };
    };
};
