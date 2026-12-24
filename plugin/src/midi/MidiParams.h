#pragma once

#include <JuceHeader.h>
#include "core/Music.h"
#include "HostControl.h"

// ID параметров 3Body MIDI (APVTS). Меняя ID, ломаешь автоматизацию в старых проектах.
namespace mid {
inline constexpr const char* timeSpeed   = "timeSpeed";
// Удалены 2026-12-23: общие Root и Scale (с первой версии; с b810014 гармония системы вшита в поля, и ручки почти
// ни на что не влияли, в интерфейсе — только «Default root / scale» в шестерёнке). ID — только чтобы прочитать
// старые проекты: их значения вшиваются в поля с Default (MidiProcessor::setStateInformation).
inline constexpr const char* legacyRoot  = "root";
inline constexpr const char* legacyScale = "scale";
inline constexpr int defaultRoot = 48;      // Default у тоники поля — C3 (как было значение по умолчанию ручки Root)
inline constexpr int defaultScaleIndex = 4; // Default у лада поля — Minor Pentatonic (как у ручки Scale)
inline constexpr const char* outMode     = "outMode";
inline constexpr const char* run         = "run";
inline constexpr const char* sound       = "sound";       // встроенный звук (сборка THREEBODY_SOUND)
inline constexpr const char* soundVolume = "soundVolume";

inline juce::String noteName (int m)
{
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((m % 12) + 12) % 12]) + juce::String (m / 12 - 1);
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout (const hostctl::Names& names)
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    NormalisableRange<float> speedRange (0.0f, 20.0f);
    speedRange.setSkewForCentre (2.0f);

    // Порядок важен: Ableton в свёрнутом виде привязывает X-Y-пэд к первым двум параметрам — пусть это будут
    // безопасные Time speed и Sound volume (не Run: пэд ставил бы систему на паузу; не Output: переключал бы MPE).
    // Только то, что есть на панели; лишнее Ableton показал бы ручками, которые ничего не делают.
    // VST3 различает параметры по строковым ID, порядок на автоматизацию в проектах не влияет.
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { timeSpeed, 1 }, "Time speed", speedRange, 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
#if THREEBODY_SOUND
    // встроенный звук: у каждого тела свой инструмент (их ручки — в панели, не в DAW). По умолчанию выключен:
    // плагин — как обычный 3Body MIDI. Громкость с запасом: инструменты складываются, с физикой пики выше
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { soundVolume, 1 }, "Sound volume",
        NormalisableRange<float> (-36.0f, 6.0f, 0.1f), -6.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { sound, 1 }, "Sound", false));
#endif
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { outMode, 1 }, "Output",
        StringArray { "Channels", "MPE (one synth)" }, 1));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { run, 1 }, "Run", true));
    // управление сценой из хоста: 16 слотов тел и Space (HostControl.h) — после общих, первые два остаются для пэда
    hostctl::addTo (layout, names);

    return layout;
}
} // namespace mid
