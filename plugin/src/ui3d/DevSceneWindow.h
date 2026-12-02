#pragma once

// 3Body MIDI 3D: dev-панель Scene — вид тел текущего сценария из библиотеки Celestial (ui3d/Celestial.h):
// окружение сценария, у каждого тела — ассет (звезда / планета / корабль), размер, вращение; ниже — общие ручки.
// Правки сразу видны на сцене и сохраняются в <app data>/3BodyMIDI3D/visuals.json.
// «Copy values» — JSON в буфер обмена: вставить в kDefaults (Celestial.cpp) — станет видом по умолчанию.

#include <JuceHeader.h>
#include <functional>
#include "Celestial.h"
#include "ui/SceneSource.h"
#include "core/Scenarios.h"

class DevSceneWindow : public juce::DocumentWindow
{
public:
    // select — выделить тело на сцене (кольцо вокруг), как клик по нему
    DevSceneWindow (SceneSource& src, std::function<void (int)> select)
        : juce::DocumentWindow ("Scene (dev)", juce::Colour (0xff15171c), juce::DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (src, std::move (select)), true);
        setResizable (true, false);
        centreWithSize (560, 820);
        setAlwaysOnTop (true);
        setVisible (true);
    }

    void closeButtonPressed() override { setVisible (false); }

private:
    class Content : public juce::Component, private juce::Timer
    {
    public:
        Content (SceneSource& s, std::function<void (int)> sel) : source (s), select (std::move (sel))
        {
            folderButton.onClick = [this] { chooseFolder(); };
            copyButton.onClick = [] { juce::SystemClipboard::copyTextToClipboard (celestial::Visuals::get().toJson()); };
            resetSceneButton.onClick = [this]
            {
                celestial::Visuals::get().scenes.erase (source.sceneKey());
                celestial::Visuals::get().save();
                rebuild();
            };
            for (auto* c : { (juce::Component*) &folderButton, (juce::Component*) &folderLabel, (juce::Component*) &sceneLabel,
                             (juce::Component*) &envLabel, (juce::Component*) &envBox, (juce::Component*) &copyButton,
                             (juce::Component*) &resetSceneButton })
                addAndMakeVisible (c);
            for (auto* l : { &folderLabel, &sceneLabel, &envLabel }) l->setColour (juce::Label::textColourId, juce::Colours::lightgrey);
            envLabel.setText ("Environment", juce::dontSendNotification);
            envBox.onChange = [this]
            {
                if (building) return;
                const auto& lib = celestial::Library::get();
                const int id = envBox.getSelectedId();
                auto& sv = celestial::Visuals::get().edit (source.sceneKey(), 0);
                sv.env = id >= 2 && id - 2 < (int) lib.envs.size() ? lib.envs[(size_t) id - 2].id : juce::String();
                celestial::Visuals::get().save();
            };
            viewport.setViewedComponent (&list, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
            buildTweaks();
            rebuild();
            startTimerHz (4);
        }

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff15171c)); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto top = r.removeFromTop (24);
            folderButton.setBounds (top.removeFromRight (90));
            folderLabel.setBounds (top);
            r.removeFromTop (4);
            sceneLabel.setBounds (r.removeFromTop (22));
            auto env = r.removeFromTop (24);
            envLabel.setBounds (env.removeFromLeft (100));
            envBox.setBounds (env);
            r.removeFromTop (6);
            auto buttons = r.removeFromBottom (28);
            copyButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
            resetSceneButton.setBounds (buttons.reduced (2, 0));
            r.removeFromBottom (6);
            viewport.setBounds (r);
            layoutList();
        }

    private:
        struct BodyRow
        {
            juce::TextButton pick { "o" };
            juce::Label label;
            juce::ComboBox asset;
            juce::Slider size, spin;
            juce::Label sizeLabel, spinLabel;
        };
        struct TweakRow { juce::Label label; juce::Slider slider; float* value = nullptr; };

        SceneSource& source;
        std::function<void (int)> select;
        juce::TextButton folderButton { "Folder..." }, copyButton { "Copy values" }, resetSceneButton { "Reset this scene" };
        juce::Label folderLabel, sceneLabel, envLabel;
        juce::ComboBox envBox;
        juce::Viewport viewport;
        juce::Component list;
        juce::Label tweaksHeader;
        std::vector<std::unique_ptr<BodyRow>> bodies;
        std::vector<std::unique_ptr<TweakRow>> tweaks;
        std::unique_ptr<juce::FileChooser> chooser;
        int shownKey = -2, shownCount = -1, shownGen = -1;
        bool building = false;

        void timerCallback() override
        {
            const auto& lib = celestial::Library::get();
            if (source.sceneKey() != shownKey || source.getBaseSystem().count != shownCount || lib.generation() != shownGen)
                rebuild();
        }

        void chooseFolder()
        {
            chooser = std::make_unique<juce::FileChooser> ("Celestial asset library (folder with documentation/asset_manifest.json)",
                                                           celestial::Library::get().root());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& fc)
                                  {
                                      const auto dir = fc.getResult();
                                      if (dir != juce::File()) celestial::Library::get().setRoot (dir);
                                      rebuild();
                                  });
        }

        static void slider (juce::Slider& s, double lo, double hi, double value, double def)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
            s.setRange (lo, hi, 0.001); // шаг 0.001: умолчания (1.0, 0.07…) — ровно, без 1.0016
            s.setValue (value, juce::dontSendNotification);
            s.setDoubleClickReturnValue (true, def);
        }

        void buildTweaks()
        {
            auto& t = celestial::Visuals::get().tweaks;
            const celestial::Tweaks d;
            struct P { const char* label; float* v; float lo, hi, def; };
            const P ps[] {
                { "Bloom", &t.bloom, 0.0f, 1.0f, d.bloom },
                { "Fill light IBL (x1000)", &t.ibl, 0.0f, 40.0f, d.ibl },
                { "Star light x", &t.starLight, 0.0f, 4.0f, d.starLight },
                { "Soft terminator", &t.term, 0.0f, 1.0f, d.term },
                { "Star brightness x", &t.starK, 0.0f, 5.0f, d.starK },
                { "Corona x", &t.coronaK, 0.0f, 8.0f, d.coronaK },
                { "Atmosphere x", &t.atmoK, 0.0f, 8.0f, d.atmoK },
                { "Note shells/rings", &t.layers, 0.0f, 3.0f, d.layers },
                { "Ship size x", &t.shipSize, 0.5f, 8.0f, d.shipSize },
                { "Ship key light (x1000 lx)", &t.shipKey, 0.0f, 500.0f, d.shipKey },
                { "Ship fill light (x1000 lx)", &t.shipFill, 0.0f, 120.0f, d.shipFill },
                { "Ship rim x", &t.rimK, 0.0f, 4.0f, d.rimK },
                { "Ship self light", &t.selfIllum, 0.0f, 0.6f, d.selfIllum },
                { "Ship back halo", &t.halo, 0.0f, 1.0f, d.halo },
                { "Nav lights", &t.nav, 0.0f, 30.0f, d.nav },
                { "Engines", &t.engine, 0.0f, 8.0f, d.engine },
                { "Engine flame", &t.flame, 0.0f, 6.0f, d.flame },
                { "Flame length", &t.flameLen, 0.2f, 4.0f, d.flameLen },
                { "Ship trail", &t.trail, 0.0f, 5.0f, d.trail },
                { "Trail length x", &t.trailLen, 0.1f, 4.0f, d.trailLen },
                { "Sky nebula", &t.skyBrightness, 0.0f, 8.0f, d.skyBrightness },
                { "Sky stars", &t.starBrightness, 0.0f, 10.0f, d.starBrightness },
                { "Sky star density", &t.starDensity, 0.0f, 6.0f, d.starDensity },
                { "Sky star size", &t.starSize, 0.005f, 0.2f, d.starSize },
                { "Sky yaw (deg)", &t.skyYaw, -180.0f, 180.0f, d.skyYaw },
                { "Sky pitch (deg)", &t.skyPitch, -90.0f, 90.0f, d.skyPitch },
            };
            tweaksHeader.setText ("All scenes", juce::dontSendNotification);
            tweaksHeader.setColour (juce::Label::textColourId, juce::Colours::white);
            list.addAndMakeVisible (tweaksHeader);
            for (const auto& p : ps)
            {
                auto row = std::make_unique<TweakRow>();
                row->value = p.v;
                row->label.setText (p.label, juce::dontSendNotification);
                row->label.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
                slider (row->slider, p.lo, p.hi, *p.v, p.def);
                row->slider.onValueChange = [v = p.v, s = &row->slider] { *v = (float) s->getValue(); celestial::Visuals::get().save(); };
                list.addAndMakeVisible (row->label);
                list.addAndMakeVisible (row->slider);
                tweaks.push_back (std::move (row));
            }
        }

        static juce::String roleName (const tb::Body& b)
        {
            if (b.star) return "star";
            return b.role == tb::Role::Carrier ? "carrier" : "extractor";
        }

        void rebuild()
        {
            building = true;
            const auto& lib = celestial::Library::get();
            const auto& base = source.getBaseSystem();
            const int key = source.sceneKey();
            shownKey = key; shownCount = base.count; shownGen = lib.generation();

            folderLabel.setText (lib.ok() ? lib.root().getFullPathName()
                                          : juce::String ("No library: choose the celestial_asset_library folder"),
                                 juce::dontSendNotification);
            sceneLabel.setText (key >= 0 && key < tb::kNumScenarios ? juce::String ("Scenario: ") + tb::scenarioLabel ((tb::Scenario) key)
                                                                    : juce::String ("Scenario: -"),
                                juce::dontSendNotification);
            const auto* sv = celestial::Visuals::get().find (key);

            envBox.clear (juce::dontSendNotification);
            envBox.addItem ("Default", 1);
            for (int e = 0; e < (int) lib.envs.size(); ++e) envBox.addItem (lib.envs[(size_t) e].name, 2 + e);
            const int env = sv != nullptr ? lib.findEnv (sv->env) : -1;
            envBox.setSelectedId (env >= 0 ? 2 + env : 1, juce::dontSendNotification);

            for (auto& b : bodies)
                for (auto* c : { (juce::Component*) &b->pick, (juce::Component*) &b->label, (juce::Component*) &b->asset,
                                 (juce::Component*) &b->size, (juce::Component*) &b->spin, (juce::Component*) &b->sizeLabel,
                                 (juce::Component*) &b->spinLabel })
                    list.removeChildComponent (c);
            bodies.clear();
            for (int i = 0; i < base.count; ++i)
            {
                auto row = std::make_unique<BodyRow>();
                const celestial::BodyVis bv = sv != nullptr && i < (int) sv->bodies.size() ? sv->bodies[(size_t) i] : celestial::BodyVis {};
                row->label.setText (juce::String (i + 1) + "  " + juce::String (base[i].name) + "  (" + roleName (base[i]) + ")",
                                    juce::dontSendNotification);
                row->label.setColour (juce::Label::textColourId,
                                      juce::Colour::fromFloatRGBA (base[i].color[0], base[i].color[1], base[i].color[2], 1.0f)
                                          .interpolatedWith (juce::Colours::white, 0.4f));
                row->pick.setTooltip ("Select this body on the scene");
                row->pick.onClick = [this, i] { if (select) select (i); };
                row->asset.addItem ("Default", 1);
                const celestial::Cat cats[] { celestial::Cat::Star, celestial::Cat::Planet, celestial::Cat::Ship };
                const char* heads[] { "Stars", "Planets", "Spacecraft" };
                for (int c = 0; c < 3; ++c)
                {
                    row->asset.addSectionHeading (heads[c]);
                    for (int a = 0; a < (int) lib.assets.size(); ++a)
                        if (lib.assets[(size_t) a].cat == cats[c])
                            row->asset.addItem (lib.assets[(size_t) a].id.fromFirstOccurrenceOf ("_", false, false) + "  "
                                                    + lib.assets[(size_t) a].name, 2 + a);
                }
                const int a = lib.find (bv.asset);
                row->asset.setSelectedId (a >= 0 ? 2 + a : 1, juce::dontSendNotification);
                row->asset.onChange = [this, i, c = &row->asset]
                {
                    if (building) return;
                    const auto& l = celestial::Library::get();
                    const int id = c->getSelectedId();
                    auto& v = celestial::Visuals::get().edit (source.sceneKey(), i + 1);
                    v.bodies[(size_t) i].asset = id >= 2 && id - 2 < (int) l.assets.size() ? l.assets[(size_t) id - 2].id : juce::String();
                    celestial::Visuals::get().save();
                };
                row->sizeLabel.setText ("size", juce::dontSendNotification);
                row->spinLabel.setText ("spin", juce::dontSendNotification);
                for (auto* l : { &row->sizeLabel, &row->spinLabel }) l->setColour (juce::Label::textColourId, juce::Colours::grey);
                slider (row->size, 0.2, 25.0, bv.size, 1.0);
                row->size.setSkewFactorFromMidPoint (1.0);
                slider (row->spin, 0.0, 5.0, bv.spin, 1.0);
                row->size.onValueChange = [this, i, s = &row->size]
                {
                    auto& v = celestial::Visuals::get().edit (source.sceneKey(), i + 1);
                    v.bodies[(size_t) i].size = (float) s->getValue();
                    celestial::Visuals::get().save();
                };
                row->spin.onValueChange = [this, i, s = &row->spin]
                {
                    auto& v = celestial::Visuals::get().edit (source.sceneKey(), i + 1);
                    v.bodies[(size_t) i].spin = (float) s->getValue();
                    celestial::Visuals::get().save();
                };
                for (auto* c : { (juce::Component*) &row->pick, (juce::Component*) &row->label, (juce::Component*) &row->asset,
                                 (juce::Component*) &row->size, (juce::Component*) &row->spin, (juce::Component*) &row->sizeLabel,
                                 (juce::Component*) &row->spinLabel })
                    list.addAndMakeVisible (c);
                bodies.push_back (std::move (row));
            }
            building = false;
            layoutList();
        }

        void layoutList()
        {
            const int w = juce::jmax (300, viewport.getWidth() - viewport.getScrollBarThickness());
            int y = 0;
            for (auto& b : bodies)
            {
                auto r = juce::Rectangle<int> (0, y, w, 24);
                b->pick.setBounds (r.removeFromLeft (24).reduced (2));
                b->label.setBounds (r.removeFromLeft (juce::jmin (220, w / 2 - 24)));
                b->asset.setBounds (r.reduced (2, 1));
                auto r2 = juce::Rectangle<int> (24, y + 24, w - 24, 22);
                const int half = r2.getWidth() / 2;
                auto left = r2.removeFromLeft (half);
                b->sizeLabel.setBounds (left.removeFromLeft (36));
                b->size.setBounds (left);
                b->spinLabel.setBounds (r2.removeFromLeft (36));
                b->spin.setBounds (r2);
                y += 54;
            }
            y += 8;
            tweaksHeader.setBounds (0, y, w, 22);
            y += 24;
            for (auto& t : tweaks)
            {
                t->label.setBounds (0, y, 170, 22);
                t->slider.setBounds (170, y, w - 170, 22);
                y += 24;
            }
            list.setSize (w, y + 4);
        }
    };
};
