#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace space::plugin
{

// Временный редактор для всех синтов серии: строка выбора пресета
// + стандартный список ручек JUCE. Свой дизайн — позже.
class SynthEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SynthEditor(juce::AudioProcessor& p);
    ~SynthEditor() override;

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    void timerCallback() override;
    void refreshPresetList();

    static constexpr int kHeaderHeight = 40;

    juce::AudioProcessor& processor;
    juce::Label presetLabel { {}, "Preset" };
    juce::ComboBox presets;
    // У GenericAudioProcessorEditor своя прокрутка внутри — просто растягиваем его.
    juce::GenericAudioProcessorEditor generic;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthEditor)
};

} // namespace space::plugin
