#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <vector>

// Единый список параметров Space Noise: enum для быстрого доступа в аудиопотоке
// и строковые ID для хоста. После релиза ID переименовывать нельзя.
#define SPACE_NOISE_PARAMS(X)                                                                      \
    X(NoiseLevel, "noise_level")                                                                   \
    X(NoiseColor, "noise_color")                                                                   \
    X(NoiseWidth, "noise_width")                                                                   \
    X(FilterMode, "flt_mode")                                                                      \
    X(Cutoff, "flt_cutoff")                                                                        \
    X(Resonance, "flt_reso")                                                                       \
    X(KeyTrack, "flt_keytrack")                                                                    \
    X(Bands, "bands")                                                                              \
    X(BandSpread, "band_spread")                                                                   \
    X(BandDrift, "band_drift")                                                                     \
    X(BandDriftRate, "band_rate")                                                                  \
    X(Turbulence, "turb")                                                                          \
    X(TurbulenceRate, "turb_rate")                                                                 \
    X(GrainLevel, "grain_level")                                                                   \
    X(GrainDensity, "grain_density")                                                               \
    X(GrainPeriodic, "grain_periodic")                                                             \
    X(GrainFlow, "grain_flow")                                                                     \
    X(GrainFlowRate, "grain_flow_rate")                                                            \
    X(GrainDynamics, "grain_dyn")                                                                  \
    X(GrainBurst, "grain_burst")                                                                   \
    X(GrainLow, "grain_lo")                                                                        \
    X(GrainHigh, "grain_hi")                                                                       \
    X(GrainHarmonic, "grain_harmonic")                                                             \
    X(GrainDecay, "grain_decay")                                                                   \
    X(GrainResonance, "grain_reso")                                                                \
    X(GrainSpread, "grain_spread")                                                                 \
    X(GrainKeyTrack, "grain_keytrack")                                                             \
    X(GrainDensityTrack, "grain_dens_track")                                                       \
    X(ToneLevel, "tone_level")                                                                     \
    X(ToneWave, "tone_wave")                                                                       \
    X(ToneOctave, "tone_octave")                                                                   \
    X(ToneBeat, "tone_beat")                                                                       \
    X(ToneBrightness, "tone_bright")                                                               \
    X(ToneDrift, "tone_drift")                                                                     \
    X(PitchEnv, "pitch_env")                                                                       \
    X(PitchEnvTime, "pitch_time")                                                                  \
    X(BeepRate, "beep_rate")                                                                       \
    X(BeepDuty, "beep_duty")                                                                       \
    X(BeepRandom, "beep_random")                                                                   \
    X(ChirpLevel, "chirp_level")                                                                   \
    X(ChirpRate, "chirp_rate")                                                                     \
    X(ChirpNoise, "chirp_noise")                                                                   \
    X(ChirpStart, "chirp_start")                                                                   \
    X(ChirpEnd, "chirp_end")                                                                       \
    X(ChirpSpread, "chirp_spread")                                                                 \
    X(ChirpDuration, "chirp_dur")                                                                  \
    X(ChirpPan, "chirp_pan")                                                                       \
    X(ChirpResonance, "chirp_reso")                                                                \
    X(ChirpKeyTrack, "chirp_keytrack")                                                             \
    X(Drive, "drive")                                                                              \
    X(AEnvAttack, "aenv_a")                                                                        \
    X(AEnvDecay, "aenv_d")                                                                         \
    X(AEnvSustain, "aenv_s")                                                                       \
    X(AEnvRelease, "aenv_r")                                                                       \
    X(VelToAmp, "amp_vel")                                                                         \
    X(MEnvAttack, "menv_a")                                                                        \
    X(MEnvDecay, "menv_d")                                                                         \
    X(MEnvSustain, "menv_s")                                                                       \
    X(MEnvRelease, "menv_r")                                                                       \
    X(MEnvCutoff, "menv_cutoff")                                                                   \
    X(MEnvDensity, "menv_density")                                                                 \
    X(Macro, "macro")                                                                              \
    X(MacroCutoff, "mac_cutoff")                                                                   \
    X(MacroDensity, "mac_density")                                                                 \
    X(MacroLevel, "mac_level")                                                                     \
    X(MacroDrive, "mac_drive")                                                                     \
    X(MacroTurbulence, "mac_turb")                                                                 \
    X(MacroChirp, "mac_chirp")                                                                     \
    X(MacroPitch, "mac_pitch")                                                                     \
    X(Polyphony, "polyphony")                                                                      \
    X(DelayTime, "dly_time")                                                                       \
    X(DelayFeedback, "dly_feedback")                                                               \
    X(DelayDamp, "dly_damp")                                                                       \
    X(DelayPingPong, "dly_pingpong")                                                               \
    X(DelayMix, "dly_mix")                                                                         \
    X(ReverbSize, "rev_size")                                                                      \
    X(ReverbDecay, "rev_decay")                                                                    \
    X(ReverbDamp, "rev_damp")                                                                      \
    X(ReverbPredelay, "rev_predelay")                                                              \
    X(ReverbMix, "rev_mix")                                                                        \
    X(Output, "gain")

namespace space::noise_plugin
{

enum class Param : int
{
#define SPACE_NOISE_ENUM(name, id) name,
    SPACE_NOISE_PARAMS(SPACE_NOISE_ENUM)
#undef SPACE_NOISE_ENUM
        Count
};

const char* paramId(Param p) noexcept;

// prefix — для встраивания в чужой плагин (например "sn_"): ID станут "sn_noise_level"...
// В самостоятельном Space Noise префикса нет — ID как были.
std::vector<std::unique_ptr<juce::RangedAudioParameter>> createSpaceNoiseParameters(const juce::String& prefix = {});

juce::AudioProcessorValueTreeState::ParameterLayout createSpaceNoiseParameterLayout();

} // namespace space::noise_plugin
