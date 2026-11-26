#pragma once

// 3Body MIDI: тела летают, каждый извлекатель держит одну ноту и плавно ведёт
// её pitch bend'ом. Аудио не выдаёт (выход тихий), только MIDI.

#include <JuceHeader.h>
#include <atomic>

#include "MidiParams.h"
#include "core/Scenarios.h"
#include "core/Simulation.h"
#include "core/MidiVoices.h"
#include "ui/SceneSource.h"

#if THREEBODY_CLAP
 #include <clap-juce-extensions/clap-juce-extensions.h>
 #include "ClapNotes.h"
#endif

// Правки тел поверх сценария — источник правды на message thread.
struct MidiSystemConfig
{
    struct BodyEdit
    {
        bool hasMass = false;  double mass = 0;
        bool hasSpeed = false; double speed = 0;
        bool hasRole = false;  tb::Role role = tb::Role::Carrier;
        bool hasScale = false; int scale = tb::kDefaultScale;
        bool hasVoid = false;  int voidNote = -1;   // −1 — общая нота космоса
        bool mute = false;                          // тело летает, но нот не шлёт
    };

    tb::Scenario scenario = tb::Scenario::Figure8;
    bool randomize = false;
    std::uint32_t seed = 1;
    std::uint32_t rebuildId = 0;     // растёт на каждый Reset — аудио пересобирает систему
    std::array<BodyEdit, tb::kMaxBodies> edits {};
};

class ThreeBodyMidiProcessor : public juce::AudioProcessor,
                               public juce::ChangeBroadcaster,
                               public SceneSource
#if THREEBODY_CLAP
                             , public clap_juce_extensions::clap_juce_audio_processor_capabilities
#endif
{
public:
#if THREEBODY_CLAP
    // CLAP: ноты с note expression «Tuning» вместо pitch bend — без диапазона бенда.
    bool supportsOutboundEvents() override { return true; }
    bool supportsNoteDialectClap (bool) override { return true; }
    bool prefersNoteDialectClap (bool isInput) override { return ! isInput; }
    void addOutboundEventsToQueue (const clap_output_events* out, const juce::MidiBuffer& midi, int offset) override
    { clapNotes.translate (out, midi, offset, kBendRange); }
#endif

    static constexpr int kBendRange = 48; // ±48 — стандарт MPE; синт должен стоять так же

    ThreeBodyMidiProcessor();
    ~ThreeBodyMidiProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }

    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    // ── API для UI (только message thread) ──
    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    const MidiSystemConfig& getConfig() const { return config; }

    void loadScenario (tb::Scenario s, bool randomize);
    void resetSystem();
    void setBodyMass (int i, double m);
    void setBodySpeed (int i, double v);
    void setBodyRole (int i, tb::Role r);
    void setBodyScale (int i, int scale);
    void setBodyVoidNote (int i, int note);  // −1 — общая
    void setBodyMute (int i, bool mute);

    // ── SceneSource ──
    juce::ValueTree getViewState() override { return apvts.state.getOrCreateChildWithName ("View", nullptr); }
    void copySnapshot (SceneSnapshot& out) const override;
    const tb::BodySystem& getBaseSystem() const override { return baseSystem; }
    SceneFieldParams getFieldParams() const override;
    bool showNoteLabels() const override { return true; }

    tb::MidiOutMode outputMode() const { return (tb::MidiOutMode) juce::jlimit (0, 1, (int) pOutMode->load()); }

private:
    void rebuildBaseSystem();
    void publishConfig();                    // config → аудиопоток
    void applyConfig (const MidiSystemConfig& c, juce::MidiBuffer& midi, int sampleOffset);
    void buildSystem (const MidiSystemConfig& c);
    tb::MidiVoiceParams readParams() const;
    void flush (juce::MidiBuffer& midi, int sampleOffset);
    void publishSnapshot (int numSamples);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* pRun = nullptr;
    std::atomic<float>* pTimeSpeed = nullptr;
    std::atomic<float>* pScale = nullptr;
    std::atomic<float>* pRoot = nullptr;
    std::atomic<float>* pOutMode = nullptr;

    // ── message thread ──
    MidiSystemConfig config;
    tb::BodySystem baseSystem;

    // ── UI → аудио: последний конфиг целиком; аудио применяет разницу ──
    juce::SpinLock pendingLock;
    MidiSystemConfig pendingConfig;
    std::atomic<std::uint32_t> pendingVersion { 1 };

    // ── аудиопоток ──
    tb::Simulation sim;
    tb::MidiVoices voices;
    tb::MidiEventList events;
    MidiSystemConfig applied;
    std::uint32_t appliedVersion = 0;
    bool built = false;
    double sampleRate = 48000;
    double stepAccumulator = 0;
    double energy0 = 0;
    std::uint32_t generation = 0;
    int energyCountdown = 0;
    double lastDrift = 0;
    std::atomic<std::uint32_t> muteMask { 0 };
    bool bypassedOff = false;
    juce::AudioProcessLoadMeasurer loadMeasurer;

    // ── аудио → UI ──
    mutable juce::SpinLock snapshotLock;
    SceneSnapshot snapshot;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyMidiProcessor)
#if THREEBODY_CLAP
    ClapNoteTranslator clapNotes;
#endif
};
