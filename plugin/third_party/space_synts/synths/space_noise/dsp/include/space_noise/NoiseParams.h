#pragma once

#include "space/dsp/Adsr.h"
#include "space/dsp/ChirpCloud.h"
#include "space/dsp/GrainCloud.h"
#include "space/dsp/Performance.h"
#include "space/dsp/PolyBlepOscillator.h"

namespace space::noise
{

enum class NoiseFilterMode
{
    LowPass,
    BandPass,
    HighPass
};

// Все параметры голоса Space Noise. Заполняется процессором раз в блок.
struct NoiseParams
{
    // --- слой 1: шум ---
    float noiseLevel = 0.8f;
    float noiseColor = 0.5f;     // 0 белый, 0.5 розовый, 1 коричневый
    float noiseWidth = 0.8f;     // 0 моно, 1 полностью независимые L/R
    NoiseFilterMode filterMode = NoiseFilterMode::LowPass;
    float cutoffHz = 2000.0f;
    float resonance = 0.2f;
    float keyTrack = 0.5f;       // 0..1: нота двигает срез (1 = по полутонам)
    int bands = 1;               // 1..4 параллельных фильтра ("банк")
    float bandSpread = 1.0f;     // октав между полосами
    float bandDrift = 0.0f;      // октав — насколько полосы "плавают"
    float bandDriftRate = 0.1f;  // Гц
    float turbulence = 0.0f;     // 0..1 — рваная модуляция громкости и среза
    float turbulenceRate = 4.0f; // Гц

    // --- слой 2: частицы ---
    float grainLevel = 0.0f;
    dsp::GrainCloudParams grain;
    float grainKeyTrack = 0.5f;         // нота сдвигает частоты резонаторов
    float grainDensityKeyTrack = 0.0f;  // нота меняет плотность (октава вверх = вдвое чаще при 1.0)

    // --- слой 3: тон ---
    float toneLevel = 0.0f;
    dsp::Waveform toneWave = dsp::Waveform::Saw;
    int toneOctave = 0;
    float toneBeatHz = 0.0f;       // второй осциллятор выше на N Гц -> биения
    float toneBrightness = 0.4f;   // 0..1 -> lowpass от 1 до ~8 октав над нотой
    float toneDrift = 0.0f;        // полутона случайного дрейфа
    float pitchEnvAmount = 0.0f;   // полутона, к которым высота уходит со временем
    float pitchEnvTime = 5.0f;     // секунды (постоянная времени)
    float beepRate = 0.0f;         // Гц; 0 — тон звучит непрерывно
    float beepDuty = 0.5f;
    float beepRandomPitch = 0.0f;  // полутона: случайная высота каждого бипа ("данные")

    // --- слой 4: события-чирпы ---
    float chirpLevel = 0.0f;
    dsp::ChirpCloudParams chirp;
    float chirpKeyTrack = 0.5f;

    // --- общее ---
    float drive = 0.0f;
    dsp::AdsrParams ampEnv { 0.05f, 0.5f, 1.0f, 1.5f };
    float velToAmp = 0.5f;
    dsp::AdsrParams modEnv { 0.01f, 1.0f, 0.0f, 1.0f };
    float modEnvToCutoff = 0.0f;   // полутона
    float modEnvToDensity = 0.0f;  // октавы

    // --- макро "Intensity" (ручка + колесо модуляции + aftertouch) ---
    float macro = 0.0f;
    float macroToCutoff = 0.0f;     // полутона
    float macroToDensity = 0.0f;    // октавы
    float macroToLevel = 0.0f;      // 0..1: при макро = 0 громкость ниже на эту долю
    float macroToDrive = 0.0f;
    float macroToTurbulence = 0.0f;
    float macroToChirpRate = 0.0f;  // октавы
    float macroToPitch = 0.0f;      // полутона (тон)

    const dsp::Performance* performance = nullptr;
};

} // namespace space::noise
