#pragma once

// Space Noise внутри чужого JUCE-плагина (3Body Synth). Подробно — docs/EMBEDDING.md.
//
// Что даёт этот класс:
//  - все ручки Space Noise (+ 4 ручки "сколько физики") в APVTS хоста, с префиксом ID;
//  - 17 заводских пресетов;
//  - движок space::noise::NoiseEngine, который читает эти ручки и кадр физики.
//
// Потоки:
//  - addParameters()  — при сборке ParameterLayout (до создания APVTS);
//  - attach(), applyPreset(), getPreset*() — message thread;
//  - prepare()        — prepareToPlay;
//  - beginBlock(), engine(), render() — аудиопоток, без аллокаций и локов.

#include "space/link/PhysicsAnalyzer.h"
#include "space/link/PhysicsFrame.h"
#include "space/plugin/FactoryPreset.h"
#include "space_noise/NoiseEngine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

namespace space::noise_plugin
{

class SpaceNoiseEmbedded
{
public:
    static constexpr const char* kDefaultPrefix = "sn_";

    // Добавляет в layout группу "Space Noise" со всеми параметрами.
    static void addParameters(juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                              const juce::String& prefix = kDefaultPrefix);

    SpaceNoiseEmbedded();

    // Найти свои параметры в уже созданном APVTS хоста. Один раз, после его создания.
    void attach(juce::AudioProcessorValueTreeState& state, const juce::String& prefix = kDefaultPrefix);

    void prepare(double sampleRate, int maxBlockSize);

    // Раз в аудиоблок, до render(). frame == nullptr — физики нет (голоса как в
    // обычном Space Noise). Кадр читается сразу, хранить его не нужно.
    void beginBlock(const space::link::PhysicsFrame* frame) noexcept;

    // Ноты, бенды, reset — напрямую в движок (метка ноты = номер тела).
    space::noise::NoiseEngine& engine() noexcept { return noiseEngine; }

    // Пишет (не добавляет) n сэмплов. n — любое, хоть весь блок.
    void render(float* left, float* right, int n) noexcept { noiseEngine.render(left, right, n); }

    // Смена сценария / Reset в 3Body: ноты отпускаются (хвосты доигрывают без щелчка),
    // состояние тел и "привычки" физики — с нуля.
    void resetAll() noexcept;

    // Сколько физики тела в его голосах: 1 — как ручки инструмента, 0 — тело звук не трогает, 2 — вдвое.
    // Для хоста, где один инструмент играют несколько тел (3Body: синт поля, у каждого тела своя доля).
    void setBodyPhysics(int body, float amount) noexcept
    {
        if (body >= 0 && body < static_cast<int>(bodyAmount.size()))
            bodyAmount[static_cast<std::size_t>(body)] = amount;
    }

    // Пресеты (message thread). applyPreset трогает только параметры Space Noise
    // и не трогает 4 ручки физики.
    int getNumPresets() const noexcept { return static_cast<int>(presets.size()); }
    juce::String getPresetName(int index) const;
    void applyPreset(int index);

    // Хвост после последней ноты, с (для getTailLengthSeconds хоста).
    double getTailSeconds() const noexcept;

    const space::link::PhysicsAnalyzer& analyzer() const noexcept { return physics; }

private:
    float get(int i) const noexcept { return raw[static_cast<std::size_t>(i)]->load(std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState* apvts = nullptr;
    juce::String idPrefix;
    std::vector<std::atomic<float>*> raw;     // по Param
    std::array<std::atomic<float>*, 4> physRaw {};
    std::vector<space::plugin::FactoryPreset> presets;

    space::noise::NoiseEngine noiseEngine;
    space::noise::NoiseEngineSettings settings;
    space::link::PhysicsAnalyzer physics;
    std::array<float, space::link::PhysicsFrame::kMaxBodies> bodyAmount { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    std::array<space::link::BodyDrive, space::link::PhysicsFrame::kMaxBodies> drives {};
};

} // namespace space::noise_plugin
