#pragma once

#include <JuceHeader.h>
#include "core/Music.h"

// ID параметров 3Body MIDI (APVTS). Меняя ID, ломаешь автоматизацию в старых проектах.
namespace mid {
inline constexpr const char* timeSpeed   = "timeSpeed";
inline constexpr const char* root        = "root";
inline constexpr const char* scale       = "scale";
inline constexpr const char* outMode     = "outMode";
inline constexpr const char* run         = "run";
inline constexpr const char* sound       = "sound";       // встроенный звук (сборка THREEBODY_SOUND)
inline constexpr const char* soundVolume = "soundVolume";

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

    StringArray scales;
    for (int i = 0; i < tb::kNumScales; ++i)
        scales.add (tb::scaleName (i));

    NormalisableRange<float> speedRange (0.0f, 20.0f);
    speedRange.setSkewForCentre (2.0f);

    // Порядок важен: Ableton в свёрнутом виде привязывает X-Y-пэд к первым двум
    // параметрам — пусть это будут безопасные Time speed и Root (не Run: пэд ставил
    // бы систему на паузу). Только то, что есть на панели; лишнее Ableton показал бы
    // ручками, которые ничего не делают.
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { timeSpeed, 1 }, "Time speed", speedRange, 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { root, 1 }, "Root", 24, 72, 48,
        AudioParameterIntAttributes().withStringFromValueFunction (note)));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { scale, 1 }, "Scale", scales, 4));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { outMode, 1 }, "Output",
        StringArray { "Channels", "MPE (one synth)" }, 1));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { run, 1 }, "Run", true));
#if THREEBODY_SOUND
    // встроенный звук: у каждого тела свой инструмент (их ручки — в панели, не в DAW). По умолчанию выключен:
    // плагин — как обычный 3Body MIDI. Громкость с запасом: инструменты складываются, с физикой пики выше
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { sound, 1 }, "Sound", false));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { soundVolume, 1 }, "Sound volume",
        NormalisableRange<float> (-36.0f, 6.0f, 0.1f), -6.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));
#endif

    return layout;
}
} // namespace mid
