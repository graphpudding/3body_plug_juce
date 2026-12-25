#pragma once

// Сборка с RTSan (THREEBODY_SANITIZE=realtime): аудиопоток помечен nonblocking — RTSan ловит в нём
// аллокации, локи и системные вызовы. В обычных сборках пусто.
#if defined(__has_feature)
 #if __has_feature(realtime_sanitizer)
  #define THREEBODY_AUDIO_THREAD [[clang::nonblocking]]
 #endif
#endif
#ifndef THREEBODY_AUDIO_THREAD
 #define THREEBODY_AUDIO_THREAD
#endif

// 3Body MIDI: тела летают, кольца полей носителей — ноты. Извлекатель жмёт ноту
// кольца, в котором он сейчас, и подтягивает её бендом ±1; в пересечении полей —
// созвучие. Аудио не выдаёт (выход тихий), только MIDI.

#include <JuceHeader.h>
#include <atomic>
#include <map>
#if THREEBODY_LICENSING
 #include <nexora/LicenseManager.h>
#endif

#include "MidiParams.h"
#include "HostControl.h"
#include "core/Scenarios.h"
#include "core/Simulation.h"
#include "core/MidiVoices.h"
#include "core/OrbitControl.h"
#include "ui/SceneSource.h"


// Правки тел поверх сценария — источник правды на message thread.
struct MidiSystemConfig
{
    struct BodyEdit
    {
        bool hasMass = false;  double mass = 0;
        bool hasSpeed = false; double speed = 0;
        bool hasRole = false;  tb::Role role = tb::Role::Carrier;
        bool hasScale = false; int scale = tb::kDefaultScale;
        bool hasField = false; double fieldScale = 1; // носитель: размер поля × авто
        bool hasOrbit = false; double orbitShape = 0, orbitSize = 1; // ручки орбиты: e и × полуоси
        bool hasNotes = false; tb::FieldNotes notes;     // носитель: тоника, октавы, сдвиг, направление, свой лад, кривая колец
        bool mute = false;                          // тело летает, но нот не шлёт
        int transpose = 0;                          // извлекатель: сдвиг нот в полутонах
        std::array<std::int8_t, tb::kMaxBodies> transposeBy {}; // добавка в поле конкретного носителя
        bool split = false;                         // извлекатель: свой MIDI-канал на каждое поле и на Space
    };

    tb::Scenario scenario = tb::Scenario::Figure8;
    bool randomize = false;
    std::uint32_t seed = 1;
    std::uint32_t rebuildId = 0;     // растёт на каждый Reset — аудио пересобирает систему
    std::array<BodyEdit, tb::kMaxBodies> edits {};
    tb::SpaceMode spaceMode = tb::SpaceMode::Off; // Space: Off / Fill / Sequence, с центром в центре сцены
    bool spaceOver = false;          // Space звучит и поверх полей носителей
    BodyEdit space;                  // его лад / ноты / аккорд / размер колец

    // Опоры сцены (3D: dev-панель Scene, visuals.json / kDefaults; в проект не сохраняются): ручки тел —
    // множители к ним. Поле = field × ручка Rings, полуось = orbitSize × ручка Size; e — старт ручки Shape.
    struct Base
    {
        std::array<double, tb::kMaxBodies> field, orbitSize, orbitShape; // orbitShape < 0 — как в сценарии
        double space = 1;
        Base() { field.fill (1); orbitSize.fill (1); orbitShape.fill (-1); }
    };
    Base base;
    std::uint32_t baseId = 0;        // растёт при смене опор — аудио пересобирает систему

    // Сцена без правок (rebuildBaseSystem): от неё считаются параметры хоста — масса ×, форма +, лад и ноты
    // «как в сцене» (HostControl.h). Едет вместе с конфигом в аудиопоток.
    struct Scene
    {
        int count = 0;
        std::array<double, tb::kMaxBodies> mass {}, shape0 {};
        std::array<bool, tb::kMaxBodies> orbitRoot {};
        std::array<int, tb::kMaxBodies> scale {};
        std::array<tb::FieldNotes, tb::kMaxBodies> notes {};
        int spaceScale = tb::kDefaultScale;
        tb::FieldNotes spaceNotes;
    };
    Scene scene;
};

#if THREEBODY_SOUND
class SoundBank;
#endif

class ThreeBodyMidiProcessor : public juce::AudioProcessor,
                               public juce::ChangeBroadcaster,
                               public SceneSource
{
public:

    static constexpr int kBendRange = 1; // ±1: подтяжка внутри кольца; плагин сам шлёт синту RPN 0

    ThreeBodyMidiProcessor();
    ~ThreeBodyMidiProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) THREEBODY_AUDIO_THREAD override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) THREEBODY_AUDIO_THREAD override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return "Default"; } // VST3 validator: у программы должно быть имя
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Версия формата состояния (корень, "stateVersion"): 0 — проекты 0.3.1 и раньше (свойства не было).
    // Поднимать, когда старое состояние нужно читать иначе; миграция — в setStateInformation.
    static constexpr int kStateVersion = 1;
    int loadedStateVersion() const { return lastLoadedStateVersion; } // версия последнего загруженного состояния (тесты)
    void syncHostParams();
    // жест в окне плагина (зажата мышь / открыт список): правки параметров хоста — одним жестом до endUiGesture
    void beginUiGesture();
    void endUiGesture();          // параметры хоста → config (message thread; таймер — 15 раз в секунду, тесты — сами)

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    // ── API для UI (только message thread) ──
    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    const MidiSystemConfig& getConfig() const { return config; }

    void loadScenario (tb::Scenario s, bool randomize);
    void resetSystem();    // правки тел — к сцене (Mute, Split, Transpose остаются); так открывается сцена
    void restartSystem();  // ↺ у Play: тела — на старт сцены, все настройки остаются
    void resetAll();       // «сбросить всё» в углу: сцена как с нуля, синты сцены, общие ручки по умолчанию
    void setBodyMass (int i, double m);
    void setBodySpeed (int i, double v);
    void setBodyRole (int i, tb::Role r);
    void setBodyScale (int i, int scale);
    void setBodyMute (int i, bool mute);
    void setBodyFieldScale (int i, double scale);   // носитель: размер поля × авто-размер

    static constexpr double kFieldScaleMin = 0.25, kFieldScaleMax = 4.0;

    // Space — «тело» с номером kSpace для setBodyScale / setBodyNotes / setBodyFieldScale.
    static constexpr int kSpace = tb::kMaxBodies;
    void setBodyNotes (int i, const tb::FieldNotes& n);
    void setSpaceMode (tb::SpaceMode m);
    tb::SpaceMode spaceMode() const { return config.spaceMode; }
    void setSpaceOver (bool over);
    bool spaceOver() const { return config.spaceOver; }

    // Каналы (режим Channels): Split — свой канал извлекателю на каждое поле и на Space.
    void setBodySplit (int i, bool split);
    void setBodyTranspose (int i, int semis, int carrier = -1); // извлекатель: ноты тела — на столько полутонов (carrier ≥ 0 — только в поле этого носителя)
    int bodyTranspose (int i, int carrier = -1) const
    {
        if (i < 0 || i >= tb::kMaxBodies) return 0;
        return carrier >= 0 && carrier < tb::kMaxBodies ? config.edits[(size_t) i].transposeBy[(size_t) carrier] : config.edits[(size_t) i].transpose;
    }
    void clearCarrierTranspose (int i);         // убрать добавки по носителям (синт снова один на тело)
    tb::ChannelMap channelMap() const { return tb::makeChannelMap (baseSystem); }
    bool canSplit (int i) const { return tb::channelsNeeded (baseSystem, i, true) <= 16; }
    int channelsIfSplit (int i) const { return tb::channelsNeeded (baseSystem, i, true); }

    // Ручки орбиты тела: shape — эксцентриситет, size — × опорной полуоси (опора — × номинальной).
    void setBodyOrbit (int i, double shape, double size);
    // Ручки в карточке: поле (× опоры; i = kSpace — Space) и старт ручки Shape (опора или сценарий).
    double fieldKnob (int i) const;
    double orbitShape0 (int i) const;
    // Номинальная орбита тела (как задал сценарий); valid = false — у тела ручек нет.
    tb::OrbitShape nominalOrbit (int i) const;
    bool hasOrbitKnobs() const;

    // Выделенное тело (вид "selected"; −1 — самое тяжёлое): им управляет блок слева.
    int selectedBody();
    // проверка встроенного звука (живой режим и значок «звук выключен»)
#if THREEBODY_SOUND
    float takeSoundPeak() noexcept { return soundPeakHold.exchange (0.0f); }
    int soundNoteCount() const noexcept { return soundNotes.load(); }
#else
    float takeSoundPeak() noexcept { return 0.0f; }
    int soundNoteCount() const noexcept { return 0; }
#endif
    void selectBody (int i);

    // ── SceneSource ──
    juce::ValueTree getViewState() override { return apvts.state.getOrCreateChildWithName ("View", nullptr); }
    void copySnapshot (SceneSnapshot& out) const override;
    const tb::BodySystem& getBaseSystem() const override { return baseSystem; }
    void setTimeSpeed (float v) override
    {
        if (auto* p = apvts.getParameter (mid::timeSpeed))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (v));
            p->endChangeGesture();
        }
    }
    tb::Role scenarioRole (int i) const override { return i >= 0 && i < tb::kMaxBodies ? scenarioRoles[(size_t) i] : tb::Role::Carrier; }
    SceneFieldParams getFieldParams() const override;
    bool showNoteLabels() const override { return true; }
    // хвост — часть витка, по времени симуляции: у пресета — свой, у классических — 20 единиц
    double trailSimTime() const override { return baseSystem.trailTime > 0 ? baseSystem.trailTime : 20.0; }
    bool cameraControls() const override { return true; }
    int sceneKey() const override { return (int) config.scenario; }
    void sceneBaseChanged() override;        // dev-панель поправила опоры — пересобрать сцену

    tb::MidiOutMode outputMode() const { return (tb::MidiOutMode) juce::jlimit (0, 1, (int) pOutMode->load()); }

#if THREEBODY_SOUND
    // встроенный звук: инструмент каждого тела (параметры, пресет) — для панели
    SoundBank& soundBank() { return *sound; }
#endif

#if THREEBODY_LICENSING
    // лицензия: одна на процесс DAW, общая для всех экземпляров; редактор показывает её состояние
    nexora::LicenseManager& getLicense() { return *license; }
#endif

private:
    void frameScene (tb::Scenario s); // камера — вся сцена в кадре, выделение снято
#if THREEBODY_LICENSING
    juce::SharedResourcePointer<nexora::LicenseManager> license;
#endif
    void rebuildBaseSystem();
    static MidiSystemConfig::Base loadBase (tb::Scenario s); // опоры сцены из visuals (в 2D — единицы)
    void publishConfig();                    // config → аудиопоток
    void applyConfig (const MidiSystemConfig& c, juce::MidiBuffer& midi, int sampleOffset);
    void buildSystem (const MidiSystemConfig& c);
    tb::MidiVoiceParams readParams() const;
    void flush (juce::MidiBuffer& midi, int sampleOffset);
    void publishSnapshot (int numSamples);
    void applyOrbitKnobs (const MidiSystemConfig& c);
    void applySpace (const MidiSystemConfig& c);
    static void saveNotes (juce::ValueTree& t, const tb::FieldNotes& n);
    static void loadNotes (const juce::ValueTree& t, MidiSystemConfig::BodyEdit& e);

    hostctl::Names hostNames;    // имена тел для имён параметров хоста — до apvts (параметры держат ссылку)
    juce::AudioProcessorValueTreeState apvts;
    hostctl::Refs host;          // параметры хоста: тела, поля, Space

    // хост → config (message thread): перенос значений параметров в правки тел; UI — не чаще 5 раз в секунду
    struct HostSync : juce::Timer { std::function<void()> tick; void timerCallback() override { if (tick) tick(); } };
    HostSync hostSync;
    bool hostUiDirty = false;
    bool hostForce = true;
    bool uiGesture = false;
    std::vector<juce::RangedAudioParameter*> gestureParams; // параметры, чей жест открыт жестом окна
    std::vector<juce::RangedAudioParameter*>* gestureOpen() { return uiGesture ? &gestureParams : nullptr; }       // следующий writeHostParams — все параметры (смена сцены, Reset, загрузка проекта)
    std::array<hostctl::View, tb::kMaxBodies> hostLast {}; // что плагин последним записал в параметры (или взял из хоста)
    hostctl::SpaceView hostLastSpace;
    juce::uint32 hostUiSent = 0;
    void writeHostParams();      // config → параметры хоста (message thread)
    static bool overlayHostParams (MidiSystemConfig& c, const hostctl::Refs& h); // параметры → правки; true — что-то поменялось

    std::atomic<float>* pRun = nullptr;
    std::atomic<float>* pTimeSpeed = nullptr;
    std::atomic<float>* pOutMode = nullptr;
#if THREEBODY_SOUND
    std::atomic<float>* pSound = nullptr;
    std::atomic<float>* pSoundVolume = nullptr;
    std::unique_ptr<SoundBank> sound;
    bool soundOn = false;        // аудиопоток: звук включён (в этом блоке)
    float soundGain = 0;         // аудиопоток: сглаженная громкость
    void soundPalette (tb::Scenario s);        // сказать банку набор синтов этой системы
    void soundDefaults (tb::Scenario s);       // поставить системе её набор (зашитый вручную или по палитре)
    static constexpr int kSoundDefaultsVersion = 3; // 3: у тела один синт на все поля носителей
    int lastLoadedStateVersion = kStateVersion;
    std::atomic<bool> releasedOff { false }; // хост позвал releaseResources: первый блок после — отпустить все ноты
    std::map<int, juce::ValueTree> soundSets;  // message thread: набор синтов каждой системы (у системы — свои)
    float pauseGain = 1;         // аудиопоток: затухание на паузе (0 — тишина, синты замерли)
    std::atomic<float> soundPeakHold { 0.0f }; // проверка звука: наибольший уровень выхода с прошлого опроса
    std::atomic<int> soundNotes { 0 };         // и сколько нот ушло во встроенные синты
    void soundRender (juce::AudioBuffer<float>& buffer, int start, int n);
#endif

    // ── message thread ──
    MidiSystemConfig config;
    tb::BodySystem baseSystem;
    std::array<tb::Role, tb::kMaxBodies> scenarioRoles {}; // роли тел в сценарии до правок пользователя

    // ── UI → аудио: последний конфиг целиком; аудио применяет разницу ──
    juce::SpinLock pendingLock;
    MidiSystemConfig pendingConfig;
    std::atomic<std::uint32_t> pendingVersion { 1 };

    // ── аудиопоток ──
    tb::Simulation sim;
    tb::MidiVoices voices;
    tb::OrbitControl orbits;
    // поворот каждого тела для длины хвоста — считается в аудиопотоке каждый control-тик,
    // чтобы на ×20 быстрый пролёт перицентра не терялся между кадрами UI
    std::array<double, tb::kMaxBodies> turnSum {};
    std::array<double, tb::kMaxBodies> turnLast {};
    std::array<bool, tb::kMaxBodies> turnHas {};
    void trackTurns();
    tb::MidiEventList events;
    MidiSystemConfig applied;
    MidiSystemConfig hostScratch;      // аудиопоток: конфиг этого блока с параметрами хоста (без выделения памяти)
    std::uint32_t appliedVersion = 0;
    std::uint32_t hostAppliedVersion = ~0u;
    bool built = false;
    double sampleRate = 48000;
    double stepAccumulator = 0;
    double energy0 = 0;
    std::uint32_t generation = 0;
    int energyCountdown = 0;
    double lastDrift = 0;
    std::atomic<std::uint32_t> muteMask { 0 };
    bool bypassedOff = false;
    bool hostStoppedOff = false;   // транспорт хоста стоит — ноты уже погашены
    juce::AudioProcessLoadMeasurer loadMeasurer;

    // ── аудио → UI ──
    mutable juce::SpinLock snapshotLock;
    SceneSnapshot snapshot;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyMidiProcessor)
};
