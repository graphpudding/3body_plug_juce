#include "Parameters.h"

#include <array>

namespace
{
constexpr std::array<const char*, static_cast<size_t>(Param::Count)> kIds {
#define SPACE_VA_ID(name, id) id,
    SPACE_VA_PARAMS(SPACE_VA_ID)
#undef SPACE_VA_ID
};

using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
using ParamList = std::vector<std::unique_ptr<juce::RangedAudioParameter>>;
using FloatAttr = juce::AudioParameterFloatAttributes;


juce::String secondsToText(float s, int)
{
    if (s < 1.0f)
        return juce::String(s * 1000.0f, s < 0.1f ? 1 : 0) + " ms";
    return juce::String(s, 2) + " s";
}

juce::String hzToText(float hz, int)
{
    return hz < 1000.0f ? juce::String(hz, hz < 10.0f ? 2 : 0) + " Hz" : juce::String(hz / 1000.0f, 2) + " kHz";
}

juce::String percentText(float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + " %"; }

juce::String semitoneText(float v, int) { return (v > 0 ? "+" : "") + juce::String(v, 1) + " st"; }

juce::String centsText(float v, int) { return (v > 0 ? "+" : "") + juce::String(v, 1) + " ct"; }

// Диапазон с "перекосом": центр хода ручки приходится на centre, а не на середину
// диапазона. Для времени и частоты это критично — иначе всё полезное сжато
// в первые несколько градусов.
juce::NormalisableRange<float> skewed(float lo, float hi, float centre)
{
    juce::NormalisableRange<float> r { lo, hi };
    r.setSkewForCentre(centre);
    return r;
}

struct Builder
{
    ParamList& layout;
    juce::String prefix; // встроенный режим (3Body): ID с префиксом; в плагине — пустой

    // Версия в ParameterID нужна хостам, чтобы при обновлении плагина
    // старые проекты продолжали правильно находить параметры.
    juce::ParameterID pid(Param p) const { return { prefix + paramId(p), 1 }; }

    void percent(Param p, const char* name, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, juce::NormalisableRange<float> { 0.0f, 1.0f }, def,
            FloatAttr().withStringFromValueFunction(percentText)));
    }

    void bipolar(Param p, const char* name, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, juce::NormalisableRange<float> { -1.0f, 1.0f }, def,
            FloatAttr().withStringFromValueFunction(percentText)));
    }

    void time(Param p, const char* name, float max, float centre, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, skewed(0.0f, max, centre), def,
            FloatAttr().withStringFromValueFunction(secondsToText)));
    }

    void hz(Param p, const char* name, float lo, float hi, float centre, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, skewed(lo, hi, centre), def,
            FloatAttr().withStringFromValueFunction(hzToText)));
    }

    void semis(Param p, const char* name, float lo, float hi, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, juce::NormalisableRange<float> { lo, hi }, def,
            FloatAttr().withStringFromValueFunction(semitoneText)));
    }

    void cents(Param p, const char* name, float lo, float hi, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, juce::NormalisableRange<float> { lo, hi }, def,
            FloatAttr().withStringFromValueFunction(centsText)));
    }

    void integer(Param p, const char* name, int lo, int hi, int def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterInt>(pid(p), name, lo, hi, def));
    }

    void choice(Param p, const char* name, juce::StringArray items, int def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterChoice>(pid(p), name, std::move(items), def));
    }

    void toggle(Param p, const char* name, bool def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterBool>(pid(p), name, def));
    }

    void floatParam(Param p, const char* name, juce::NormalisableRange<float> range, float def, const char* label)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(pid(p), name, range, def, FloatAttr().withLabel(label)));
    }
};

const juce::StringArray kWaves { "Sine", "Triangle", "Saw", "Square" };
const juce::StringArray kLfoShapes { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H", "Random" };
const juce::StringArray kLfoDests { "Off", "Pitch", "Cutoff", "Amp", "Pan" };
const juce::StringArray kDelaySync { "Off", "1/32", "1/16T", "1/16", "1/16D", "1/8T", "1/8",
                                     "1/8D", "1/4T", "1/4", "1/4D", "1/2", "1/1" };
} // namespace

const char* paramId(Param p) noexcept { return kIds[static_cast<size_t>(p)]; }

double delaySyncBeats(int i) noexcept
{
    static constexpr std::array<double, 13> beats { 0.0,  0.125, 0.25 * 2.0 / 3.0, 0.25, 0.375, 0.5 * 2.0 / 3.0, 0.5,
                                                    0.75, 2.0 / 3.0, 1.0, 1.5, 2.0, 4.0 };
    return beats[static_cast<size_t>(juce::jlimit(0, 12, i))];
}

// Значения по умолчанию — это "init"-патч: два слегка расстроенных пилы через
// лестничный фильтр, огибающая фильтра даёт яркую атаку и тёмный хвост,
// немного хоруса, дилея и реверба. Сразу есть что крутить.
ParamList createSpaceVAParameters(const juce::String& prefix)
{
    ParamList layout;
    Builder b { layout, prefix };

    b.choice(Param::Osc1Wave, "Osc1 Wave", kWaves, 2);
    b.percent(Param::Osc1Level, "Osc1 Level", 1.0f);
    b.choice(Param::Osc2Wave, "Osc2 Wave", kWaves, 2);
    b.percent(Param::Osc2Level, "Osc2 Level", 0.6f);
    b.integer(Param::Osc2Octave, "Osc2 Octave", -2, 2, 0);
    b.integer(Param::Osc2Semi, "Osc2 Semi", -12, 12, 0);
    b.cents(Param::Osc2Fine, "Osc2 Fine", -100.0f, 100.0f, 7.0f);
    b.choice(Param::SubWave, "Sub Wave", { "Square", "Sine" }, 0);
    b.percent(Param::SubLevel, "Sub Level", 0.0f);
    b.percent(Param::NoiseLevel, "Noise Level", 0.0f);

    b.integer(Param::Unison, "Unison Voices", 1, 7, 1);
    b.cents(Param::UnisonDetune, "Unison Detune", 0.0f, 100.0f, 15.0f);
    b.percent(Param::UnisonSpread, "Unison Spread", 0.7f);
    b.choice(Param::OscPhase, "Osc Phase", { "Free", "Retrigger" }, 0);
    b.percent(Param::Drift, "Analog Drift", 0.3f);

    b.choice(Param::FilterType, "Filter Type", { "Ladder 24", "LP 12", "BP 12", "HP 12" }, 0);
    b.hz(Param::Cutoff, "Cutoff", 20.0f, 20000.0f, 1000.0f, 1500.0f);
    b.percent(Param::Resonance, "Resonance", 0.25f);
    b.percent(Param::Drive, "Drive", 0.15f);
    b.semis(Param::FilterEnvAmount, "Filter Env Amount", -96.0f, 96.0f, 30.0f);
    b.percent(Param::KeyTrack, "Key Track", 0.5f);
    b.semis(Param::VelToCutoff, "Velocity > Cutoff", 0.0f, 48.0f, 12.0f);

    b.time(Param::FEnvAttack, "Filter Attack", 10.0f, 0.3f, 0.003f);
    b.time(Param::FEnvDecay, "Filter Decay", 10.0f, 0.3f, 0.7f);
    b.percent(Param::FEnvSustain, "Filter Sustain", 0.15f);
    b.time(Param::FEnvRelease, "Filter Release", 20.0f, 0.5f, 0.6f);

    b.time(Param::AEnvAttack, "Amp Attack", 10.0f, 0.3f, 0.003f);
    b.time(Param::AEnvDecay, "Amp Decay", 10.0f, 0.3f, 0.5f);
    b.percent(Param::AEnvSustain, "Amp Sustain", 0.8f);
    b.time(Param::AEnvRelease, "Amp Release", 20.0f, 0.5f, 0.5f);
    b.percent(Param::VelToAmp, "Velocity > Amp", 0.5f);

    b.choice(Param::Lfo1Shape, "LFO1 Shape", kLfoShapes, 0);
    b.hz(Param::Lfo1Rate, "LFO1 Rate", 0.01f, 30.0f, 2.0f, 0.3f);
    b.choice(Param::Lfo1Dest, "LFO1 Dest", kLfoDests, 2);
    b.bipolar(Param::Lfo1Amount, "LFO1 Amount", 0.15f);
    b.toggle(Param::Lfo1Retrig, "LFO1 Retrigger", false);

    b.choice(Param::Lfo2Shape, "LFO2 Shape", kLfoShapes, 1);
    b.hz(Param::Lfo2Rate, "LFO2 Rate", 0.01f, 30.0f, 2.0f, 5.0f);
    b.choice(Param::Lfo2Dest, "LFO2 Dest", kLfoDests, 0);
    b.bipolar(Param::Lfo2Amount, "LFO2 Amount", 0.0f);
    b.toggle(Param::Lfo2Retrig, "LFO2 Retrigger", false);

    b.integer(Param::BendRange, "Bend Range", 0, 24, 2);
    b.percent(Param::MwVibrato, "ModWheel > Vibrato", 0.3f);
    b.semis(Param::MwCutoff, "ModWheel > Cutoff", 0.0f, 48.0f, 0.0f);
    b.percent(Param::AtVibrato, "Aftertouch > Vibrato", 0.0f);
    b.semis(Param::AtCutoff, "Aftertouch > Cutoff", 0.0f, 48.0f, 12.0f);

    b.choice(Param::VoiceMode, "Voice Mode", { "Poly", "Mono", "Legato" }, 0);
    b.time(Param::Glide, "Glide", 5.0f, 0.3f, 0.0f);
    b.integer(Param::Polyphony, "Polyphony", 1, 32, 16);

    b.hz(Param::ChorusRate, "Chorus Rate", 0.05f, 5.0f, 0.8f, 0.6f);
    b.percent(Param::ChorusDepth, "Chorus Depth", 0.5f);
    b.percent(Param::ChorusMix, "Chorus Mix", 0.3f);

    b.floatParam(Param::DelayTime, "Delay Time", skewed(1.0f, 2000.0f, 300.0f), 375.0f, "ms");
    b.choice(Param::DelaySync, "Delay Sync", kDelaySync, 0);
    b.percent(Param::DelayFeedback, "Delay Feedback", 0.35f);
    b.percent(Param::DelayDamp, "Delay Damping", 0.4f);
    b.toggle(Param::DelayPingPong, "Delay Ping-Pong", true);
    b.percent(Param::DelayMix, "Delay Mix", 0.15f);

    b.percent(Param::ReverbSize, "Reverb Size", 0.7f);
    b.time(Param::ReverbDecay, "Reverb Decay", 30.0f, 4.0f, 5.0f);
    b.percent(Param::ReverbDamp, "Reverb Damping", 0.4f);
    b.floatParam(Param::ReverbPredelay, "Reverb Predelay", { 0.0f, 250.0f }, 20.0f, "ms");
    b.percent(Param::ReverbMix, "Reverb Mix", 0.25f);

    b.floatParam(Param::Output, "Output", { -60.0f, 6.0f }, -12.0f, "dB");
    return layout;
}

Layout createSpaceVAParameterLayout()
{
    auto params = createSpaceVAParameters();
    return { std::make_move_iterator(params.begin()), std::make_move_iterator(params.end()) };
}
