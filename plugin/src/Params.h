#pragma once

#include <JuceHeader.h>
#include "core/Music.h"

// ID параметров (APVTS). Меняя ID, ломаешь автоматизацию в старых проектах.
namespace pid {
inline constexpr const char* run         = "run";
inline constexpr const char* timeSpeed   = "timeSpeed";
inline constexpr const char* syncBpm     = "syncBpm";
inline constexpr const char* noteMode    = "noteMode";
inline constexpr const char* glideRange  = "glideRange";
inline constexpr const char* scale       = "scale";
inline constexpr const char* root        = "root";
inline constexpr const char* bandWidth   = "bandWidth";
inline constexpr const char* fieldRadius = "fieldRadius";
inline constexpr const char* voidNote    = "voidNote";
inline constexpr const char* mix         = "mix";
inline constexpr const char* inputGain   = "inputGain";
inline constexpr const char* decay       = "decay";
inline constexpr const char* brightness  = "brightness";
inline constexpr const char* attack      = "attack";
inline constexpr const char* release     = "release";
inline constexpr const char* output      = "output";
} // namespace pid

inline juce::String midiNoteName (int m)
{
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((m % 12) + 12) % 12]) + juce::String (m / 12 - 1);
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto seconds = [] (float v, int) { return v < 1.0f ? String (roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"; };
    auto db = [] (float v, int) { return String (v, 1) + " dB"; };
    auto pct = [] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; };
    auto note = [] (int v, int) { return midiNoteName (v); };

    StringArray scales;
    for (int i = 0; i < tb::kNumScales; ++i)
        scales.add (tb::scaleName (i));

    auto skewed = [] (float lo, float hi, float centre)
    {
        NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (centre);
        return r;
    };

    // ── симуляция ──
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { pid::run, 1 }, "Run", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::timeSpeed, 1 }, "Time speed",
        skewed (0.0f, 20.0f, 2.0f), 1.0f, AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { pid::syncBpm, 1 }, "Sync to BPM", false));

    // ── музыка ──
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { pid::noteMode, 1 }, "Note mode",
        StringArray { "Quantized", "Glide", "Wave" }, 0));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { pid::glideRange, 1 }, "Glide range", 2, 48, 12,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { pid::scale, 1 }, "Default scale", scales, 4));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { pid::root, 1 }, "Root", 24, 72, 48,
        AudioParameterIntAttributes().withStringFromValueFunction (note)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::bandWidth, 1 }, "Band width",
        NormalisableRange<float> (0.2f, 3.0f, 0.01f), 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::fieldRadius, 1 }, "Field radius",
        NormalisableRange<float> (8.0f, 120.0f, 1.0f), 40.0f));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { pid::voidNote, 1 }, "Void note", 21, 84, 36,
        AudioParameterIntAttributes().withStringFromValueFunction (note)));

    // ── звук ──
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::mix, 1 }, "Mix",
        NormalisableRange<float> (0.0f, 1.0f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::inputGain, 1 }, "Input gain",
        NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::decay, 1 }, "Decay",
        skewed (0.2f, 20.0f, 3.0f), 4.0f, AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::brightness, 1 }, "Brightness",
        NormalisableRange<float> (0.0f, 1.0f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::attack, 1 }, "Attack",
        skewed (0.005f, 5.0f, 0.5f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::release, 1 }, "Release",
        skewed (0.05f, 10.0f, 1.5f), 2.5f, AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { pid::output, 1 }, "Output",
        NormalisableRange<float> (-36.0f, 12.0f, 0.1f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));

    return layout;
}
