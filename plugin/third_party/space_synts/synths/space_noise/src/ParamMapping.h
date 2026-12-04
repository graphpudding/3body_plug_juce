#pragma once

#include "Parameters.h"

#include "space_noise/NoiseEngine.h"

#include <cmath>

namespace space::noise_plugin
{

// Параметры плагина -> настройки движка. Общая для самостоятельного Space Noise
// и для встраивания (там ID с префиксом), поэтому значение берётся через
// функцию getRaw(Param) -> float.
template <class GetRaw>
void fillNoiseSettings(const GetRaw& getRaw, space::noise::NoiseEngineSettings& s)
{
    namespace dsp = space::dsp;
    namespace nz = space::noise;
    const auto get = [&](Param p) { return static_cast<float>(getRaw(p)); };
    const auto getInt = [&](Param p) { return static_cast<int>(std::lround(get(p))); };
    const auto getBool = [&](Param p) { return get(p) > 0.5f; };

    auto& p = s.voice;

    p.noiseLevel = get(Param::NoiseLevel);
    p.noiseColor = get(Param::NoiseColor);
    p.noiseWidth = get(Param::NoiseWidth);
    p.filterMode = static_cast<nz::NoiseFilterMode>(getInt(Param::FilterMode));
    p.cutoffHz = get(Param::Cutoff);
    p.resonance = get(Param::Resonance);
    p.keyTrack = get(Param::KeyTrack);
    p.bands = getInt(Param::Bands);
    p.bandSpread = get(Param::BandSpread);
    p.bandDrift = get(Param::BandDrift);
    p.bandDriftRate = get(Param::BandDriftRate);
    p.turbulence = get(Param::Turbulence);
    p.turbulenceRate = get(Param::TurbulenceRate);

    p.grainLevel = get(Param::GrainLevel);
    p.grain.density = get(Param::GrainDensity);
    p.grain.periodic = getBool(Param::GrainPeriodic);
    p.grain.flow = get(Param::GrainFlow);
    p.grain.flowRate = get(Param::GrainFlowRate);
    p.grain.dynamics = get(Param::GrainDynamics);
    p.grain.burstMs = get(Param::GrainBurst) * 1000.0f;
    p.grain.freqLow = get(Param::GrainLow);
    p.grain.freqHigh = get(Param::GrainHigh);
    p.grain.harmonic = getBool(Param::GrainHarmonic);
    p.grain.decay = get(Param::GrainDecay);
    p.grain.resonance = get(Param::GrainResonance);
    p.grain.spread = get(Param::GrainSpread);
    p.grainKeyTrack = get(Param::GrainKeyTrack);
    p.grainDensityKeyTrack = get(Param::GrainDensityTrack);

    p.toneLevel = get(Param::ToneLevel);
    p.toneWave = static_cast<dsp::Waveform>(getInt(Param::ToneWave));
    p.toneOctave = getInt(Param::ToneOctave);
    p.toneBeatHz = get(Param::ToneBeat);
    p.toneBrightness = get(Param::ToneBrightness);
    p.toneDrift = get(Param::ToneDrift);
    p.pitchEnvAmount = get(Param::PitchEnv);
    p.pitchEnvTime = get(Param::PitchEnvTime);
    p.beepRate = get(Param::BeepRate);
    p.beepDuty = get(Param::BeepDuty);
    p.beepRandomPitch = get(Param::BeepRandom);

    p.chirpLevel = get(Param::ChirpLevel);
    p.chirp.rate = get(Param::ChirpRate);
    p.chirp.noiseSource = getInt(Param::ChirpNoise) == 1;
    p.chirp.startHz = get(Param::ChirpStart);
    p.chirp.endHz = get(Param::ChirpEnd);
    p.chirp.spread = get(Param::ChirpSpread);
    p.chirp.duration = get(Param::ChirpDuration);
    p.chirp.panSweep = get(Param::ChirpPan);
    p.chirp.resonance = get(Param::ChirpResonance);
    p.chirpKeyTrack = get(Param::ChirpKeyTrack);

    p.drive = get(Param::Drive);
    p.ampEnv = { get(Param::AEnvAttack), get(Param::AEnvDecay), get(Param::AEnvSustain), get(Param::AEnvRelease) };
    p.velToAmp = get(Param::VelToAmp);
    p.modEnv = { get(Param::MEnvAttack), get(Param::MEnvDecay), get(Param::MEnvSustain), get(Param::MEnvRelease) };
    p.modEnvToCutoff = get(Param::MEnvCutoff);
    p.modEnvToDensity = get(Param::MEnvDensity);

    p.macro = get(Param::Macro);
    p.macroToCutoff = get(Param::MacroCutoff);
    p.macroToDensity = get(Param::MacroDensity);
    p.macroToLevel = get(Param::MacroLevel);
    p.macroToDrive = get(Param::MacroDrive);
    p.macroToTurbulence = get(Param::MacroTurbulence);
    p.macroToChirpRate = get(Param::MacroChirp);
    p.macroToPitch = get(Param::MacroPitch);

    s.polyphony = getInt(Param::Polyphony);

    s.delayTime = get(Param::DelayTime);
    s.delayFeedback = get(Param::DelayFeedback);
    s.delayDamp = get(Param::DelayDamp);
    s.delayPingPong = getBool(Param::DelayPingPong);
    s.delayMix = get(Param::DelayMix);

    s.reverbSize = get(Param::ReverbSize);
    s.reverbDecay = get(Param::ReverbDecay);
    s.reverbDamp = get(Param::ReverbDamp);
    s.reverbPredelay = get(Param::ReverbPredelay);
    s.reverbMix = get(Param::ReverbMix);

    s.outputDb = get(Param::Output);
}

} // namespace space::noise_plugin
