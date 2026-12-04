#include "SpaceVAEmbedded.h"

// по относительному пути: у Space Noise в путях включения — свои Parameters.h / Presets.h
#include "../src/Parameters.h"
#include "../src/Presets.h"

namespace space::va_plugin
{

namespace
{
struct PhysParam
{
    const char* id;
    const char* name;
    float def;
};
constexpr std::array<PhysParam, 3> kPhys { {
    { "phys_speed", "Physics: Speed > Brightness", 0.3f },
    { "phys_accel", "Physics: Acceleration > Brightness", 0.3f },
    { "phys_pan", "Physics: Position > Pan", 0.7f },
} };
} // namespace

void SpaceVAEmbedded::addParameters(juce::AudioProcessorValueTreeState::ParameterLayout& layout, const juce::String& prefix)
{
    auto group = std::make_unique<juce::AudioProcessorParameterGroup>(prefix + "group", "Space VA", "|");
    for (auto& p : createSpaceVAParameters(prefix))
        group->addChild(std::move(p));
    for (const auto& p : kPhys)
        group->addChild(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { prefix + p.id, 1 }, p.name, juce::NormalisableRange<float> { 0.0f, 1.0f }, p.def,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction(
                [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + " %"; })));
    layout.add(std::move(group));
}

SpaceVAEmbedded::SpaceVAEmbedded() : presets(createSpaceVAPresets()) {}

void SpaceVAEmbedded::attach(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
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
    vaEngine.enableBodyLinks();
}

void SpaceVAEmbedded::prepare(double sampleRate, int maxBlockSize)
{
    vaEngine.prepare(sampleRate, maxBlockSize);
    physics.reset();
}

void SpaceVAEmbedded::beginBlock(const space::link::PhysicsFrame* frame, double bpm) noexcept
{
    jassert(!raw.empty());
    if (raw.empty())
        return;
    namespace dsp = space::dsp;
    namespace va = space::va;
    auto g = [this](Param p) { return get(static_cast<int>(p)); };
    auto gi = [this](Param p) { return getInt(static_cast<int>(p)); };

    // то же, что SpaceVAProcessor::beginBlock (плагин Space VA)
    auto& p = settings.voice;
    p.osc1Wave = static_cast<dsp::Waveform>(gi(Param::Osc1Wave));
    p.osc1Level = g(Param::Osc1Level);
    p.osc2Wave = static_cast<dsp::Waveform>(gi(Param::Osc2Wave));
    p.osc2Level = g(Param::Osc2Level);
    p.osc2Octave = gi(Param::Osc2Octave);
    p.osc2Semitone = gi(Param::Osc2Semi);
    p.osc2FineCents = g(Param::Osc2Fine);
    p.subSine = gi(Param::SubWave) == 1;
    p.subLevel = g(Param::SubLevel);
    p.noiseLevel = g(Param::NoiseLevel);
    p.unisonVoices = gi(Param::Unison);
    p.unisonDetuneCents = g(Param::UnisonDetune);
    p.unisonSpread = g(Param::UnisonSpread);
    p.phaseRetrigger = gi(Param::OscPhase) == 1;
    p.drift = g(Param::Drift);
    p.filterType = static_cast<va::FilterType>(gi(Param::FilterType));
    p.cutoffHz = g(Param::Cutoff);
    p.resonance = g(Param::Resonance);
    p.drive = g(Param::Drive);
    p.filterEnvAmount = g(Param::FilterEnvAmount);
    p.keyTrack = g(Param::KeyTrack);
    p.velToCutoff = g(Param::VelToCutoff);
    p.filterEnv = { g(Param::FEnvAttack), g(Param::FEnvDecay), g(Param::FEnvSustain), g(Param::FEnvRelease) };
    p.ampEnv = { g(Param::AEnvAttack), g(Param::AEnvDecay), g(Param::AEnvSustain), g(Param::AEnvRelease) };
    p.velToAmp = g(Param::VelToAmp);
    auto lfo = [&](Param shape, Param rate, Param dest, Param amount, Param retrig) {
        va::LfoParams l;
        l.shape = static_cast<dsp::LfoShape>(gi(shape));
        l.rateHz = g(rate);
        l.dest = static_cast<va::LfoDest>(gi(dest));
        l.amount = g(amount);
        l.retrigger = g(retrig) > 0.5f;
        return l;
    };
    p.lfo[0] = lfo(Param::Lfo1Shape, Param::Lfo1Rate, Param::Lfo1Dest, Param::Lfo1Amount, Param::Lfo1Retrig);
    p.lfo[1] = lfo(Param::Lfo2Shape, Param::Lfo2Rate, Param::Lfo2Dest, Param::Lfo2Amount, Param::Lfo2Retrig);
    p.bendRange = g(Param::BendRange);
    p.mwVibrato = g(Param::MwVibrato);
    p.mwCutoff = g(Param::MwCutoff);
    p.atVibrato = g(Param::AtVibrato);
    p.atCutoff = g(Param::AtCutoff);
    p.glideSeconds = g(Param::Glide);
    settings.mode = static_cast<dsp::VoiceMode>(gi(Param::VoiceMode));
    settings.polyphony = gi(Param::Polyphony);

    settings.chorusRate = g(Param::ChorusRate);
    settings.chorusDepth = g(Param::ChorusDepth);
    settings.chorusMix = g(Param::ChorusMix);
    settings.delaySeconds = g(Param::DelayTime) * 0.001;
    if (const int sync = gi(Param::DelaySync); sync > 0)
        settings.delaySeconds = delaySyncBeats(sync) * 60.0 / std::max(20.0, bpm);
    settings.delayFeedback = g(Param::DelayFeedback);
    settings.delayDamp = g(Param::DelayDamp);
    settings.delayPingPong = g(Param::DelayPingPong) > 0.5f;
    settings.delayMix = g(Param::DelayMix);
    settings.reverbSize = g(Param::ReverbSize);
    settings.reverbDecay = g(Param::ReverbDecay);
    settings.reverbDamp = g(Param::ReverbDamp);
    settings.reverbPredelay = g(Param::ReverbPredelay);
    settings.reverbMix = g(Param::ReverbMix);
    settings.outputDb = g(Param::Output);
    vaEngine.setSettings(settings);

    if (frame != nullptr)
    {
        space::va::VaPhysicsAmounts a;
        a.speedToBrightness = physRaw[0]->load(std::memory_order_relaxed);
        a.accelToBrightness = physRaw[1]->load(std::memory_order_relaxed);
        a.panAmount = physRaw[2]->load(std::memory_order_relaxed);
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
        vaEngine.setBodies(drives, a);
    }
}

void SpaceVAEmbedded::resetAll() noexcept
{
    vaEngine.resetBodies();
    physics.reset();
}

juce::String SpaceVAEmbedded::getPresetName(int index) const
{
    return index >= 0 && index < getNumPresets() ? presets[static_cast<std::size_t>(index)].name : juce::String();
}

void SpaceVAEmbedded::applyPreset(int index)
{
    jassert(apvts != nullptr);
    if (apvts == nullptr || index < 0 || index >= getNumPresets())
        return;
    for (int i = 0; i < static_cast<int>(Param::Count); ++i)
        if (auto* prm = apvts->getParameter(idPrefix + paramId(static_cast<Param>(i))))
            prm->setValueNotifyingHost(prm->getDefaultValue());
    for (const auto& [id, value] : presets[static_cast<std::size_t>(index)].values)
    {
        auto* prm = apvts->getParameter(idPrefix + id);
        jassert(prm != nullptr);
        if (prm != nullptr)
            prm->setValueNotifyingHost(prm->convertTo0to1(value));
    }
}

double SpaceVAEmbedded::getTailSeconds() const noexcept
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

} // namespace space::va_plugin
