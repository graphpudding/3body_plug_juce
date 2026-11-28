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
    viewport.setViewedComponent (&panel, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);
    strip.onSelect = [this] { panel.selectionChanged(); };
    addAndMakeVisible (strip);

    setResizable (true, true);
    setResizeLimits (820, 560, 2560, 1600);
    setSize (1180, 780);

    setGpu (processorRef.getViewState().getProperty ("gpu", false));

#if THREEBODY_DEV_HOOKS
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
        });
    }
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
    auto panelArea = getLocalBounds().reduced (14).removeFromLeft (kPanelWidth);
    viewport.setBounds (panelArea);
    strip.setBounds (panelArea.getRight() + 12, 14, getWidth() - panelArea.getRight() - 26, 34);
    panel.setSize (kPanelWidth - viewport.getScrollBarThickness(), juce::jmax (panel.getIdealHeight(), panelArea.getHeight()));
    scene.setPanelBounds (panelArea);
}
