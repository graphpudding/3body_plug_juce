#pragma once

#include "MidiProcessor.h"
#include <functional>
#include <memory>
#include <vector>

// Боковая панель 3Body MIDI (как у Pad): симуляция, вид, ноты, MIDI, карточки тел.
class MidiPanel : public juce::Component,
                  private juce::ChangeListener,
                  private juce::Timer
{
public:
    MidiPanel (ThreeBodyMidiProcessor&, std::function<void()> onViewChanged);
    ~MidiPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    int getIdealHeight() const { return idealHeight; }

    std::function<void (bool)> onGpuToggled;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Row
    {
        enum Kind { Header, Labelled, Single, Pair } kind = Single;
        juce::String text;
        juce::Component* a = nullptr;
        juce::Component* b = nullptr;
        int height = 26;
    };

    class BodyCard;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void rebuildBodies();
    void refreshSystemControls();
    void layoutRows();

    juce::Slider& makeSlider (const char* paramId, const juce::String& label);
    juce::ToggleButton& makeToggle (const char* paramId, const juce::String& label);
    juce::ComboBox& makeCombo (const char* paramId, const juce::String& label);
    void header (const juce::String& text);

    ThreeBodyMidiProcessor& processor;
    std::function<void()> onViewChanged;

    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<std::unique_ptr<SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::vector<std::unique_ptr<ComboAttachment>> comboAttachments;
    std::vector<Row> rows;

    juce::ComboBox scenarioBox;
    juce::TextButton playButton { "Pause" }, resetButton { "Reset" };
    juce::ToggleButton randomizeToggle { "Random parameters" };
    juce::ToggleButton trailsToggle { "Show trails" }, gridToggle { "Reference grid" },
                       topViewToggle { "Top view" }, gpuToggle { "GPU acceleration" };
    juce::Slider trailLength;
    std::unique_ptr<ButtonAttachment> playAttachment;

    std::vector<std::unique_ptr<BodyCard>> cards;
    SceneSnapshot snap;
    int idealHeight = 600;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiPanel)
};
