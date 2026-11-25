#pragma once

#include <JuceHeader.h>
#include <atomic>

#include "Params.h"
#include "core/Scenarios.h"
#include "core/Simulation.h"
#include "core/Music.h"
#include "core/ModuleChain.h"

// Снимок состояния для UI. Аудиопоток пишет его под try-lock (никогда не ждёт),
// UI копирует под обычным lock раз в кадр.
struct SceneSnapshot
{
    struct BodyState
    {
        float x = 0, y = 0, z = 0;
        float mass = 0;
        tb::Role role = tb::Role::Carrier;
        int scale = 0;               // уже разрешённый (с учётом лада по умолчанию)
    };

    std::uint32_t generation = 0;    // меняется при пересборке системы
    int count = 0;
    BodyState bodies[tb::kMaxBodies];
    double simTime = 0;
    double energyDrift = 0;          // %
    int voices = 0;
    double cpu = 0;                  // загрузка аудиоблока, 0…1
};

// Правки тел поверх сценария — источник правды на message thread.
// Отсюда же — state плагина и базовые значения слайдеров в UI.
struct SystemConfig
{
    struct BodyEdit
    {
        bool hasMass = false;  double mass = 0;
        bool hasSpeed = false; double speed = 0;
        bool hasRole = false;  tb::Role role = tb::Role::Carrier;
        bool hasScale = false; int scale = tb::kDefaultScale;
    };

    tb::Scenario scenario = tb::Scenario::Figure8;
    bool randomize = false;
    std::uint32_t seed = 1;
    std::array<BodyEdit, tb::kMaxBodies> edits {};

    // модуль каждого тела (используется, когда тело — извлекатель) и порядок цепочки
    std::array<tb::ModuleSettings, tb::kMaxBodies> modules {};
    std::array<int, tb::kMaxBodies> order {};

    SystemConfig() { for (int i = 0; i < tb::kMaxBodies; ++i) order[(size_t) i] = i; }

    // Извлекатели в порядке цепочки.
    std::vector<int> chainOrder (const tb::BodySystem& sys) const
    {
        std::vector<int> v;
        for (int i = 0; i < sys.count; ++i)
            if (sys[i].role == tb::Role::Extractor) v.push_back (i);
        std::stable_sort (v.begin(), v.end(), [this] (int a, int b) { return order[(size_t) a] < order[(size_t) b]; });
        return v;
    }
};

class ThreeBodyPadProcessor : public juce::AudioProcessor,
                              public juce::ChangeBroadcaster
{
public:
    ThreeBodyPadProcessor();
    ~ThreeBodyPadProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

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
    const SystemConfig& getConfig() const { return config; }
    // Система сценария с правками массы/роли/лада (без живых позиций) — база для UI.
    const tb::BodySystem& getBaseSystem() const { return baseSystem; }

    void loadScenario (tb::Scenario s, bool randomize);
    void resetSystem();                      // пересборка текущего сценария (новый seed при рандоме)
    void setBodyMass (int i, double m);
    void setBodySpeed (int i, double v);
    void setBodyRole (int i, tb::Role r);
    void setBodyScale (int i, int scale);    // tb::kDefaultScale = «по умолчанию»
    void setBodyModule (int i, const tb::ModuleSettings& m);
    void moveInChain (int i, int direction); // −1 выше, +1 ниже среди извлекателей

    // Настройки вида (следы, сетка, камера…) — хранятся в state, не автоматизируются.
    juce::ValueTree getViewState() { return apvts.state.getOrCreateChildWithName ("View", nullptr); }

    // UI забирает свежий снимок.
    void copySnapshot (SceneSnapshot& out) const;

private:
    struct Command
    {
        enum Type : int { Rebuild, SetMass, SetSpeed, SetRole, SetScale, SetModule, SetOrder } type = Rebuild;
        int body = 0;
        double value = 0;
        int ivalue = 0;
        bool flag = false;
        std::uint32_t seed = 1;
        tb::ModuleSettings module {};
    };

    void push (const Command& c);
    void syncPendingConfig();                // переполнение очереди → полная синхронизация
    void applyFullConfig (const SystemConfig& c);
    void pushFullConfig();                   // Rebuild + все правки
    void rebuildBaseSystem();
    void updateTail();
    std::atomic<double> tailSeconds { 6.5 };
    void applyCommand (const Command& c);
    void publishSnapshot (int numSamples);

    juce::AudioProcessorValueTreeState apvts;

    // кэш указателей на параметры (чтение в аудиопотоке)
    std::atomic<float>* pRun = nullptr;
    std::atomic<float>* pTimeSpeed = nullptr;
    std::atomic<float>* pSync = nullptr;
    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pGlideRange = nullptr;
    std::atomic<float>* pScale = nullptr;
    std::atomic<float>* pRoot = nullptr;
    std::atomic<float>* pBand = nullptr;
    std::atomic<float>* pField = nullptr;
    std::atomic<float>* pVoid = nullptr;
    std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pInGain = nullptr;
    std::atomic<float>* pOutput = nullptr;

    // ── message thread ──
    SystemConfig config;
    tb::BodySystem baseSystem;

    // ── UI → аудио ──
    static constexpr int kFifoSize = 1024;
    juce::AbstractFifo fifo { kFifoSize };
    std::array<Command, kFifoSize> commands {};
    // Если очередь переполнилась (аудио стоит, а UI шлёт правки), аудиопоток
    // забирает конфиг целиком отсюда — ни одна правка не теряется.
    std::atomic<bool> resyncPending { false };
    juce::SpinLock pendingLock;
    SystemConfig pendingConfig;

    // ── аудиопоток ──
    tb::Simulation sim;
    tb::ModuleChain chain;
    tb::MusicFrame frame;
    double sampleRate = 48000;
    double stepAccumulator = 0;
    double energy0 = 0;
    std::uint32_t generation = 0;
    int energyCountdown = 0;
    double lastDrift = 0;
    juce::SmoothedValue<float> mixSmoothed, inGainSmoothed, outGainSmoothed;
    juce::AudioProcessLoadMeasurer loadMeasurer;

    // ── аудио → UI ──
    mutable juce::SpinLock snapshotLock;
    SceneSnapshot snapshot;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyPadProcessor)
};
