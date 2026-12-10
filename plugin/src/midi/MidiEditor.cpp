#include "MidiEditor.h"

ThreeBodyMidiEditor::ThreeBodyMidiEditor (ThreeBodyMidiProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      scene (p),
      panel (p, [this] { scene.syncFromViewState(); }),
      strip (p)
{
    setLookAndFeel (&lnf);

    addAndMakeVisible (scene);
    panel.setDock (true);
    viewport.setViewedComponent (&panel, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);
    strip.onSelect = [this] { panel.selectionChanged(); };
    addAndMakeVisible (strip);

    setResizable (true, true);
    setResizeLimits (960, 540, 2560, 1600);
    setSize (1280, 720); // 16:9

    setGpu (processorRef.getViewState().getProperty ("gpu", false));

#if THREEBODY_DEV_HOOKS
    if (juce::SystemStats::getEnvironmentVariable ("THREEBODY_FAKE_AUDIO", {}) == "1")
    {
        processorRef.setRateAndBufferSizeDetails (48000.0, 512);
        processorRef.prepareToPlay (48000.0, 512);
        fakeAudio.p = &processorRef;
        fakeAudio.startTimerHz (200);
    }
    // THREEBODY_SCENARIO=n — сценарий при открытии; THREEBODY_SNAPSHOT=/path/shot.png — снимок окна
    if (const auto sc = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SCENARIO", {}); sc.isNotEmpty())
        processorRef.loadScenario ((tb::Scenario) juce::jlimit (0, tb::kNumScenarios - 1, sc.getIntValue()), false);
    const auto snapPath = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT", {});
    if (snapPath.isNotEmpty())
    {
        juce::Component::SafePointer<ThreeBodyMidiEditor> self (this);
        const int delayMs = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT_MS", "4000").getIntValue();
        juce::Timer::callAfterDelay (delayMs, [self, snapPath]
        {
            if (self == nullptr) return;
            const auto img = self->createComponentSnapshot (self->getLocalBounds());
            juce::File f (snapPath);
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
            const auto pimg = self->panel.createComponentSnapshot (self->panel.getLocalBounds());
            juce::File pf (snapPath.upToLastOccurrenceOf (".", false, false) + "_panel.png");
            pf.deleteFile();
            juce::FileOutputStream pout (pf);
            juce::PNGImageFormat().writeImageToStream (pimg, pout);
           #if THREEBODY_FILAMENT
            if (self->sceneDev != nullptr)
            {
                const auto dimg = self->sceneDev->createComponentSnapshot (self->sceneDev->getLocalBounds());
                juce::File df (snapPath.upToLastOccurrenceOf (".", false, false) + "_scenedev.png");
                df.deleteFile();
                juce::FileOutputStream dout (df);
                juce::PNGImageFormat().writeImageToStream (dimg, dout);
            }
           #endif
        });
    }
   #if THREEBODY_FILAMENT
    // THREEBODY_SCENE_DEV=n — открыть Scene (dev) и через полсекунды выбрать телу n первый корабль и размер 2 (как мышью)
    if (const auto dev = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SCENE_DEV", {}); dev.isNotEmpty())
    {
        sceneDev = panel.openSceneDev();
        juce::Component::SafePointer<juce::Component> content (sceneDev);
        const int row = dev.getIntValue();
        juce::Timer::callAfterDelay (500, [content, row]
        {
            if (content == nullptr) return;
            std::vector<juce::ComboBox*> combos;
            std::vector<juce::Slider*> sliders;
            std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
            {
                if (auto* cb = dynamic_cast<juce::ComboBox*> (&c)) combos.push_back (cb);
                if (auto* sl = dynamic_cast<juce::Slider*> (&c)) sliders.push_back (sl);
                for (auto* ch : c.getChildren()) walk (*ch);
            };
            walk (*content);
            if (row + 1 < (int) combos.size())
            {
                auto* cb = combos[(size_t) row + 1]; // [0] — окружение
                for (int k = 0; k < cb->getNumItems(); ++k)
                    if (cb->getItemText (k).contains ("Shuttle")) { cb->setSelectedItemIndex (k, juce::sendNotificationSync); break; }
            }
            // сначала — ручки «All scenes» (26), потом у каждого тела size и spin
            if (26 + (size_t) row * 2 < sliders.size()) sliders[26 + (size_t) row * 2]->setValue (2.0, juce::sendNotificationSync);
            if (! combos.empty()) combos[0]->setSelectedItemIndex (3, juce::sendNotificationSync);
        });
    }
   #endif
#endif
}

ThreeBodyMidiEditor::~ThreeBodyMidiEditor()
{
    glContext.detach();
    setLookAndFeel (nullptr);
}

void ThreeBodyMidiEditor::setGpu (bool on)
{
    if (on && ! glContext.isAttached())
        glContext.attachTo (*this);
    else if (! on && glContext.isAttached())
        glContext.detach();
}

void ThreeBodyMidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
}

void ThreeBodyMidiEditor::paintOverChildren (juce::Graphics& g)
{
    auto r = viewport.getBounds().toFloat();
    g.setColour (theme::line);
    g.drawRoundedRectangle (r.expanded (0.5f), 10.0f, 1.0f);
}

void ThreeBodyMidiEditor::resized()
{
    scene.setBounds (getLocalBounds());
    if (panel.isDock())
    {
        auto panelArea = getLocalBounds().reduced (10).removeFromBottom (kDockHeight);
        viewport.setBounds (panelArea);
        strip.setBounds (14, 14, getWidth() - 28, 34);
        panel.setSize (juce::jmax (panel.getIdealWidth(), panelArea.getWidth()), panelArea.getHeight() - viewport.getScrollBarThickness());
        scene.setPanelBounds (panelArea);
        return;
    }
    auto panelArea = getLocalBounds().reduced (14).removeFromLeft (kPanelWidth);
    viewport.setBounds (panelArea);
    strip.setBounds (panelArea.getRight() + 12, 14, getWidth() - panelArea.getRight() - 26, 34);
    panel.setSize (kPanelWidth - viewport.getScrollBarThickness(), juce::jmax (panel.getIdealHeight(), panelArea.getHeight()));
    scene.setPanelBounds (panelArea);
}
