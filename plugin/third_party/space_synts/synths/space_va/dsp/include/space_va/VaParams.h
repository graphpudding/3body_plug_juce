#pragma once

#include "space/dsp/Adsr.h"
#include "space/dsp/Lfo.h"
#include "space/dsp/Performance.h"
#include "space/dsp/PolyBlepOscillator.h"

#include <array>
#include <cstdint>

namespace space::va
{

enum class FilterType
{
    Ladder24,  // Moog-подобный lowpass 24 dB/окт
    LowPass12,
    BandPass12,
    HighPass12
};

enum class LfoDest
{
    Off,
    Pitch,
    Cutoff,
    Amp,   // тремоло
    Pan
};

struct LfoParams
{
    dsp::LfoShape shape = dsp::LfoShape::Sine;
    float rateHz = 1.0f;
    LfoDest dest = LfoDest::Off;
    float amount = 0.0f;  // -1..1
    bool retrigger = false; // true — фаза с нуля на каждой ноте; false — общая для всех голосов
};

using Performance = dsp::Performance;

// Все параметры голоса. Заполняется процессором раз в блок.
struct VaParams
{
    // Осцилляторы
    dsp::Waveform osc1Wave = dsp::Waveform::Saw;
    float osc1Level = 1.0f;
    dsp::Waveform osc2Wave = dsp::Waveform::Saw;
    float osc2Level = 0.0f;
    int osc2Octave = 0;
    int osc2Semitone = 0;
    float osc2FineCents = 0.0f;
    bool subSine = false; // false — квадрат на октаву ниже
    float subLevel = 0.0f;
    float noiseLevel = 0.0f;

    // Unison / характер
    int unisonVoices = 1;        // 1..7
    float unisonDetuneCents = 15.0f;
    float unisonSpread = 0.7f;   // 0..1 ширина стерео
    bool phaseRetrigger = false;
    float drift = 0.3f;          // 0..1

    // Фильтр
    FilterType filterType = FilterType::Ladder24;
    float cutoffHz = 2000.0f;
    float resonance = 0.2f;
    float drive = 0.0f;
    float filterEnvAmount = 24.0f; // полутона, -96..96
    float keyTrack = 0.5f;         // 0..1
    float velToCutoff = 12.0f;     // полутона

    // Огибающие
    dsp::AdsrParams filterEnv { 0.005f, 0.6f, 0.2f, 0.6f };
    dsp::AdsrParams ampEnv { 0.005f, 0.4f, 0.8f, 0.6f };
    float velToAmp = 0.5f;         // 0..1

    // Модуляция
    std::array<LfoParams, 2> lfo {};
    float bendRange = 2.0f;        // полутона
    float mwVibrato = 0.3f;        // 0..1 (до 1 полутона)
    float mwCutoff = 0.0f;         // полутона
    float atVibrato = 0.0f;
    float atCutoff = 12.0f;
    float glideSeconds = 0.0f;

    const Performance* performance = nullptr;
};

} // namespace space::va
