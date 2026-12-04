#include "Parameters.h"

#include <array>

namespace space::noise_plugin
{
namespace
{
constexpr std::array<const char*, static_cast<size_t>(Param::Count)> kIds {
#define SPACE_NOISE_ID(name, id) id,
    SPACE_NOISE_PARAMS(SPACE_NOISE_ID)
#undef SPACE_NOISE_ID
};

using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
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
juce::String signedText(float v, int) { return (v > 0 ? "+" : "") + juce::String(v, 1); }

juce::NormalisableRange<float> skewed(float lo, float hi, float centre)
{
    juce::NormalisableRange<float> r { lo, hi };
    r.setSkewForCentre(centre);
    return r;
}

using ParamList = std::vector<std::unique_ptr<juce::RangedAudioParameter>>;

struct Builder
{
    ParamList& layout;
    juce::String prefix;

    juce::ParameterID pid(Param p) const { return { prefix + paramId(p), 1 }; }

    void percent(Param p, const char* name, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(pid(p), name, juce::NormalisableRange<float> { 0.0f, 1.0f },
                                                               def, FloatAttr().withStringFromValueFunction(percentText)));
    }
    void time(Param p, const char* name, float lo, float max, float centre, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, skewed(lo, max, centre), def, FloatAttr().withStringFromValueFunction(secondsToText)));
    }
    void hz(Param p, const char* name, float lo, float hi, float centre, float def)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, skewed(lo, hi, centre), def, FloatAttr().withStringFromValueFunction(hzToText)));
    }
    void linear(Param p, const char* name, float lo, float hi, float def, const char* label)
    {
        layout.push_back(std::make_unique<juce::AudioParameterFloat>(
            pid(p), name, juce::NormalisableRange<float> { lo, hi }, def,
            FloatAttr().withStringFromValueFunction(
                [label](float v, int) { return signedText(v, 0) + " " + label; })));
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
};
} // namespace

const char* paramId(Param p) noexcept { return kIds[static_cast<size_t>(p)]; }

// Значения по умолчанию — нейтральный "Init": розовый шум через lowpass.
// Звуки живут в заводских пресетах (Presets.cpp).
ParamList createSpaceNoiseParameters(const juce::String& prefix)
{
    ParamList layout;
    Builder b { layout, prefix };

    // Слой 1: шум
    b.percent(Param::NoiseLevel, "Noise Level", 0.8f);
    b.percent(Param::NoiseColor, "Noise Color", 0.5f);
    b.percent(Param::NoiseWidth, "Noise Width", 0.8f);
    b.choice(Param::FilterMode, "Noise Filter", { "Low Pass", "Band Pass", "High Pass" }, 0);
    b.hz(Param::Cutoff, "Noise Cutoff", 20.0f, 20000.0f, 1000.0f, 2000.0f);
    b.percent(Param::Resonance, "Noise Resonance", 0.2f);
    b.percent(Param::KeyTrack, "Noise Key Track", 0.5f);
    b.integer(Param::Bands, "Filter Bands", 1, 4, 1);
    b.linear(Param::BandSpread, "Band Spread", 0.0f, 4.0f, 1.0f, "oct");
    b.linear(Param::BandDrift, "Band Drift", 0.0f, 3.0f, 0.0f, "oct");
    b.hz(Param::BandDriftRate, "Band Drift Rate", 0.01f, 5.0f, 0.3f, 0.1f);
    b.percent(Param::Turbulence, "Turbulence", 0.0f);
    b.hz(Param::TurbulenceRate, "Turbulence Rate", 0.05f, 30.0f, 3.0f, 4.0f);

    // Слой 2: частицы
    b.percent(Param::GrainLevel, "Particle Level", 0.0f);
    b.hz(Param::GrainDensity, "Particle Density", 0.1f, 10000.0f, 50.0f, 50.0f);
    b.toggle(Param::GrainPeriodic, "Particle Periodic", false);
    b.percent(Param::GrainFlow, "Particle Flow", 0.0f);
    b.hz(Param::GrainFlowRate, "Particle Flow Rate", 0.02f, 10.0f, 0.5f, 0.5f);
    b.percent(Param::GrainDynamics, "Particle Dynamics", 0.5f);
    b.time(Param::GrainBurst, "Particle Burst", 0.0f, 0.05f, 0.005f, 0.0f);
    b.hz(Param::GrainLow, "Particle Freq Low", 20.0f, 16000.0f, 1000.0f, 2000.0f);
    b.hz(Param::GrainHigh, "Particle Freq High", 20.0f, 18000.0f, 1000.0f, 8000.0f);
    b.toggle(Param::GrainHarmonic, "Particle Harmonic", false);
    b.time(Param::GrainDecay, "Particle Ring", 0.001f, 10.0f, 0.1f, 0.02f);
    b.percent(Param::GrainResonance, "Particle Resonance", 1.0f);
    b.percent(Param::GrainSpread, "Particle Spread", 0.5f);
    b.percent(Param::GrainKeyTrack, "Particle Key Track", 0.5f);
    b.percent(Param::GrainDensityTrack, "Particle Density Track", 0.0f);

    // Слой 3: тон
    b.percent(Param::ToneLevel, "Tone Level", 0.0f);
    b.choice(Param::ToneWave, "Tone Wave", { "Sine", "Triangle", "Saw", "Square" }, 2);
    b.integer(Param::ToneOctave, "Tone Octave", -3, 3, 0);
    b.hz(Param::ToneBeat, "Tone Beat", 0.0f, 20.0f, 2.0f, 0.0f);
    b.percent(Param::ToneBrightness, "Tone Brightness", 0.4f);
    b.linear(Param::ToneDrift, "Tone Drift", 0.0f, 12.0f, 0.0f, "st");
    b.linear(Param::PitchEnv, "Pitch Slide", -48.0f, 48.0f, 0.0f, "st");
    b.time(Param::PitchEnvTime, "Pitch Slide Time", 0.05f, 60.0f, 5.0f, 5.0f);
    b.hz(Param::BeepRate, "Beep Rate", 0.0f, 30.0f, 3.0f, 0.0f);
    b.percent(Param::BeepDuty, "Beep Length", 0.5f);
    b.linear(Param::BeepRandom, "Beep Random Pitch", 0.0f, 24.0f, 0.0f, "st");

    // Слой 4: события
    b.percent(Param::ChirpLevel, "Event Level", 0.0f);
    b.hz(Param::ChirpRate, "Event Rate", 0.0f, 30.0f, 2.0f, 1.0f);
    b.choice(Param::ChirpNoise, "Event Source", { "Tone", "Noise" }, 0);
    b.hz(Param::ChirpStart, "Event Start Freq", 50.0f, 16000.0f, 1500.0f, 1500.0f);
    b.hz(Param::ChirpEnd, "Event End Freq", 50.0f, 16000.0f, 1500.0f, 4000.0f);
    b.linear(Param::ChirpSpread, "Event Freq Spread", 0.0f, 3.0f, 0.3f, "oct");
    b.time(Param::ChirpDuration, "Event Duration", 0.02f, 5.0f, 0.5f, 0.3f);
    b.percent(Param::ChirpPan, "Event Pan Sweep", 0.0f);
    b.percent(Param::ChirpResonance, "Event Resonance", 0.7f);
    b.percent(Param::ChirpKeyTrack, "Event Key Track", 0.5f);

    // Общее
    b.percent(Param::Drive, "Drive", 0.0f);
    b.time(Param::AEnvAttack, "Amp Attack", 0.0f, 20.0f, 0.5f, 0.05f);
    b.time(Param::AEnvDecay, "Amp Decay", 0.0f, 20.0f, 0.5f, 0.5f);
    b.percent(Param::AEnvSustain, "Amp Sustain", 1.0f);
    b.time(Param::AEnvRelease, "Amp Release", 0.0f, 30.0f, 1.0f, 1.5f);
    b.percent(Param::VelToAmp, "Velocity > Amp", 0.5f);
    b.time(Param::MEnvAttack, "Mod Env Attack", 0.0f, 30.0f, 0.5f, 0.01f);
    b.time(Param::MEnvDecay, "Mod Env Decay", 0.0f, 30.0f, 0.5f, 1.0f);
    b.percent(Param::MEnvSustain, "Mod Env Sustain", 0.0f);
    b.time(Param::MEnvRelease, "Mod Env Release", 0.0f, 30.0f, 1.0f, 1.0f);
    b.linear(Param::MEnvCutoff, "Mod Env > Cutoff", -96.0f, 96.0f, 0.0f, "st");
    b.linear(Param::MEnvDensity, "Mod Env > Density", -8.0f, 8.0f, 0.0f, "oct");

    // Макро "Intensity": ручка + колесо модуляции + aftertouch
    b.percent(Param::Macro, "Intensity", 0.0f);
    b.linear(Param::MacroCutoff, "Intensity > Cutoff", -96.0f, 96.0f, 0.0f, "st");
    b.linear(Param::MacroDensity, "Intensity > Density", -8.0f, 8.0f, 0.0f, "oct");
    b.percent(Param::MacroLevel, "Intensity > Level", 0.0f);
    b.percent(Param::MacroDrive, "Intensity > Drive", 0.0f);
    b.percent(Param::MacroTurbulence, "Intensity > Turbulence", 0.0f);
    b.linear(Param::MacroChirp, "Intensity > Event Rate", -6.0f, 6.0f, 0.0f, "oct");
    b.linear(Param::MacroPitch, "Intensity > Tone Pitch", -24.0f, 24.0f, 0.0f, "st");

    b.integer(Param::Polyphony, "Polyphony", 1, 16, 8);

    // Эффекты
    b.time(Param::DelayTime, "Delay Time", 0.001f, 2.0f, 0.3f, 0.375f);
    b.percent(Param::DelayFeedback, "Delay Feedback", 0.35f);
    b.percent(Param::DelayDamp, "Delay Damping", 0.4f);
    b.toggle(Param::DelayPingPong, "Delay Ping-Pong", true);
    b.percent(Param::DelayMix, "Delay Mix", 0.0f);
    b.percent(Param::ReverbSize, "Reverb Size", 0.7f);
    b.time(Param::ReverbDecay, "Reverb Decay", 0.1f, 60.0f, 4.0f, 4.0f);
    b.percent(Param::ReverbDamp, "Reverb Damping", 0.4f);
    b.linear(Param::ReverbPredelay, "Reverb Predelay", 0.0f, 250.0f, 20.0f, "ms");
    b.percent(Param::ReverbMix, "Reverb Mix", 0.2f);

    b.linear(Param::Output, "Output", -60.0f, 12.0f, -6.0f, "dB");
    return layout;
}

Layout createSpaceNoiseParameterLayout()
{
    auto params = createSpaceNoiseParameters();
    return { std::make_move_iterator(params.begin()), std::make_move_iterator(params.end()) };
}

} // namespace space::noise_plugin
