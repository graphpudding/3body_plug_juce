#pragma once

#include <JuceHeader.h>
#include "core/Music.h"

// ID параметров 3Body MIDI (APVTS). Меняя ID, ломаешь автоматизацию в старых проектах.
namespace mid {
inline constexpr const char* run         = "run";
inline constexpr const char* timeSpeed   = "timeSpeed";
inline constexpr const char* syncBpm     = "syncBpm";
inline constexpr const char* followPlay  = "followTransport";
inline constexpr const char* scale       = "scale";
inline constexpr const char* root        = "root";
inline constexpr const char* bandWidth   = "bandWidth";
inline constexpr const char* fieldRadius = "fieldRadius";
inline constexpr const char* snap        = "snap";
inline constexpr const char* glide       = "glide";
inline constexpr const char* outMode     = "outMode";
inline constexpr const char* bendRange   = "bendRange";
inline constexpr const char* outside     = "outside";
inline constexpr const char* voidNote    = "voidNote";
inline constexpr const char* velocity    = "velocity";
inline constexpr const char* ccProximity = "ccProximity";
inline constexpr const char* ccSpeed     = "ccSpeed";

inline juce::String noteName (int m)
{
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((m % 12) + 12) % 12]) + juce::String (m / 12 - 1);
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto note = [] (int v, int) { return noteName (v); };
    auto ccText = [] (int v, int) { return v == 0 ? String ("Off") : "CC " + String (v); };

    StringArray scales;
    for (int i = 0; i < tb::kNumScales; ++i)
        scales.add (tb::scaleName (i));

    NormalisableRange<float> speedRange (0.0f, 20.0f);
    speedRange.setSkewForCentre (2.0f);
    NormalisableRange<float> glideRange (0.0f, 1000.0f, 1.0f);
    glideRange.setSkewForCentre (120.0f);

    // ── симуляция ──
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { run, 1 }, "Run", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { timeSpeed, 1 }, "Time speed", speedRange, 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { syncBpm, 1 }, "Sync to BPM", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { followPlay, 1 }, "Play with transport", false));

    // ── ноты ──
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { scale, 1 }, "Default scale", scales, 4));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { root, 1 }, "Root", 24, 72, 48,
        AudioParameterIntAttributes().withStringFromValueFunction (note)));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { bandWidth, 1 }, "Band width",
        NormalisableRange<float> (0.2f, 3.0f, 0.01f), 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { fieldRadius, 1 }, "Field radius",
        NormalisableRange<float> (8.0f, 120.0f, 1.0f), 40.0f));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { snap, 1 }, "Snap",
        NormalisableRange<float> (0.0f, 1.0f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; })));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { glide, 1 }, "Glide", glideRange, 120.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " ms"; })));

    // ── MIDI ──
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { outMode, 1 }, "Output",
        StringArray { "Channel per body", "MPE (one synth)" }, 0));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { bendRange, 1 }, "Bend range", 1, 48, 24,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return String (juce::CharPointer_UTF8 ("\xc2\xb1")) + String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { outside, 1 }, "Outside the field",
        StringArray { "Note off", "Space note" }, 0));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { voidNote, 1 }, "Space note", 21, 84, 36,
        AudioParameterIntAttributes().withStringFromValueFunction (note)));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { velocity, 1 }, "Velocity", 1, 127, 100));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { ccProximity, 1 }, "Proximity CC", 0, 119, 0,
        AudioParameterIntAttributes().withStringFromValueFunction (ccText)));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { ccSpeed, 1 }, "Speed CC", 0, 119, 0,
        AudioParameterIntAttributes().withStringFromValueFunction (ccText)));

    return layout;
}
} // namespace mid
