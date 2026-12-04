#include "SpaceNoiseEmbedded.h"

#include "ParamMapping.h"
#include "Parameters.h"
#include "Presets.h"

namespace space::noise_plugin
{

namespace
{
// Ручки "сколько физики" — есть только во встроенном режиме.
struct PhysParam
{
    const char* id;
    const char* name;
    float def;
};
constexpr std::array<PhysParam, 4> kPhys { {
    { "phys_speed", "Physics: Speed > Intensity", 0.5f },
    { "phys_accel", "Physics: Acceleration > Intensity", 0.25f },
    { "phys_close", "Physics: Closeness > Intensity", 0.35f },
    { "phys_pan", "Physics: Position > Pan", 0.7f },
} };
} // namespace

void SpaceNoiseEmbedded::addParameters(juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                                       const juce::String& prefix)
{
    auto group = std::make_unique<juce::AudioProcessorParameterGroup>(prefix + "group", "Space Noise", "|");
    for (auto& p : createSpaceNoiseParameters(prefix))
        group->addChild(std::move(p));
    for (const auto& p : kPhys)
        group->addChild(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { prefix + p.id, 1 }, p.name, juce::NormalisableRange<float> { 0.0f, 1.0f }, p.def,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction(
                [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + " %"; })));
    layout.add(std::move(group));
}

SpaceNoiseEmbedded::SpaceNoiseEmbedded() : presets(createSpaceNoisePresets()) {}

void SpaceNoiseEmbedded::attach(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
{
    apvts = &state;
    idPrefix = prefix;
    raw.assign(static_cast<std::size_t>(Param::Count), nullptr);
    for (int i = 0; i < static_cast<int>(Param::Count); ++i)
    {
        raw[static_cast<std::size_t>(i)] = state.getRawParameterValue(prefix + paramId(static_cast<Param>(i)));
        jassert(raw[static_cast<std::size_t>(i)] != nullptr); // addParameters() с тем же префиксом не вызван?
    }
    for (std::size_t i = 0; i < kPhys.size(); ++i)
    {
        physRaw[i] = state.getRawParameterValue(prefix + kPhys[i].id);
        jassert(physRaw[i] != nullptr);
    }
    noiseEngine.enableBodyLinks();
}

void SpaceNoiseEmbedded::prepare(double sampleRate, int maxBlockSize)
{
    noiseEngine.prepare(sampleRate, maxBlockSize);
    if (!raw.empty())
        noiseEngine.setOutputGainImmediately(get(static_cast<int>(Param::Output)));
    physics.reset();
}

void SpaceNoiseEmbedded::beginBlock(const space::link::PhysicsFrame* frame) noexcept
{
    jassert(!raw.empty()); // attach() не вызван
    if (raw.empty())
        return;
    fillNoiseSettings([this](Param p) { return get(static_cast<int>(p)); }, settings);
    noiseEngine.setSettings(settings);

    if (frame != nullptr)
    {
        space::noise::PhysicsAmounts amounts;
        amounts.speedToIntensity = physRaw[0]->load(std::memory_order_relaxed);
        amounts.accelToIntensity = physRaw[1]->load(std::memory_order_relaxed);
        amounts.closenessToIntensity = physRaw[2]->load(std::memory_order_relaxed);
        amounts.panAmount = physRaw[3]->load(std::memory_order_relaxed);
        drives = physics.update(*frame);
        for (std::size_t t = 0; t < drives.size(); ++t)
            if (const float k = bodyAmount[t]; k != 1.0f)
            {
                auto& d = drives[t];
                d.speed = 0.5f + (d.speed - 0.5f) * k;
                d.accel = 0.5f + (d.accel - 0.5f) * k;
                d.closeness = 0.5f + (d.closeness - 0.5f) * k;
                d.pan *= std::min(k, 1.0f);
            }
        noiseEngine.setBodies(drives, amounts);
    }
}

void SpaceNoiseEmbedded::resetAll() noexcept
{
    noiseEngine.resetBodies();
    physics.reset();
}

juce::String SpaceNoiseEmbedded::getPresetName(int index) const
{
    return index >= 0 && index < getNumPresets() ? presets[static_cast<std::size_t>(index)].name : juce::String();
}

void SpaceNoiseEmbedded::applyPreset(int index)
{
    jassert(apvts != nullptr);
    if (apvts == nullptr || index < 0 || index >= getNumPresets())
        return;
    // Как в самостоятельном плагине: всё к значениям по умолчанию, потом значения пресета.
    for (int i = 0; i < static_cast<int>(Param::Count); ++i)
        if (auto* p = apvts->getParameter(idPrefix + paramId(static_cast<Param>(i))))
            p->setValueNotifyingHost(p->getDefaultValue());
    for (const auto& [id, value] : presets[static_cast<std::size_t>(index)].values)
    {
        auto* p = apvts->getParameter(idPrefix + id);
        jassert(p != nullptr);
        if (p != nullptr)
            p->setValueNotifyingHost(p->convertTo0to1(value));
    }
}

double SpaceNoiseEmbedded::getTailSeconds() const noexcept
{
    if (raw.empty())
        return 0.0;
    double tail = get(static_cast<int>(Param::AEnvRelease));
    if (get(static_cast<int>(Param::DelayMix)) > 0.0f)
        tail += 2.0 * 3.0 / std::max(0.05, 1.0 - static_cast<double>(get(static_cast<int>(Param::DelayFeedback))));
    if (get(static_cast<int>(Param::ReverbMix)) > 0.0f)
        tail += get(static_cast<int>(Param::ReverbDecay));
    return tail;
}

} // namespace space::noise_plugin
