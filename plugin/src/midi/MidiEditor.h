#pragma once

#include "MidiProcessor.h"
#include "MidiPanel.h"
#include "BodyStrip.h"
#include "ui/Theme.h"
#include "ui/SceneView.h"

class ThreeBodyMidiEditor : public juce::AudioProcessorEditor
{
public:
    explicit ThreeBodyMidiEditor (ThreeBodyMidiProcessor&);
    ~ThreeBodyMidiEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    void setGpu (bool on);

    ThreeBodyMidiProcessor& processorRef;
    ThemeLookAndFeel lnf;
    SceneView scene;
    MidiPanel panel;
    BodyStrip strip;
    juce::Viewport viewport;
    juce::OpenGLContext glContext;

    static constexpr int kPanelWidth = 270;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyMidiEditor)
};
