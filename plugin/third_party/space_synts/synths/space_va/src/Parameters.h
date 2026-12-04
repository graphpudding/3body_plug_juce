#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Единый список параметров: enum для быстрого доступа в аудиопотоке
// и строковые ID для хоста. X-macro гарантирует, что они не разъедутся.
//
// ВАЖНО: строковые ID сохраняются в проектах DAW и пресетах. После релиза
// их нельзя переименовывать — только добавлять новые.
#define SPACE_VA_PARAMS(X)                                                                         \
    X(Osc1Wave, "osc1_wave")                                                                       \
    X(Osc1Level, "osc1_level")                                                                     \
    X(Osc2Wave, "osc2_wave")                                                                       \
    X(Osc2Level, "osc2_level")                                                                     \
    X(Osc2Octave, "osc2_octave")                                                                   \
    X(Osc2Semi, "osc2_semi")                                                                       \
    X(Osc2Fine, "osc2_fine")                                                                       \
    X(SubWave, "sub_wave")                                                                         \
    X(SubLevel, "sub_level")                                                                       \
    X(NoiseLevel, "noise_level")                                                                   \
    X(Unison, "unison")                                                                            \
    X(UnisonDetune, "uni_detune")                                                                  \
    X(UnisonSpread, "uni_spread")                                                                  \
    X(OscPhase, "osc_phase")                                                                       \
    X(Drift, "drift")                                                                              \
    X(FilterType, "flt_type")                                                                      \
    X(Cutoff, "flt_cutoff")                                                                        \
    X(Resonance, "flt_reso")                                                                       \
    X(Drive, "flt_drive")                                                                          \
    X(FilterEnvAmount, "flt_env")                                                                  \
    X(KeyTrack, "flt_keytrack")                                                                    \
    X(VelToCutoff, "flt_vel")                                                                      \
    X(FEnvAttack, "fenv_a")                                                                        \
    X(FEnvDecay, "fenv_d")                                                                         \
    X(FEnvSustain, "fenv_s")                                                                       \
    X(FEnvRelease, "fenv_r")                                                                       \
    X(AEnvAttack, "aenv_a")                                                                        \
    X(AEnvDecay, "aenv_d")                                                                         \
    X(AEnvSustain, "aenv_s")                                                                       \
    X(AEnvRelease, "aenv_r")                                                                       \
    X(VelToAmp, "amp_vel")                                                                         \
    X(Lfo1Shape, "lfo1_shape")                                                                     \
    X(Lfo1Rate, "lfo1_rate")                                                                       \
    X(Lfo1Dest, "lfo1_dest")                                                                       \
    X(Lfo1Amount, "lfo1_amount")                                                                   \
    X(Lfo1Retrig, "lfo1_retrig")                                                                   \
    X(Lfo2Shape, "lfo2_shape")                                                                     \
    X(Lfo2Rate, "lfo2_rate")                                                                       \
    X(Lfo2Dest, "lfo2_dest")                                                                       \
    X(Lfo2Amount, "lfo2_amount")                                                                   \
    X(Lfo2Retrig, "lfo2_retrig")                                                                   \
    X(BendRange, "bend_range")                                                                     \
    X(MwVibrato, "mw_vibrato")                                                                     \
    X(MwCutoff, "mw_cutoff")                                                                       \
    X(AtVibrato, "at_vibrato")                                                                     \
    X(AtCutoff, "at_cutoff")                                                                       \
    X(VoiceMode, "voice_mode")                                                                     \
    X(Glide, "glide")                                                                              \
    X(Polyphony, "polyphony")                                                                      \
    X(ChorusRate, "cho_rate")                                                                      \
    X(ChorusDepth, "cho_depth")                                                                    \
    X(ChorusMix, "cho_mix")                                                                        \
    X(DelayTime, "dly_time")                                                                       \
    X(DelaySync, "dly_sync")                                                                       \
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

enum class Param : int
{
#define SPACE_VA_ENUM(name, id) name,
    SPACE_VA_PARAMS(SPACE_VA_ENUM)
#undef SPACE_VA_ENUM
        Count
};

const char* paramId(Param p) noexcept;

juce::AudioProcessorValueTreeState::ParameterLayout createSpaceVAParameterLayout();

// Те же параметры списком, ID — с префиксом (встроенный режим, SpaceVAEmbedded).
std::vector<std::unique_ptr<juce::RangedAudioParameter>> createSpaceVAParameters(const juce::String& prefix = {});

// Длительность нот для синхронизации дилея с темпом (в долях четверти).
double delaySyncBeats(int choiceIndex) noexcept;
