#pragma once

// 3Body MIDI 3D: dev-панель Scene — вид тел текущего сценария из библиотеки Celestial (ui3d/Celestial.h):
// окружение сценария, у каждого тела — ассет (звезда / планета / корабль), размер, вращение; ниже — общие ручки.
// Правки сразу видны на сцене и сохраняются в <app data>/3BodyMIDI3D/visuals.json.
// Опоры сцены (третья строка тела, Space rings): размер нотного поля, форма и размер орбиты — от них считаются
// ручки в карточке тела (100 % = опора). Меняют ноты и физику: правка пересобирает сцену.
// Planets / Math — в какой список меню сцен попадает текущая сцена (нажать ещё раз — убрать: сцена — в Old).
// «Copy values» — JSON в буфер обмена: вставить в kDefaults (Celestial.cpp) — станет видом по умолчанию.

#include <JuceHeader.h>
#include <functional>
#include "Celestial.h"
#include "ui/SceneSource.h"
#include "core/Scenarios.h"
#include "core/OrbitControl.h"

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
                source.sceneBaseChanged(); // опоры — снова как в сценарии
                rebuild();
            };
            for (auto [b, l] : { std::pair { &planetsButton, celestial::SceneList::Planets },
                                 std::pair { &mathButton, celestial::SceneList::Math } })
            {
                b->setClickingTogglesState (false);
                b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3d6fb4));
                b->onClick = [this, b, l]
                {
                    const int key = source.sceneKey();
                    if (key < 0 || key >= tb::kNumScenarios) return;
                    celestial::Visuals::get().setList (key, b->getToggleState() ? celestial::SceneList::None : l);
                    showList();
                };
            }
            listLabel.setText ("Scene menu", juce::dontSendNotification);
            for (auto* c : { (juce::Component*) &folderButton, (juce::Component*) &folderLabel, (juce::Component*) &sceneLabel,
                             (juce::Component*) &envLabel, (juce::Component*) &envBox, (juce::Component*) &copyButton,
                             (juce::Component*) &resetSceneButton, (juce::Component*) &listLabel,
                             (juce::Component*) &planetsButton, (juce::Component*) &mathButton })
                addAndMakeVisible (c);
            for (auto* l : { &folderLabel, &sceneLabel, &envLabel, &listLabel }) l->setColour (juce::Label::textColourId, juce::Colours::lightgrey);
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
            r.removeFromTop (4);
            auto lists = r.removeFromTop (24);
            listLabel.setBounds (lists.removeFromLeft (100));
            planetsButton.setBounds (lists.removeFromLeft (lists.getWidth() / 2).reduced (2, 0));
            mathButton.setBounds (lists.reduced (2, 0));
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
            juce::Slider field, orbitE, orbitSize;            // опоры
            juce::Label fieldLabel, orbitELabel, orbitSizeLabel;
            std::vector<juce::Component*> all()
            {
                return { &pick, &label, &asset, &size, &spin, &sizeLabel, &spinLabel,
                         &field, &orbitE, &orbitSize, &fieldLabel, &orbitELabel, &orbitSizeLabel };
            }
        };
        struct TweakRow { juce::Label label; juce::Slider slider; float* value = nullptr; };

        SceneSource& source;
        std::function<void (int)> select;
        juce::TextButton folderButton { "Folder..." }, copyButton { "Copy values" }, resetSceneButton { "Reset this scene" };
        juce::Label folderLabel, sceneLabel, envLabel, listLabel;
        juce::TextButton planetsButton { "Planets" }, mathButton { "Math" };
        juce::ComboBox envBox;
        juce::Viewport viewport;
        juce::Component list;
        juce::Label tweaksHeader;
        juce::Label spaceLabel;
        juce::Slider spaceSlider;
        juce::Label scaleLabel;
        juce::Slider scaleSlider;
        juce::TextButton camSetButton { "Camera -> scene" }, camClearButton { "Clear scene camera" };
        int shownVisGen = 0;
        std::vector<std::unique_ptr<BodyRow>> bodies;
        std::vector<std::unique_ptr<TweakRow>> tweaks;
        std::unique_ptr<juce::FileChooser> chooser;
        int shownKey = -2, shownCount = -1, shownGen = -1, shownListsGen = -1;
        bool building = false;

        void timerCallback() override
        {
            const auto& lib = celestial::Library::get();
            const auto& vis = celestial::Visuals::get();
            if (vis.generation() != shownVisGen) // живой файл перечитан — ручки по новым значениям
            {
                shownVisGen = vis.generation();
                for (auto& t : tweaks) t->slider.setValue (*t->value, juce::dontSendNotification);
                rebuild();
            }
            else if (source.sceneKey() != shownKey || source.getBaseSystem().count != shownCount || lib.generation() != shownGen)
                rebuild();
            else if (celestial::Visuals::get().listsGeneration() != shownListsGen)
                showList();
        }

        // Planets / Math: подсвечен список, где сейчас сцена
        void showList()
        {
            const int key = source.sceneKey();
            const bool valid = key >= 0 && key < tb::kNumScenarios;
            const auto l = valid ? celestial::Visuals::get().listOf (key) : celestial::SceneList::None;
            planetsButton.setToggleState (l == celestial::SceneList::Planets, juce::dontSendNotification);
            mathButton.setToggleState (l == celestial::SceneList::Math, juce::dontSendNotification);
            planetsButton.setEnabled (valid);
            mathButton.setEnabled (valid);
            shownListsGen = celestial::Visuals::get().listsGeneration();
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
                { "All bodies size x", &t.bodyScale, 0.2f, 10.0f, d.bodyScale },
                { "Camera FOV (rad)", &t.fov, 0.15f, 1.8f, d.fov },
                { "Frame shift X", &t.panX, -0.6f, 0.6f, d.panX },
                { "Frame shift Y", &t.panY, -0.6f, 0.6f, d.panY },
                { "Camera fly-around (rad/s)", &t.camSpin, -0.5f, 0.5f, d.camSpin },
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
            showList();

            envBox.clear (juce::dontSendNotification);
            envBox.addItem ("Default", 1);
            for (int e = 0; e < (int) lib.envs.size(); ++e) envBox.addItem (lib.envs[(size_t) e].name, 2 + e);
            const int env = sv != nullptr ? lib.findEnv (sv->env) : -1;
            envBox.setSelectedId (env >= 0 ? 2 + env : 1, juce::dontSendNotification);

            for (auto& b : bodies)
                for (auto* c : b->all())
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
                buildBase (*row, i, bv, base);
                for (auto* c : row->all())
                    list.addAndMakeVisible (c);
                bodies.push_back (std::move (row));
            }
            // опора колец Space
            spaceLabel.setText ("Space rings x (reference)", juce::dontSendNotification);
            spaceLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
            slider (spaceSlider, 0.1, 20.0, sv != nullptr ? sv->space : 1.0f, 1.0);
            spaceSlider.setSkewFactorFromMidPoint (1.0);
            baseKnob (spaceSlider, [this] (double v) { celestial::Visuals::get().edit (source.sceneKey(), 0).space = (float) v; });
            list.addAndMakeVisible (spaceLabel);
            list.addAndMakeVisible (spaceSlider);
            // вид сцены (не опоры): размер всех её тел, камера
            scaleLabel.setText ("Scene bodies size x", juce::dontSendNotification);
            scaleLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
            slider (scaleSlider, 0.2, 10.0, sv != nullptr ? sv->scale : 1.0f, 1.0);
            scaleSlider.setSkewFactorFromMidPoint (1.0);
            scaleSlider.onValueChange = [this]
            {
                if (building) return;
                celestial::Visuals::get().edit (source.sceneKey(), 0).scale = (float) scaleSlider.getValue();
                celestial::Visuals::get().save();
            };
            camSetButton.setTooltip ("Remember the current camera position as this scene's framing");
            camSetButton.onClick = [this]
            {
                const auto v = source.getViewState();
                auto& cam = celestial::Visuals::get().edit (source.sceneKey(), 0).cam;
                cam.alpha = { true, (float) (double) v.getProperty ("camAlpha", 1.1) };
                cam.beta = { true, (float) (double) v.getProperty ("camBeta", 1.19) };
                cam.radius = { true, (float) (double) v.getProperty ("camRadius", 70.0) };
                celestial::Visuals::get().save();
            };
            camClearButton.onClick = [this]
            {
                celestial::Visuals::get().edit (source.sceneKey(), 0).cam = {};
                celestial::Visuals::get().save();
            };
            for (auto* c : { (juce::Component*) &scaleLabel, (juce::Component*) &scaleSlider,
                             (juce::Component*) &camSetButton, (juce::Component*) &camClearButton })
                list.addAndMakeVisible (c);
            building = false;
            layoutList();
        }

        // опора: значение пишется сразу, сцена пересобирается по отпусканию (или сразу — клавиатура, двойной клик)
        void baseKnob (juce::Slider& s, std::function<void (double)> write)
        {
            auto apply = [this] { celestial::Visuals::get().save(); source.sceneBaseChanged(); };
            s.onValueChange = [this, &s, write, apply]
            {
                if (building) return;
                write (s.getValue());
                if (! s.isMouseButtonDown()) apply();
            };
            s.onDragEnd = apply;
        }

        // третья строка тела: опоры поля (носитель) и орбиты (тело с ручками орбиты)
        void buildBase (BodyRow& row, int i, const celestial::BodyVis& bv, const tb::BodySystem& base)
        {
            row.fieldLabel.setText ("field", juce::dontSendNotification);
            row.orbitELabel.setText ("orb e", juce::dontSendNotification);
            row.orbitSizeLabel.setText ("orb x", juce::dontSendNotification);
            for (auto* l : { &row.fieldLabel, &row.orbitELabel, &row.orbitSizeLabel })
                l->setColour (juce::Label::textColourId, juce::Colour (0xff8fb3e0));
            const bool carrier = base[i].role == tb::Role::Carrier;
            const auto orbit = tb::measureOrbit (base, i);
            const bool hasOrbit = orbit.valid && ! base[i].orbitRoot;
            const double e0 = juce::jlimit (0.0, tb::kOrbitShapeMax, orbit.e);

            slider (row.field, 0.1, 20.0, bv.field, 1.0);
            row.field.setSkewFactorFromMidPoint (1.0);
            row.field.setTooltip ("Reference size of this note field (x auto). The Rings knob of the body card is x this");
            slider (row.orbitE, 0.0, tb::kOrbitShapeMax, bv.orbitShape >= 0 ? bv.orbitShape : e0, e0);
            row.orbitE.setTooltip ("Reference orbit shape (e): where the Shape knob starts. Double-click: as in the scenario");
            slider (row.orbitSize, 0.25, 8.0, bv.orbitSize, 1.0);
            row.orbitSize.setSkewFactorFromMidPoint (1.0);
            row.orbitSize.setTooltip ("Reference orbit size (x the scenario's). The Size knob of the body card is x this");
            row.field.setEnabled (carrier);
            row.orbitE.setEnabled (hasOrbit);
            row.orbitSize.setEnabled (hasOrbit);

            auto body = [this, i] () -> celestial::BodyVis& { return celestial::Visuals::get().edit (source.sceneKey(), i + 1).bodies[(size_t) i]; };
            baseKnob (row.field, [body] (double v) { body().field = (float) v; });
            baseKnob (row.orbitE, [body, e0] (double v) { body().orbitShape = std::abs (v - e0) < 1e-4 ? -1.0f : (float) v; });
            baseKnob (row.orbitSize, [body] (double v) { body().orbitSize = (float) v; });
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
                auto r3 = juce::Rectangle<int> (24, y + 48, w - 24, 22);
                const int third = r3.getWidth() / 3;
                for (auto [l, sl] : { std::pair { &b->fieldLabel, &b->field }, std::pair { &b->orbitELabel, &b->orbitE },
                                      std::pair { &b->orbitSizeLabel, &b->orbitSize } })
                {
                    auto c = r3.removeFromLeft (third);
                    l->setBounds (c.removeFromLeft (40));
                    sl->setBounds (c);
                }
                y += 78;
            }
            spaceLabel.setBounds (0, y, 170, 22);
            spaceSlider.setBounds (170, y, w - 170, 22);
            y += 26;
            scaleLabel.setBounds (0, y, 170, 22);
            scaleSlider.setBounds (170, y, w - 170, 22);
            y += 26;
            camSetButton.setBounds (0, y, w / 2 - 2, 24);
            camClearButton.setBounds (w / 2 + 2, y, w / 2 - 2, 24);
            y += 28;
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
