#pragma once

// Space VA внутри чужого JUCE-плагина (3Body). Тот же интерфейс, что у SpaceNoiseEmbedded
// (docs/EMBEDDING.md): ручки в APVTS хоста с префиксом ID, заводские пресеты, движок
// space::va::VaEngine, который читает эти ручки и кадр физики.
//
// Физика в VA: положение тела — панорама, скорость и ускорение — ярче фильтр (3 ручки
// "сколько физики", по умолчанию умеренно: ноты остаются нотами).
//
// Потоки — как у SpaceNoiseEmbedded:
//  - addParameters()  — при сборке ParameterLayout (до создания APVTS);
//  - attach(), applyPreset(), getPreset*() — message thread;
//  - prepare()        — prepareToPlay;
//  - beginBlock(), engine(), render() — аудиопоток, без аллокаций и локов.

#include "space/link/PhysicsAnalyzer.h"
#include "space/link/PhysicsFrame.h"
#include "space/plugin/FactoryPreset.h"
#include "space_va/VaEngine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

namespace space::va_plugin
{

class SpaceVAEmbedded
{
public:
    static constexpr const char* kDefaultPrefix = "va_";

    static void addParameters(juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                              const juce::String& prefix = kDefaultPrefix);

    SpaceVAEmbedded();

    void attach(juce::AudioProcessorValueTreeState& state, const juce::String& prefix = kDefaultPrefix);
    void prepare(double sampleRate, int maxBlockSize);

    // Раз в аудиоблок, до render(). frame == nullptr — физики нет. bpm — для Delay Sync.
    void beginBlock(const space::link::PhysicsFrame* frame, double bpm = 120.0) noexcept;

    space::va::VaEngine& engine() noexcept { return vaEngine; }
    void render(float* left, float* right, int n) noexcept { vaEngine.render(left, right, n); }
    void resetAll() noexcept;

    // Сколько физики тела в его голосах: 1 — как ручки инструмента, 0 — тело звук не трогает, 2 — вдвое.
    // Для хоста, где один инструмент играют несколько тел (3Body: синт поля, у каждого тела своя доля).
    void setBodyPhysics(int body, float amount) noexcept
    {
        if (body >= 0 && body < static_cast<int>(bodyAmount.size()))
            bodyAmount[static_cast<std::size_t>(body)] = amount;
    }

    int getNumPresets() const noexcept { return static_cast<int>(presets.size()); }
    juce::String getPresetName(int index) const;
    void applyPreset(int index); // трогает только параметры Space VA, не ручки физики

    double getTailSeconds() const noexcept;

private:
    float get(int i) const noexcept { return raw[static_cast<std::size_t>(i)]->load(std::memory_order_relaxed); }
    int getInt(int i) const noexcept { return static_cast<int>(std::lround(get(i))); }

    juce::AudioProcessorValueTreeState* apvts = nullptr;
    juce::String idPrefix;
    std::vector<std::atomic<float>*> raw;
    std::array<std::atomic<float>*, 3> physRaw {};
    std::vector<space::plugin::FactoryPreset> presets;

    space::va::VaEngine vaEngine;
    space::va::VaEngineSettings settings;
    space::link::PhysicsAnalyzer physics;
    std::array<float, space::link::PhysicsFrame::kMaxBodies> bodyAmount { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    std::array<space::link::BodyDrive, space::link::PhysicsFrame::kMaxBodies> drives {};
};

} // namespace space::va_plugin
