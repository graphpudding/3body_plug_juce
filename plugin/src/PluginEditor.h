#pragma once

#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/SceneView.h"
#include "ui/ControlPanel.h"

class ThreeBodyPadEditor : public juce::AudioProcessorEditor
{
public:
    explicit ThreeBodyPadEditor (ThreeBodyPadProcessor&);
    ~ThreeBodyPadEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    void setGpu (bool on);

    ThreeBodyPadProcessor& processorRef;
    ThemeLookAndFeel lnf;
    SceneView scene;
    ControlPanel panel;
    juce::Viewport viewport;
    juce::OpenGLContext glContext;

    static constexpr int kPanelWidth = 270;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyPadEditor)
};
