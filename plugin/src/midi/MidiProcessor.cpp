#include "MidiProcessor.h"
#include "MidiEditor.h"
 #include "ui3d/Celestial.h"
#if THREEBODY_SOUND
 #include "SoundBank.h"
#endif
#if THREEBODY_FILAMENT
 #include "Scene3DData.h"
#endif

namespace {
// Место под MIDI блока в буфере хоста (~3600 событий по 9 байт): буфер растёт один раз, в первом блоке,
// а не посреди игры, когда событий вдруг больше обычного (смена сценария, allNotesOff) — RTSan, TEST_FINDINGS.md.
constexpr size_t kMidiReserveBytes = 32 * 1024;
constexpr int kChunk = 32;           // control-тик: шаги физики и обновление голосов
constexpr int kMaxStepsPerChunk = 400;

std::atomic<float>* param (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getRawParameterValue (id);
    jassert (p != nullptr);
    return p;
}

bool differs (double a, double b) { return std::abs (a - b) > 0.0; }
} // namespace

ThreeBodyMidiProcessor::ThreeBodyMidiProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "ThreeBodyMidi", mid::createLayout (hostNames))
{
    host.bind (apvts);
    pRun = param (apvts, mid::run);
    pTimeSpeed = param (apvts, mid::timeSpeed);
    pOutMode = param (apvts, mid::outMode);
#if THREEBODY_SOUND
    pSound = param (apvts, mid::sound);
    pSoundVolume = param (apvts, mid::soundVolume);
    sound = std::make_unique<SoundBank>();
#endif

    rebuildBaseSystem();
#if THREEBODY_SOUND
    soundDefaults (config.scenario);
#endif
    pendingConfig = config;
    writeHostParams();
    hostSync.tick = [this] { syncHostParams(); };
    hostSync.startTimerHz (15);
    voices.reset();
#if THREEBODY_LICENSING
    // только чтение файла лицензии — безопасно при скане плагинов в DAW
    license->configure ({ "3body", "3Body", JucePlugin_VersionString });
#endif
}

ThreeBodyMidiProcessor::~ThreeBodyMidiProcessor() = default;

double ThreeBodyMidiProcessor::getTailLengthSeconds() const
{
#if THREEBODY_SOUND
    if (pSound->load() > 0.5f) return sound->tailSeconds();
#endif
    return 0;
}

bool ThreeBodyMidiProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void ThreeBodyMidiProcessor::prepareToPlay (double sr, int samplesPerBlock)
{
    sampleRate = sr;
    loadMeasurer.reset (sr, samplesPerBlock);
#if THREEBODY_SOUND
    sound->prepare (sr, samplesPerBlock);
    soundGain = juce::Decibels::decibelsToGain (pSoundVolume->load());
#endif
#if THREEBODY_LICENSING
    license->notifyAudioStarted();
#endif
}

// Хост остановил аудио (выключил устройство, сменил частоту, убирает плагин). MIDI отсюда не послать:
// ноты отпускаются в первом блоке после нового prepareToPlay.
void ThreeBodyMidiProcessor::releaseResources()
{
    releasedOff.store (true, std::memory_order_release);
}

#if THREEBODY_SOUND
// Наборы синтов систем. 12 характеров (светлые, нейтральные, тёмные — вперемешку), в каждом шесть инструментов для
// тел и один фоновый для Space. Система берёт характер по своему номеру (как и лад — см. harmonyOf в Scenarios.cpp)
// и раздаёт инструменты телам со своим сдвигом, так что у двух систем одного характера расклад разный.
namespace
{
struct Pool { const char* bodies[6]; const char* space; };
const Pool kPools[12] {
    { { "o:Felt Keys", "o:Silk Choir", "o:Kalimba Sky", "o:Morning Light", "o:Sky Arp", "o:Glass Harp" },           "o:Angel Air" },       // рассвет
    { { "o:Deep Field", "o:Sub Orbit", "o:Comet Bells", "o:Dark Matter", "o:Halo", "o:Metal Rain" },                "o:Deep Drone" },      // глубина
    { { "o:Pulse Sequence", "o:Pluck Engine", "o:Sub Orbit", "o:Arp Constellation", "o:Dust Hats", "o:Clear Tone" }, "o:Aurora Pad" },      // пульс
    { { "o:Glass Keys", "o:Glass Choir", "o:Star Pluck", "o:Bright Halo", "o:Bell Pattern", "o:Crystal Bloom" },    "o:Bright Halo" },     // стекло
    { { "o:Acid Line", "o:Pulse Core", "o:Click Swarm", "o:Reese Drift", "o:Orbit Kick", "o:Pulse Gate" },          "o:Deep Field" },      // кислота
    { { "o:Deep Marimba", "o:Kalimba Sky", "o:Meteor Toms", "o:Bell Pattern", "o:Shaker Drift", "o:Step Bass" },    "o:Slow Tide" },       // дерево и металл
    { { "o:Mallet Choir", "o:Sky Choir", "o:Clear Tone", "o:Halo", "o:Pure Voice", "o:Comet Bells" },               "o:Silk Choir" },      // хор
    { { "o:Tidal Wobble", "o:Meteor Toms", "o:Mallet Choir", "o:Granular Growl", "o:Snare Field", "o:Glass Choir" }, "o:Solar Wind" },      // ритуал
    { { "o:Nebula Strings", "o:Iron String", "o:Glass Harp", "o:Tape Piano", "o:Grain Bass", "o:Star Pluck" },      "o:Dust Cloud" },      // струны
    { { "o:Tape Piano", "o:Warm Drift", "o:Deep Marimba", "o:Sunrise", "o:Lunar Organ", "o:Felt Keys" },            "o:Sunrise" },         // тепло
    { { "o:Glass Choir", "o:Iron String", "o:Morse", "o:Slow Tide", "o:Radio Dust", "o:Pure Voice" },               "o:Shimmer Fall" },    // холод
    { { "o:Solar Wind", "n:Pulsar", "o:Deep Marimba", "n:Telemetry", "o:Dust Cloud", "o:Kalimba Sky" },             "n:Deep Space Drone" } // шумы космоса
};
}

void ThreeBodyMidiProcessor::soundPalette (tb::Scenario s)
{
    const int i = (int) s;
    const auto& pool = kPools[i % 12];
    std::vector<SoundBank::Choice> list;
    for (const char* b : pool.bodies) list.push_back (sound->find (b));
    sound->setPalette (std::move (list), sound->find (pool.space), i / 12 + i % 5);
}

void ThreeBodyMidiProcessor::soundDefaults (tb::Scenario s)
{
    soundPalette (s);
    sound->ensurePairs (baseSystem);
 #if THREEBODY_FILAMENT
    // настроенные вручную наборы (Gravity swarm, Butterfly II) — зашиты целиком, со всеми ручками
    int size = 0;
    const auto name = "soundset_" + juce::String ((int) s) + "_xml";
    if (const char* data = S3DData::getNamedResource (name.toRawUTF8(), size); data != nullptr && size > 0)
        if (const auto tree = juce::ValueTree::fromXml (juce::String::fromUTF8 (data, size)); tree.isValid())
        {
            sound->loadState (tree);
            return;
        }
 #endif
    sound->applyPalette();
}
#endif

// ── конфиг UI → аудио ────────────────────────────────────────────────────────

void ThreeBodyMidiProcessor::publishConfig()
{
#if THREEBODY_SOUND
    sound->ensurePairs (baseSystem); // синты пар «извлекатель + поле» этой сцены — до того, как их услышит аудио
#endif
    std::uint32_t mask = 0;
    for (int i = 0; i < tb::kMaxBodies; ++i)
        if (config.edits[(size_t) i].mute) mask |= 1u << i;
    muteMask.store (mask, std::memory_order_relaxed);
    // UI → хост: Bitwig видит правку и может её записать. До публикации конфига: иначе аудиопоток на блок наложил
    // бы старые значения параметров на новую сцену (масса стала бы правкой и сбила бы возврат фигуры на период)
    writeHostParams();
    {
        const juce::SpinLock::ScopedLockType lock (pendingLock);
        pendingConfig = config;
    }
    pendingVersion.fetch_add (1, std::memory_order_release);
}

// ── параметры хоста (HostControl.h) ──────────────────────────────────────────

namespace {
// значения параметров, которые соответствуют правкам конфига (без правки — как в сцене)
hostctl::View hostView (const MidiSystemConfig& c, int i)
{
    const auto& e = c.edits[(size_t) i];
    const auto& s = c.scene;
    hostctl::View v;
    const double m0 = s.mass[(size_t) i];
    v.mass = (float) (e.hasMass && m0 > 0 ? e.mass / m0 : 1.0);
    v.rings = (float) (e.hasField ? e.fieldScale : 1.0);
    v.shape = (float) (e.hasOrbit ? (s.orbitRoot[(size_t) i] ? e.orbitShape : e.orbitShape - s.shape0[(size_t) i]) : 0.0);
    v.size = (float) (e.hasOrbit ? e.orbitSize : 1.0);
    v.mute = e.mute;
    v.transpose = e.transpose;
    v.scale = hostctl::scaleToChoice (e.hasScale ? e.scale : s.scale[(size_t) i], mid::defaultScaleIndex);
    const auto& n = e.hasNotes ? e.notes : s.notes[(size_t) i];
    v.root = n.root >= 0 ? n.root : mid::defaultRoot;
    v.octaves = n.octaves; v.shift = n.shift; v.high = n.inverted;
    return v;
}
hostctl::SpaceView spaceView (const MidiSystemConfig& c)
{
    const auto& sp = c.space;
    const auto& n = sp.hasNotes ? sp.notes : c.scene.spaceNotes;
    hostctl::SpaceView v;
    v.mode = (int) c.spaceMode;
    v.over = c.spaceOver;
    v.scale = hostctl::scaleToChoice (sp.hasScale ? sp.scale : c.scene.spaceScale, mid::defaultScaleIndex);
    v.root = n.root >= 0 ? n.root : mid::defaultRoot;
    v.shift = n.shift;
    v.rings = (float) (sp.hasField ? sp.fieldScale : 1.0);
    return v;
}
bool nearlyEqual (float a, float b)   { return std::abs (a - b) <= 1e-5f * std::max (1.0f, std::abs (b)); }
bool nearlyEqualD (double a, double b) { return std::abs (a - b) <= 1e-9 * std::max (1.0, std::abs (b)); }
} // namespace

// config → параметры хоста (UI → хост). Пишется только то, что поменялось в конфиге с прошлой записи (hostLast):
// значения, пришедшие из хоста, обратно не пишутся — иначе правка в UI одного тела сбросила бы чужую автоматизацию.
// Всё целиком — при смене сцены, Reset, загрузке проекта (hostForce).
void ThreeBodyMidiProcessor::writeHostParams()
{
    using namespace hostctl;
    const bool force = hostForce;
    hostForce = false;
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        const auto& P = host.bodyParam[(size_t) i];
        const auto v = i < config.scene.count ? hostView (config, i) : View {};
        auto& w = hostLast[(size_t) i];
        auto put = [&] (int p, bool differs, float value) { if (force || differs) write (P[(size_t) p], value, gestureOpen()); };
        put (Mass, ! nearlyEqual (v.mass, w.mass), v.mass);
        put (Rings, ! nearlyEqual (v.rings, w.rings), v.rings);
        put (Shape, ! nearlyEqual (v.shape, w.shape), v.shape);
        put (Size, ! nearlyEqual (v.size, w.size), v.size);
        put (Mute, v.mute != w.mute, v.mute ? 1.0f : 0.0f);
        put (Transpose, v.transpose != w.transpose, (float) v.transpose);
        if (i < config.scene.count)
        {
            put (Scale, v.scale != w.scale, (float) v.scale);
            put (Root, v.root != w.root, (float) v.root);
            put (Octaves, v.octaves != w.octaves, (float) v.octaves);
            put (Shift, v.shift != w.shift, (float) v.shift);
            put (High, v.high != w.high, v.high ? 1.0f : 0.0f);
        }
        w = v;
    }
    const auto& S = host.spaceParam;
    const auto v = spaceView (config);
    auto& w = hostLastSpace;
    auto put = [&] (int p, bool differs, float value) { if (force || differs) write (S[(size_t) p], value, gestureOpen()); };
    put (SMode, v.mode != w.mode, (float) v.mode);
    put (SOver, v.over != w.over, v.over ? 1.0f : 0.0f);
    put (SScale, v.scale != w.scale, (float) v.scale);
    put (SRoot, v.root != w.root, (float) v.root);
    put (SShift, v.shift != w.shift, (float) v.shift);
    put (SRings, ! nearlyEqual (v.rings, w.rings), v.rings);
    w = v;
}

// Параметры хоста → правки конфига. Правка меняется, только если параметр отличается от того, что показывает конфиг,
// и итоговое значение (с пределами) отличается от уже записанного — иначе конфиг не трогается (точные значения из UI
// и «как в сцене» остаются, упёршееся в предел значение не дёргается каждый блок). Без выделения памяти — зовётся
// и из аудиопотока.
bool ThreeBodyMidiProcessor::overlayHostParams (MidiSystemConfig& c, const hostctl::Refs& h)
{
    using namespace hostctl;
    bool changed = false;
    const auto& s = c.scene;
    for (int i = 0; i < s.count; ++i)
    {
        auto& e = c.edits[(size_t) i];
        const auto v = hostView (c, i);
        const size_t u = (size_t) i;
        const float mass = h.get (i, Mass), rings = h.get (i, Rings), shape = h.get (i, Shape), size = h.get (i, Size);
        if (differs (h.bodyParam[u][Mass], mass, v.mass) && s.mass[u] > 0)
        {
            const double m = s.mass[u] * (double) mass;
            if (! (e.hasMass && nearlyEqualD (m, e.mass))) { e.hasMass = true; e.mass = m; changed = true; }
        }
        if (differs (h.bodyParam[u][Rings], rings, v.rings))
        {
            const double f = juce::jlimit (ThreeBodyMidiProcessor::kFieldScaleMin, ThreeBodyMidiProcessor::kFieldScaleMax, (double) rings);
            if (! (e.hasField && nearlyEqualD (f, e.fieldScale))) { e.hasField = true; e.fieldScale = f; changed = true; }
        }
        if (differs (h.bodyParam[u][Shape], shape, v.shape) || differs (h.bodyParam[u][Size], size, v.size))
        {
            const double sh = s.orbitRoot[u] ? juce::jlimit (-0.5, 0.5, (double) shape)
                                             : juce::jlimit (0.0, tb::kOrbitShapeMax, s.shape0[u] + (double) shape);
            const double sz = juce::jlimit (tb::kOrbitSizeMin, tb::kOrbitSizeMax, (double) size);
            if (! (e.hasOrbit && nearlyEqualD (sh, e.orbitShape) && nearlyEqualD (sz, e.orbitSize)))
            { e.hasOrbit = true; e.orbitShape = sh; e.orbitSize = sz; changed = true; }
        }
        const bool mute = h.get (i, Mute) > 0.5f;
        if (mute != e.mute) { e.mute = mute; changed = true; }
        const int transpose = juce::jlimit (-kTransposeMax, kTransposeMax, juce::roundToInt (h.get (i, Transpose)));
        if (transpose != e.transpose) { e.transpose = transpose; changed = true; }
        const int scale = juce::roundToInt (h.get (i, Scale));
        if (scale != v.scale) { e.hasScale = true; e.scale = choiceToScale (scale); changed = true; }
        const int root = juce::jlimit (0, 127, juce::roundToInt (h.get (i, Root))),
                  octaves = juce::jlimit (1, 4, juce::roundToInt (h.get (i, Octaves))),
                  shift = juce::jlimit (-2, 2, juce::roundToInt (h.get (i, Shift)));
        const bool high = h.get (i, High) > 0.5f;
        if (root != v.root || octaves != v.octaves || shift != v.shift || high != v.high)
        {
            if (! e.hasNotes) { e.notes = s.notes[u]; e.hasNotes = true; }
            e.notes.root = root; e.notes.octaves = octaves; e.notes.shift = shift; e.notes.inverted = high;
            changed = true;
        }
    }
    // Space
    {
        auto& sp = c.space;
        const auto v = spaceView (c);
        const int mode = juce::jlimit (0, 2, juce::roundToInt (h.getSpace (SMode)));
        if (mode != v.mode) { c.spaceMode = (tb::SpaceMode) mode; changed = true; }
        const bool over = h.getSpace (SOver) > 0.5f;
        if (over != v.over) { c.spaceOver = over; changed = true; }
        const int scale = juce::roundToInt (h.getSpace (SScale));
        if (scale != v.scale) { sp.hasScale = true; sp.scale = choiceToScale (scale); changed = true; }
        const int root = juce::jlimit (0, 127, juce::roundToInt (h.getSpace (SRoot))),
                  shift = juce::jlimit (-2, 2, juce::roundToInt (h.getSpace (SShift)));
        if (root != v.root || shift != v.shift)
        {
            if (! sp.hasNotes) { sp.notes = s.spaceNotes; sp.hasNotes = true; }
            sp.notes.root = root; sp.notes.shift = shift;
            changed = true;
        }
        const float rings = h.getSpace (SRings);
        if (differs (h.spaceParam[SRings], rings, v.rings))
        {
            const double f = juce::jlimit (ThreeBodyMidiProcessor::kFieldScaleMin, ThreeBodyMidiProcessor::kFieldScaleMax, (double) rings);
            if (! (sp.hasField && nearlyEqualD (f, sp.fieldScale))) { sp.hasField = true; sp.fieldScale = f; changed = true; }
        }
    }
    return changed;
}

void ThreeBodyMidiProcessor::beginUiGesture() { uiGesture = true; }

void ThreeBodyMidiProcessor::endUiGesture()
{
    uiGesture = false;
    for (auto* p : gestureParams) p->endChangeGesture();
    gestureParams.clear();
}

void ThreeBodyMidiProcessor::syncHostParams()
{
    auto c = config;
    if (overlayHostParams (c, host))
    {
        config.edits = c.edits;
        config.space = c.space;
        config.spaceMode = c.spaceMode;
        config.spaceOver = c.spaceOver;
        rebuildBaseSystem();
        // эти значения пришли из хоста — обратно в параметры их не писать (хост мог уже сдвинуть их дальше)
        for (int i = 0; i < tb::kMaxBodies; ++i)
            hostLast[(size_t) i] = i < config.scene.count ? hostView (config, i) : hostctl::View {};
        hostLastSpace = spaceView (config);
        publishConfig();
        hostUiDirty = true;
    }
    // карточки — не чаще 5 раз в секунду: под модуляцией хоста их не пересобирать каждый кадр
    const auto now = juce::Time::getMillisecondCounter();
    if (hostUiDirty && now - hostUiSent >= 200)
    {
        hostUiDirty = false;
        hostUiSent = now;
        sendChangeMessage();
    }
}

MidiSystemConfig::Base ThreeBodyMidiProcessor::loadBase (tb::Scenario s)
{
    MidiSystemConfig::Base b;
    if (const auto* sv = celestial::Visuals::get().find ((int) s))
    {
        for (size_t i = 0; i < sv->bodies.size() && i < (size_t) tb::kMaxBodies; ++i)
        {
            const auto& v = sv->bodies[i];
            b.field[i] = juce::jmax (0.01, (double) v.field);
            b.orbitSize[i] = juce::jmax (0.01, (double) v.orbitSize);
            b.orbitShape[i] = v.orbitShape < 0 ? -1.0 : juce::jlimit (0.0, tb::kOrbitShapeMax, (double) v.orbitShape);
        }
        b.space = juce::jmax (0.01, (double) sv->space);
    }
    return b;
}

void ThreeBodyMidiProcessor::sceneBaseChanged()
{
    config.base = loadBase (config.scenario);
    ++config.baseId;
    rebuildBaseSystem();
    hostForce = true;
    publishConfig();
    sendChangeMessage(); // карточки — от новых опор
}

double ThreeBodyMidiProcessor::fieldKnob (int i) const
{
    if (i == kSpace) return config.space.hasField ? config.space.fieldScale : 1.0;
    if (i < 0 || i >= tb::kMaxBodies) return 1.0;
    const auto& e = config.edits[(size_t) i];
    return e.hasField ? e.fieldScale : 1.0;
}

double ThreeBodyMidiProcessor::orbitShape0 (int i) const
{
    if (i < 0 || i >= baseSystem.count) return 0;
    const double b = config.base.orbitShape[(size_t) i];
    return juce::jlimit (0.0, tb::kOrbitShapeMax, b >= 0 ? b : tb::measureOrbit (baseSystem, i).e);
}

void ThreeBodyMidiProcessor::rebuildBaseSystem()
{
    config.base = loadBase (config.scenario);
    baseSystem = tb::buildScenario (config.scenario, config.randomize, config.seed, true);
    for (int i = 0; i < tb::kMaxBodies; ++i)
        scenarioRoles[(size_t) i] = i < baseSystem.count ? baseSystem[i].role : tb::Role::Carrier; // до правок ролей
    {
        // сцена без правок — опора параметров хоста; имена тел — в имена параметров
        auto& sc = config.scene;
        sc = {};
        sc.count = baseSystem.count;
        bool renamed = false;
        for (int i = 0; i < tb::kMaxBodies; ++i)
        {
            const bool here = i < baseSystem.count;
            renamed = hostNames.set (i, here ? juce::String (baseSystem[i].name) : juce::String()) || renamed;
            if (! here) continue;
            const auto& b = baseSystem[i];
            sc.mass[(size_t) i] = b.mass;
            sc.orbitRoot[(size_t) i] = b.orbitRoot;
            sc.scale[(size_t) i] = b.scale;
            sc.notes[(size_t) i] = b.notes;
            const double b0 = config.base.orbitShape[(size_t) i];
            sc.shape0[(size_t) i] = juce::jlimit (0.0, tb::kOrbitShapeMax, b0 >= 0 ? b0 : tb::measureOrbit (baseSystem, i).e);
        }
        sc.spaceScale = baseSystem.space.scale;
        sc.spaceNotes = baseSystem.space.notes;
        if (renamed) updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
    }
    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        auto& b = baseSystem[i];
        if (e.hasMass)  b.mass = e.mass;
        if (e.hasRole)  b.role = e.role;
        if (e.hasScale) b.scale = e.scale;
        b.fieldScale = config.base.field[(size_t) i] * (e.hasField ? e.fieldScale : 1.0);
        if (e.hasNotes) b.notes = e.notes;
        b.splitChannels = e.split;
        b.transpose = e.transpose;
        for (int q = 0; q < tb::kMaxBodies; ++q) b.transposeBy[q] = e.transposeBy[(size_t) q];
    }
    baseSystem.spaceMode = config.spaceMode;
    baseSystem.spaceOver = config.spaceOver;
    if (config.space.hasScale) baseSystem.space.scale = config.space.scale;
    baseSystem.space.fieldScale = config.base.space * (config.space.hasField ? config.space.fieldScale : 1.0);
    if (config.space.hasNotes) baseSystem.space.notes = config.space.notes;
    std::snprintf (baseSystem.space.name, sizeof (baseSystem.space.name), "Space");
}

void ThreeBodyMidiProcessor::frameScene (tb::Scenario s)
{
    auto view = getViewState();
    view.setProperty ("selected", -1, nullptr);                                                 // выделено — самое тяжёлое
    // камера — чтобы вся система была в кадре
    auto sys = tb::buildScenario (s, false, 1, true);
    const auto base = loadBase (s);
    for (int i = 0; i < sys.count; ++i) sys[i].fieldScale = base.field[(size_t) i];
    tb::fitOctaveFields (sys);
    double extent = 0;
    for (int i = 0; i < sys.count; ++i)
        extent = std::max (extent, sys[i].position.length() + tb::octaveFieldRadius (sys[i]));
    view.setProperty ("camRadius", juce::jlimit (15.0, 400.0, 1.9 * extent), nullptr);
}

void ThreeBodyMidiProcessor::loadScenario (tb::Scenario s, bool randomize)
{
    if (s != config.scenario) // другие тела — Mute сбрасывается
    {
        for (auto& e : config.edits) { e.mute = false; e.split = false; e.transpose = 0; e.transposeBy.fill (0); }
#if THREEBODY_SOUND
        // у каждой системы — свой набор синтов: уходя, запомнить; придя — вернуть. Систему, где ещё не были,
        // открываем с тем набором, что звучит сейчас (дальше она живёт своей жизнью).
        soundSets[(int) config.scenario] = sound->saveState();
        soundPalette (s); // новые пары этой системы родятся уже с её синтами
#endif
        frameScene (s);
    }
    const bool changed = s != config.scenario;
    config.scenario = s;
    config.randomize = randomize;
    resetSystem();
#if THREEBODY_SOUND
    if (changed)
    {
        // у каждой системы — свой набор синтов: были здесь раньше — вернуть как оставили; впервые — набор системы
        if (const auto it = soundSets.find ((int) s); it != soundSets.end()) { sound->ensurePairs (baseSystem); sound->loadState (it->second); }
        else soundDefaults (s);
    }
#endif
}

void ThreeBodyMidiProcessor::resetSystem()
{
    if (config.randomize)
        config.seed = config.seed * 1664525u + 1013904223u;
    // Reset сбрасывает правки тел, но Mute и Split сохраняет (как модули в Pad; разводка в DAW не едет)
    std::array<bool, tb::kMaxBodies> mutes {}, splits {};
    std::array<int, tb::kMaxBodies> transposes {};
    std::array<std::array<std::int8_t, tb::kMaxBodies>, tb::kMaxBodies> transposesBy {};
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        mutes[(size_t) i] = config.edits[(size_t) i].mute;
        splits[(size_t) i] = config.edits[(size_t) i].split;
        transposes[(size_t) i] = config.edits[(size_t) i].transpose;
        transposesBy[(size_t) i] = config.edits[(size_t) i].transposeBy;
    }
    config.edits = {};
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        config.edits[(size_t) i].mute = mutes[(size_t) i];
        config.edits[(size_t) i].split = splits[(size_t) i];
        config.edits[(size_t) i].transpose = transposes[(size_t) i];
        config.edits[(size_t) i].transposeBy = transposesBy[(size_t) i];
    }
    ++config.rebuildId;
    hostForce = true; // параметры хоста — «как в сцене» (Mute и транспонирование — как остались)
    rebuildBaseSystem();
    publishConfig();
    sendChangeMessage();
}

void ThreeBodyMidiProcessor::restartSystem()
{
    // только движение: тела — на стартовые места и скорости сцены, правки (масса, орбиты, ноты, Space) — при них же
    if (config.randomize)
        config.seed = config.seed * 1664525u + 1013904223u;
    ++config.rebuildId;
    rebuildBaseSystem();
    publishConfig();
    sendChangeMessage();
}

void ThreeBodyMidiProcessor::resetAll()
{
    // всё, кроме выбора сцены и двух выключателей — Play/Pause и встроенного звука (иначе сброс глушит дорожку): правки тел вместе с Mute, Split, Transpose; Space; синты — набор сцены
    // (и у других сцен тоже); общие ручки — по умолчанию; вид — кольца, камера, выделение
    config.edits = {};
    config.space = {};
    config.spaceMode = tb::SpaceMode::Off;
    config.spaceOver = false;
    for (const char* id : { mid::timeSpeed, mid::outMode, mid::soundVolume })
        if (auto* p = apvts.getParameter (id); p != nullptr && std::abs (p->getValue() - p->getDefaultValue()) > 1e-6f)
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->getDefaultValue());
            p->endChangeGesture();
        }
    auto view = getViewState();
    view.setProperty ("rings", true, nullptr);
    view.setProperty ("advanced", false, nullptr);
    frameScene (config.scenario);
    ++config.rebuildId;
    hostForce = true; // параметры тел в DAW — «как в сцене»
    rebuildBaseSystem();
#if THREEBODY_SOUND
    soundSets.clear();
    soundPalette (config.scenario);
    sound->factoryReset();
    soundDefaults (config.scenario);
#endif
    publishConfig();
    sendChangeMessage();
}

void ThreeBodyMidiProcessor::setBodyMass (int i, double m)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasMass = true; e.mass = m;
    baseSystem[i].mass = m;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodySpeed (int i, double v)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasSpeed = true; e.speed = v;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyRole (int i, tb::Role r)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasRole = true; e.role = r;
    baseSystem[i].role = r;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyScale (int i, int scale)
{
    if (i != kSpace && (i < 0 || i >= baseSystem.count)) return;
    auto& e = i == kSpace ? config.space : config.edits[(size_t) i];
    e.hasScale = true; e.scale = scale;
    (i == kSpace ? baseSystem.space : baseSystem[i]).scale = scale;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyNotes (int i, const tb::FieldNotes& n)
{
    if (i != kSpace && (i < 0 || i >= baseSystem.count)) return;
    auto& e = i == kSpace ? config.space : config.edits[(size_t) i];
    e.hasNotes = true;
    e.notes = n;
    e.notes.octaves = juce::jlimit (1, 4, n.octaves);
    e.notes.shift = juce::jlimit (-2, 2, n.shift);
    e.notes.root = n.root < 0 ? -1 : juce::jlimit (0, 127, n.root);
    for (auto& c : e.notes.curve) c = juce::jlimit (0.0f, 1.0f, c);
    e.notes.chordMask = (std::uint16_t) (n.chordMask & 0xfff);
    if (e.notes.chordMask == 0) e.notes.chordMask = 1;
    (i == kSpace ? baseSystem.space : baseSystem[i]).notes = e.notes;
    publishConfig();
}

void ThreeBodyMidiProcessor::setSpaceMode (tb::SpaceMode m)
{
    config.spaceMode = m;
    baseSystem.spaceMode = m;
    publishConfig();
}

void ThreeBodyMidiProcessor::setSpaceOver (bool over)
{
    config.spaceOver = over;
    baseSystem.spaceOver = over;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyTranspose (int i, int semis, int carrier)
{
    if (i < 0 || i >= baseSystem.count) return;
    semis = juce::jlimit (-36, 36, semis);
    if (carrier >= 0 && carrier < tb::kMaxBodies)
    {
        config.edits[(size_t) i].transposeBy[(size_t) carrier] = (std::int8_t) semis;
        baseSystem[i].transposeBy[carrier] = (std::int8_t) semis;
    }
    else
    {
        config.edits[(size_t) i].transpose = semis;
        baseSystem[i].transpose = semis;
    }
    publishConfig();
}

void ThreeBodyMidiProcessor::clearCarrierTranspose (int i)
{
    if (i < 0 || i >= baseSystem.count) return;
    config.edits[(size_t) i].transposeBy.fill (0);
    for (auto& t : baseSystem[i].transposeBy) t = 0;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodySplit (int i, bool split)
{
    if (i < 0 || i >= baseSystem.count) return;
    if (split && ! canSplit (i)) return; // не влезает в 16 каналов
    config.edits[(size_t) i].split = split;
    baseSystem[i].splitChannels = split;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyFieldScale (int i, double scale)
{
    if (i != kSpace && (i < 0 || i >= baseSystem.count)) return;
    auto& e = i == kSpace ? config.space : config.edits[(size_t) i];
    e.hasField = true; e.fieldScale = juce::jlimit (kFieldScaleMin, kFieldScaleMax, scale);
    (i == kSpace ? baseSystem.space : baseSystem[i]).fieldScale
        = (i == kSpace ? config.base.space : config.base.field[(size_t) i]) * e.fieldScale;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyOrbit (int i, double shape, double size)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasOrbit = true;
    e.orbitShape = baseSystem[i].orbitRoot ? juce::jlimit (-0.5, 0.5, shape) : juce::jlimit (0.0, tb::kOrbitShapeMax, shape);
    e.orbitSize = juce::jlimit (tb::kOrbitSizeMin, tb::kOrbitSizeMax, size);
    publishConfig();
}

tb::OrbitShape ThreeBodyMidiProcessor::nominalOrbit (int i) const
{
    if (i < 0 || i >= baseSystem.count) return {};
    return tb::measureOrbit (baseSystem, i);
}

int ThreeBodyMidiProcessor::selectedBody()
{
    const int sel = getViewState().getProperty ("selected", -1);
    if (sel == kSpace || (sel >= 0 && sel < baseSystem.count)) return sel;
    int best = 0;
    for (int i = 1; i < baseSystem.count; ++i)
        if (baseSystem[i].mass > baseSystem[best].mass) best = i;
    return best;
}

void ThreeBodyMidiProcessor::selectBody (int i)
{
    getViewState().setProperty ("selected", i == kSpace ? kSpace : juce::jlimit (-1, baseSystem.count - 1, i), nullptr);
}

bool ThreeBodyMidiProcessor::hasOrbitKnobs() const
{
    for (int i = 0; i < baseSystem.count; ++i)
        if (tb::measureOrbit (baseSystem, i).valid || baseSystem[i].orbitRoot) return true;
    return false;
}

void ThreeBodyMidiProcessor::setBodyMute (int i, bool mute)
{
    if (i < 0 || i >= tb::kMaxBodies) return;
    config.edits[(size_t) i].mute = mute;
    publishConfig();
}

void ThreeBodyMidiProcessor::buildSystem (const MidiSystemConfig& c)
{
    sim.setSystem (tb::buildScenario (c.scenario, c.randomize, c.seed, true));
    auto& sys = sim.system();
    for (int i = 0; i < sys.count; ++i)
    {
        const auto& e = c.edits[(size_t) i];
        if (e.hasMass)  sys[i].mass = juce::jmax (1e-6, e.mass);
        if (e.hasRole)  sys[i].role = e.role;
        if (e.hasScale) sys[i].scale = e.scale;
        sys[i].fieldScale = c.base.field[(size_t) i] * (e.hasField ? e.fieldScale : 1.0);
        if (e.hasNotes) sys[i].notes = e.notes;
        sys[i].splitChannels = e.split;
        sys[i].transpose = e.transpose;
        for (int q = 0; q < tb::kMaxBodies; ++q) sys[i].transposeBy[q] = e.transposeBy[(size_t) q];
    }
    tb::fitOctaveFields (sys);
    tb::fitSpaceField (sys);
    applySpace (c);
    sim.recomputeAccelerations();
    for (int i = 0; i < sys.count; ++i)
    {
        if (c.edits[(size_t) i].hasSpeed)
            sim.setSpeed (i, juce::jmax (0.0, c.edits[(size_t) i].speed));
        if (c.edits[(size_t) i].hasMass || c.edits[(size_t) i].hasSpeed)
            sim.disableLoop(); // фигура уже не та — пусть живёт своей жизнью
    }
    orbits.reset (sys);      // номинальные орбиты — от собранной системы
    turnSum = {}; turnHas = {};
    applyOrbitKnobs (c);     // ручки не по умолчанию — сразу переход к ним
    stepAccumulator = 0;
    energy0 = sim.totalEnergy();
    ++generation;
}

// Применить новый конфиг: пересборка — только если сменился сценарий или был
// Reset; иначе — только изменившиеся правки (тела летят дальше).
void ThreeBodyMidiProcessor::applyConfig (const MidiSystemConfig& c, juce::MidiBuffer& midi, int sampleOffset)
{
    const bool rebuild = ! built || c.rebuildId != applied.rebuildId || c.scenario != applied.scenario
                      || c.randomize != applied.randomize || c.seed != applied.seed || c.baseId != applied.baseId;
    if (rebuild)
    {
        events.clear();
        voices.allNotesOff (events);
        flush (midi, sampleOffset);
#if THREEBODY_SOUND
        sound->resetAll(); // новая система: ноты отпускаются (хвосты доигрывают), физика тел — с нуля
#endif
        buildSystem (c);
        built = true;
        applied = c;
        return;
    }

    auto& sys = sim.system();
    bool energyChanged = false, refitFields = false;
    for (int i = 0; i < sys.count; ++i)
    {
        const auto& e = c.edits[(size_t) i];
        const auto& a = applied.edits[(size_t) i];
        if (e.hasMass && (! a.hasMass || differs (e.mass, a.mass)))
        {
            sys[i].mass = juce::jmax (1e-6, e.mass);
            sim.recomputeAccelerations();
            sim.disableLoop();
            energyChanged = true;
        }
        if (e.hasSpeed && (! a.hasSpeed || differs (e.speed, a.speed)))
        {
            sim.setSpeed (i, juce::jmax (0.0, e.speed));
            sim.disableLoop();
            energyChanged = true;
        }
        if (e.hasRole && (! a.hasRole || e.role != a.role))
        {
            sys[i].role = e.role;
            refitFields = true;
        }
        if (e.hasScale && (! a.hasScale || e.scale != a.scale))
            sys[i].scale = e.scale;
        if (e.hasField && (! a.hasField || differs (e.fieldScale, a.fieldScale)))
            sys[i].fieldScale = c.base.field[(size_t) i] * e.fieldScale;
        if (e.hasNotes) sys[i].notes = e.notes; // ноты — без физики, просто взять
        if (e.hasOrbit && (! a.hasOrbit || differs (e.orbitShape, a.orbitShape) || differs (e.orbitSize, a.orbitSize)))
            sim.disableLoop(); // ручки орбиты увели тело с периодической траектории — пусть живёт своей жизнью
        sys[i].transpose = e.transpose;
        for (int q = 0; q < tb::kMaxBodies; ++q) sys[i].transposeBy[q] = e.transposeBy[(size_t) q];
        sys[i].splitChannels = e.split;          // раскладку каналов MidiVoices пересчитает сам
    }
    applySpace (c);
    if (energyChanged)
        energy0 = sim.totalEnergy();
    if (refitFields)
        tb::fitOctaveFields (sys), tb::fitSpaceField (sys); // роли сменились — поля по текущим положениям
    applied = c;
}

// Ручки орбит: своя у тела + у центрального тела (для орбит вокруг него). Переход начинается, только если цель изменилась.
void ThreeBodyMidiProcessor::applyOrbitKnobs (const MidiSystemConfig& c)
{
    const auto& sys = sim.system();
    for (int i = 0; i < sys.count; ++i)
    {
        if (! orbits.controllable (i)) continue;
        const auto& e = c.edits[(size_t) i];
        const double base0 = c.base.orbitShape[(size_t) i];
        double shape = e.hasOrbit ? e.orbitShape : (base0 >= 0 ? base0 : orbits.nominalOrbit (i).e);
        double size = (e.hasOrbit ? e.orbitSize : 1.0) * c.base.orbitSize[(size_t) i];
        // ручки центрального тела — сдвиг для орбит вокруг него
        for (int r = 0; r < sys.count; ++r)
            if (sys[r].orbitRoot && c.edits[(size_t) r].hasOrbit && (sys[i].orbitAround & (1u << r)))
            {
                shape += c.edits[(size_t) r].orbitShape;
                size *= c.edits[(size_t) r].orbitSize;
            }
        orbits.setKnobs (sys, i, shape, size);
    }
}

// Поворот тел для хвостов: у тела с центром орбиты — угол вокруг центра; в классических
// сценариях (хвост без своей длины) — поворот направления скорости. Фигуры — по времени.
void ThreeBodyMidiProcessor::trackTurns()
{
    const auto& sys = sim.system();
    for (int i = 0; i < sys.count; ++i)
    {
        const auto& b = sys[i];
        double x = 0, z = 0;
        bool ok = false;
        if (b.orbitAround != 0)
        {
            double m = 0, cx = 0, cz = 0;
            for (int j = 0; j < sys.count; ++j)
                if (j != i && (b.orbitAround & (1u << j))) { m += sys[j].mass; cx += sys[j].position.x * sys[j].mass; cz += sys[j].position.z * sys[j].mass; }
            if (m > 0) { x = b.position.x - cx / m; z = b.position.z - cz / m; ok = true; }
        }
        else if (sys.trailTime <= 0 && ! b.pinned)
        {
            x = b.velocity.x; z = b.velocity.z; ok = true;
        }
        if (! ok || x * x + z * z < 1e-18) continue;
        const double ang = std::atan2 (z, x);
        const size_t u = (size_t) i;
        if (turnHas[u])
        {
            double d = ang - turnLast[u];
            while (d > juce::MathConstants<double>::pi) d -= juce::MathConstants<double>::twoPi;
            while (d < -juce::MathConstants<double>::pi) d += juce::MathConstants<double>::twoPi;
            turnSum[u] += std::abs (d);
        }
        turnLast[u] = ang;
        turnHas[u] = true;
    }
}

// Space: режим, поверх полей, лад, ноты, аккорд, размер колец.
void ThreeBodyMidiProcessor::applySpace (const MidiSystemConfig& c)
{
    auto& sys = sim.system();
    sys.spaceMode = c.spaceMode;
    sys.spaceOver = c.spaceOver;
    if (c.space.hasScale) sys.space.scale = c.space.scale;
    sys.space.fieldScale = c.base.space * (c.space.hasField ? c.space.fieldScale : 1.0);
    if (c.space.hasNotes) sys.space.notes = c.space.notes;
}

// ── аудио ────────────────────────────────────────────────────────────────────

tb::MidiVoiceParams ThreeBodyMidiProcessor::readParams() const
{
    tb::MidiVoiceParams p;
    p.root = mid::defaultRoot;
    p.defaultScale = mid::defaultScaleIndex;
    // Всё, что должно стоять в одном положении, чтобы вообще работало, — зашито:
    // кольцо = нота, подтяжка бендом ±1 (RPN шлём сами), без CC.
    p.bandScale = 1.0;
    p.fieldRadius = 40.0;
    p.snap = 0.0;
    p.glideSeconds = 0.02; // только убрать «лесенку» бенда; темп движения задаёт Time speed
    p.bendRange = kBendRange;
    p.mode = outputMode();
    p.outside = tb::OutsideMode::NoteOff; // вне полей — только Space (общий), своей ноты космоса у тела нет
    p.voidNote = -1;
    p.velocity = 100;
    p.ccProximity = 0;
    p.ccSpeed = 0;
    p.octave = true; // любая конструкция — в одной октаве от Root
    p.muteMask = muteMask.load (std::memory_order_relaxed);
#if THREEBODY_SOUND
    p.soundEvents = soundOn; // ноты и подтяжки на каждую пару тело + поле — для синтов полей
#endif
    return p;
}

void ThreeBodyMidiProcessor::flush (juce::MidiBuffer& midi, int sampleOffset)
{
    for (int i = 0; i < events.count; ++i)
    {
        const auto& e = events.events[i];
        if (! e.midi)
        {
#if THREEBODY_SOUND
            if (soundOn) { sound->event (e, kBendRange); if (e.type == tb::MidiEvent::NoteOn) soundNotes.fetch_add (1, std::memory_order_relaxed); } // встроенный звук: нота — в синт пары «тело + поле»
#endif
            continue;
        }
        const int ch = e.channel;
        switch (e.type)
        {
            case tb::MidiEvent::NoteOn:
                midi.addEvent (juce::MidiMessage::noteOn (ch, e.data1, (juce::uint8) e.data2), sampleOffset); break;
            case tb::MidiEvent::NoteOff:
                midi.addEvent (juce::MidiMessage::noteOff (ch, e.data1), sampleOffset); break;
            case tb::MidiEvent::PitchBend:
                midi.addEvent (juce::MidiMessage::pitchWheel (ch, e.data1), sampleOffset); break;
            case tb::MidiEvent::Controller:
                midi.addEvent (juce::MidiMessage::controllerEvent (ch, e.data1, e.data2), sampleOffset); break;
        }
    }
    events.clear();
}

void ThreeBodyMidiProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) THREEBODY_AUDIO_THREAD
{
    buffer.clear();
    midi.clear();
    midi.ensureSize (kMidiReserveBytes);
    if (! bypassedOff)
    {
        events.clear();
        voices.allNotesOff (events);
        flush (midi, 0);
#if THREEBODY_SOUND
        sound->allNotesOff();
#endif
        bypassedOff = true;
    }
}

void ThreeBodyMidiProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) THREEBODY_AUDIO_THREAD
{
#if THREEBODY_LICENSING
    // без лицензии — как в bypass: тишина, на выходе только note-off звучащих нот
    if (! license->isUsable())
    {
        processBlockBypassed (buffer, midi);
        return;
    }
#endif
    juce::ScopedNoDenormals noDenormals;
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (loadMeasurer, buffer.getNumSamples());
    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    midi.clear(); // входящие ноты не пропускаем — на выходе только тела
    midi.ensureSize (kMidiReserveBytes);
    bypassedOff = false;
    if (releasedOff.exchange (false, std::memory_order_acq_rel))
    {
        events.clear();
        voices.allNotesOff (events);
        flush (midi, 0);
#if THREEBODY_SOUND
        sound->allNotesOff();
#endif
    }
#if THREEBODY_SOUND
    {
        const bool want = pSound->load() > 0.5f;
        if (soundOn && ! want) sound->allNotesOff(); // выключили — ноты отпускаются, хвосты доигрывают
        if (! soundOn && want && built)
        {
            // включили на лету: звучащие ноты инструменты не слышали — перезапустить их (как Play после Stop),
            // физику тел — с нуля (анализатор на выключенном звуке не шёл)
            sound->resetAll();
            events.clear();
            voices.allNotesOff (events);
            flush (midi, 0);
        }
        soundOn = want;
    }
#endif

    // свежий конфиг из UI; поверх — параметры хоста (автоматизация, модуляция; HostControl.h). Применяется
    // только разница — тела летят дальше
    hostScratch = applied;
    const auto version = pendingVersion.load (std::memory_order_acquire);
    if (version != appliedVersion)
    {
        const juce::SpinLock::ScopedTryLockType lock (pendingLock);
        if (lock.isLocked())
        {
            hostScratch = pendingConfig;
            appliedVersion = version;
        }
    }
    const bool hostChanged = overlayHostParams (hostScratch, host);
    if (! built || hostChanged || appliedVersion != hostAppliedVersion)
    {
        applyConfig (hostScratch, midi, 0);
        hostAppliedVersion = appliedVersion;
    }

    applyOrbitKnobs (applied);
    auto vp = readParams();
    {
        std::uint32_t mask = 0; // Mute — из применённого конфига (его могли переключить параметры хоста)
        for (int i = 0; i < tb::kMaxBodies; ++i)
            if (applied.edits[(size_t) i].mute) mask |= 1u << i;
        vp.muteMask = mask;
    }

    // Транспорт хоста: Stop — тела замирают и ноты гаснут, Play — летят дальше с того
    // же места. Без транспорта (Standalone) — только своя кнопка Play.
    // У Standalone транспорта нет, но JUCE подставляет свой play head — он всегда «стоит»: его не слушаем.
    // Хост без транспорта (pedalboard, простые VST3-хосты) шлёт пустой ProcessContext, и JUCE отдаёт «не играет»
    // без темпа. Любая DAW темп передаёт всегда — нет темпа, значит транспорта нет: играем по своей кнопке.
    bool hostPlaying = true;
    if (wrapperType != wrapperType_Standalone)
        if (auto* ph = getPlayHead())
            if (const auto pos = ph->getPosition())
                hostPlaying = pos->getIsPlaying() || ! pos->getBpm().hasValue();
#if THREEBODY_SOUND
    // кадр физики — раз в блок, всем инструментам; на паузе голоса держат последнее состояние
    if ((soundOn || soundGain > 1e-4f) // выключен и затих — синты не считаются вовсе
        && sound->beginBlock (sim.system(), ! hostPlaying || pRun->load() < 0.5f, numSamples / sampleRate) && soundOn)
    {
        // у поля сменили синт: новый должен услышать звучащие ноты — перезапустить их
        events.clear();
        voices.allNotesOff (events);
        flush (midi, 0);
    }
#endif
    if (! hostPlaying)
    {
        if (! hostStoppedOff)
        {
            events.clear();
            voices.allNotesOff (events);
            flush (midi, 0);
#if THREEBODY_SOUND
            sound->allNotesOff();
#endif
            hostStoppedOff = true;
        }
#if THREEBODY_SOUND
        soundRender (buffer, 0, numSamples); // хвосты доигрывают
#endif
        publishSnapshot (numSamples);
        return;
    }
    hostStoppedOff = false;

    const double stepsPerSample = (pRun->load() > 0.5f ? 1.0 : 0.0)
                                * tb::SimConstants::stepsPerSecond * pTimeSpeed->load() / sampleRate;

    for (int start = 0; start < numSamples; start += kChunk)
    {
        const int n = juce::jmin (kChunk, numSamples - start);

        stepAccumulator += stepsPerSample * n;
        int steps = (int) stepAccumulator;
        if (steps > kMaxStepsPerChunk) { steps = kMaxStepsPerChunk; stepAccumulator = 0; }
        else stepAccumulator -= steps;
        for (int s = 0; s < steps; ++s)
            sim.step (tb::SimConstants::dt);
        // переход орбит — по времени симуляции: на паузе стоит, на ×20 идёт так же по витку
        if (steps > 0 && orbits.update (sim.system(), steps * tb::SimConstants::dt * sim.system().timeScale))
            energy0 = sim.totalEnergy(); // энергию поменяли ручкой, а не ошибкой интегратора
        if (steps > 0) trackTurns();

        // на паузе ноты держатся на тех высотах, где тела замерли
        events.clear();
        voices.update (sim.system(), vp, n / sampleRate, events);
        flush (midi, start);
#if THREEBODY_SOUND
        soundRender (buffer, start, n);
#endif
    }

    publishSnapshot (numSamples);
}

#if THREEBODY_SOUND
void ThreeBodyMidiProcessor::soundRender (juce::AudioBuffer<float>& buffer, int start, int n)
{
    // громкость — плавно (за ~10 мс), без щелчков от ручки
    const float target = soundOn ? juce::Decibels::decibelsToGain (pSoundVolume->load(), -36.0f) : 0.0f;
    soundGain += (target - soundGain) * juce::jmin (1.0f, (float) n / (float) (0.01 * sampleRate));
    if (! soundOn && soundGain < 1e-4f) return; // выключен и затих — не считать
    // пауза: звук плавно затухает (~0.4 с) и синты замирают; Play — так же плавно возвращается с того же места
    const bool paused = pRun->load() < 0.5f;
    pauseGain += ((paused ? 0.0f : 1.0f) - pauseGain) * juce::jmin (1.0f, (float) n / (float) (0.12 * sampleRate));
    if (paused && pauseGain < 1e-3f) { pauseGain = 0.0f; return; }
    float* l = buffer.getWritePointer (0, start);
    float* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, start) : nullptr;
    sound->renderAdd (l, r, n, soundGain * pauseGain);
    // сумма инструментов — мягкий потолок: до 0.9 без изменений, выше — плавно к 1 (каждый инструмент
    // ограничен сам, а вместе несколько громких тел перегрузили бы выход)
    auto limit = [] (float* x, int m)
    {
        for (int k = 0; k < m; ++k)
        {
            const float a = std::abs (x[k]);
            if (a > 0.9f) x[k] = std::copysign (0.9f + 0.1f * std::tanh ((a - 0.9f) / 0.1f), x[k]);
        }
    };
    limit (l, n);
    if (r != nullptr) limit (r, n);
    float pk = soundPeakHold.load (std::memory_order_relaxed);
    for (int k = 0; k < n; ++k) pk = std::max (pk, std::abs (l[k]));
    soundPeakHold.store (pk, std::memory_order_relaxed);
}
#endif

void ThreeBodyMidiProcessor::publishSnapshot (int numSamples)
{
    if ((energyCountdown -= numSamples) <= 0)
    {
        energyCountdown = (int) (sampleRate * 0.05);
        lastDrift = std::abs (energy0) > 0 ? (sim.totalEnergy() - energy0) / std::abs (energy0) * 100.0 : 0.0;
    }

    const juce::SpinLock::ScopedTryLockType lock (snapshotLock);
    if (! lock.isLocked())
        return;

    const auto& sys = sim.system();
    tb::MusicParams mp;
    mp.defaultScale = mid::defaultScaleIndex;

    snapshot.generation = generation;
    snapshot.count = sys.count;
    for (int i = 0; i < sys.count; ++i)
    {
        auto& b = snapshot.bodies[i];
        const auto& s = sys[i];
        b.x = (float) s.position.x; b.y = (float) s.position.y; b.z = (float) s.position.z;
        b.mass = (float) s.mass;
        b.role = s.role;
        b.scale = tb::resolveScale (s, mp);
        const auto& info = voices.info (i);
        b.sounding = info.sounding;
        b.isVoid = info.isVoid;
        b.pitch = info.pitch;
        b.channel = info.channel;
        b.fieldRadius = (float) tb::octaveFieldRadius (s);
        b.fieldInner = (float) tb::octaveInner (s);
        if (s.role == tb::Role::Carrier && b.fieldRadius > 0)
            b.rings = tb::makeRingLayout (s, mid::defaultRoot, mp.defaultScale);
        b.orbitAround = s.orbitAround;
        b.hasTurns = turnHas[(size_t) i];
        b.turns = turnSum[(size_t) i];
        b.orbitRoot = s.orbitRoot;
        b.orbitLoose = s.orbitLoose;
        b.orbitE = b.orbitA = b.targetA = -1.0f;
        b.orbitMoving = false;
        b.orbitLimit = 0;
        b.ringCarrier = -1;
        if (orbits.controllable (i))
        {
            const auto o = tb::measureOrbit (sys, i);
            if (o.valid)
            {
                b.orbitE = (float) o.e; b.orbitA = (float) o.a;
                b.ocx = (float) o.centre.x; b.ocy = (float) o.centre.y; b.ocz = (float) o.centre.z;
                b.onx = (float) o.normal.x; b.ony = (float) o.normal.y; b.onz = (float) o.normal.z;
                b.opx = (float) o.periDir.x; b.opy = (float) o.periDir.y; b.opz = (float) o.periDir.z;
            }
            b.targetA = (float) orbits.targetA_ (i);
            b.targetE = (float) orbits.targetE_ (i);
            b.orbitMoving = orbits.transferring (i);
            b.orbitLimit = orbits.limited (i);
            double best = 0;
            for (int j = 0; j < sys.count; ++j)
                if ((s.orbitAround & (1u << j)) && sys[j].role == tb::Role::Carrier && tb::octaveFieldRadius (sys[j]) > 0
                    && sys[j].mass > best) { best = sys[j].mass; b.ringCarrier = j; }
        }
        // подписи у тела — только ноты, которые оно берёт в полях носителей. Ноты Space (заливка, кольца) звучат
        // отдельно и к телу не приписываются: иначе кажется, будто тело играет интервал
        b.noteCount = 0;
        for (int k = 0; k < juce::jmin (info.noteCount, 4); ++k)
            if (! info.fromSpace[k]) b.pitches[b.noteCount++] = info.pitches[k];
        if (info.noteCount > 0 && b.noteCount == 0) b.sounding = false; // звучит только Space — у тела подписи нет
        else if (b.noteCount > 0) b.pitch = b.pitches[0];
        b.channelMask = info.channelMask;
        b.sourceMask = info.sourceMask;
    }
    snapshot.spaceMode = sys.spaceMode;
    snapshot.spaceRings = sys.spaceMode == tb::SpaceMode::Sequence
                        ? tb::makeRingLayout (sys.space.notes, sys.space.scale, tb::octaveFieldRadius (sys.space), 0.0,
                                              mid::defaultRoot, mp.defaultScale)
                        : tb::RingLayout {};
    snapshot.mpe = outputMode() == tb::MidiOutMode::Mpe;
    snapshot.simTime = sim.time();
    snapshot.energyDrift = lastDrift;
    snapshot.voices = voices.activeNotes();
    snapshot.cpu = loadMeasurer.getLoadAsProportion();
    snapshot.root = mid::defaultRoot;
}

void ThreeBodyMidiProcessor::copySnapshot (SceneSnapshot& out) const
{
    const juce::SpinLock::ScopedLockType lock (snapshotLock);
    out = snapshot;
}

SceneFieldParams ThreeBodyMidiProcessor::getFieldParams() const
{
    return { 1.0, 40.0, mid::defaultRoot };
}

// ── state ────────────────────────────────────────────────────────────────────

void ThreeBodyMidiProcessor::saveNotes (juce::ValueTree& t, const tb::FieldNotes& n)
{
    t.setProperty ("root", n.root, nullptr);
    t.setProperty ("octaves", n.octaves, nullptr);
    t.setProperty ("shift", n.shift, nullptr);
    t.setProperty ("inverted", n.inverted, nullptr);
    t.setProperty ("customMask", (int) n.customMask, nullptr);
    t.setProperty ("chordMask", (int) n.chordMask, nullptr);
    t.setProperty ("curve", juce::String (n.curve[0]) + "," + juce::String (n.curve[1]) + ","
                               + juce::String (n.curve[2]) + "," + juce::String (n.curve[3]), nullptr);
}

void ThreeBodyMidiProcessor::loadNotes (const juce::ValueTree& t, MidiSystemConfig::BodyEdit& e)
{
    if (! t.hasProperty ("octaves")) return;
    e.hasNotes = true;
    auto& n = e.notes;
    n.root = juce::jlimit (-1, 127, (int) t.getProperty ("root", -1));
    n.octaves = juce::jlimit (1, 4, (int) t.getProperty ("octaves", 1));
    n.shift = juce::jlimit (-2, 2, (int) t.getProperty ("shift", 0));
    n.inverted = (bool) t.getProperty ("inverted", false);
    n.customMask = (std::uint16_t) ((int) t.getProperty ("customMask", 0x0A95) & 0xfff);
    n.chordMask = (std::uint16_t) ((int) t.getProperty ("chordMask", 1) & 0xfff);
    if (n.chordMask == 0) n.chordMask = 1;
    juce::StringArray parts;
    parts.addTokens (t.getProperty ("curve", "").toString(), ",", "");
    if (parts.size() == 4)
        for (int k = 0; k < 4; ++k) n.curve[k] = juce::jlimit (0.0f, 1.0f, parts[k].getFloatValue());
}

void ThreeBodyMidiProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    juce::ValueTree sys ("System");
    sys.setProperty ("scenario", (int) config.scenario, nullptr);
    sys.setProperty ("randomize", config.randomize, nullptr);
    sys.setProperty ("seed", (juce::int64) config.seed, nullptr);
    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        if (! (e.hasMass || e.hasSpeed || e.hasRole || e.hasScale || e.hasField || e.hasOrbit || e.hasNotes || e.mute || e.split || e.transpose != 0
               || std::any_of (e.transposeBy.begin(), e.transposeBy.end(), [] (std::int8_t t) { return t != 0; })))
            continue;
        juce::ValueTree b ("Body");
        b.setProperty ("index", i, nullptr);
        if (e.hasMass)  b.setProperty ("mass", e.mass, nullptr);
        if (e.hasSpeed) b.setProperty ("speed", e.speed, nullptr);
        if (e.hasRole)  b.setProperty ("role", (int) e.role, nullptr);
        if (e.hasScale) b.setProperty ("scale", e.scale, nullptr);
        if (e.hasField) b.setProperty ("fieldScale", e.fieldScale, nullptr);
        if (e.hasOrbit) { b.setProperty ("orbitShape", e.orbitShape, nullptr); b.setProperty ("orbitSize", e.orbitSize, nullptr); }
        if (e.mute)     b.setProperty ("mute", true, nullptr);
        if (e.split)    b.setProperty ("split", true, nullptr);
        if (e.transpose != 0) b.setProperty ("transpose", e.transpose, nullptr);
        {
            juce::StringArray by; bool any = false;
            for (const auto t : e.transposeBy) { by.add (juce::String ((int) t)); any = any || t != 0; }
            if (any) b.setProperty ("transposeBy", by.joinIntoString (","), nullptr);
        }
        if (e.hasNotes) saveNotes (b, e.notes);
        sys.appendChild (b, nullptr);
    }
    {
        juce::ValueTree c ("Space");
        c.setProperty ("mode", (int) config.spaceMode, nullptr);
        c.setProperty ("over", config.spaceOver, nullptr);
        if (config.space.hasScale) c.setProperty ("scale", config.space.scale, nullptr);
        if (config.space.hasField) c.setProperty ("fieldScale", config.space.fieldScale, nullptr);
        if (config.space.hasNotes) saveNotes (c, config.space.notes);
        sys.appendChild (c, nullptr);
    }

    state.removeChild (state.getChildWithName ("System"), nullptr);
    state.appendChild (sys, nullptr);
#if THREEBODY_SOUND
    state.removeChild (state.getChildWithName ("Sound"), nullptr);
    state.appendChild (sound->saveState(), nullptr); // синты пар: тип, пресет и все ручки
    state.setProperty ("soundDefaults", kSoundDefaultsVersion, nullptr);
    {
        state.removeChild (state.getChildWithName ("SoundSets"), nullptr);
        juce::ValueTree sets ("SoundSets");
        for (const auto& [sc, tree] : soundSets)
        {
            if (sc == (int) config.scenario) continue; // текущая система — в "Sound"
            auto copy = tree.createCopy();
            copy.setProperty ("scenario", sc, nullptr);
            sets.appendChild (copy, nullptr);
        }
        state.appendChild (sets, nullptr);
    }
#endif

    state.setProperty ("stateVersion", kStateVersion, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ThreeBodyMidiProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    lastLoadedStateVersion = (int) state.getProperty ("stateVersion", 0);
    state.removeProperty ("stateVersion", nullptr);
    // удалённые общие Root и Scale (до 2026-12-23): поля с Default в старом проекте играли от них — ниже их
    // значения вшиваются в такие поля, проект звучит как раньше
    int legacyRoot = mid::defaultRoot, legacyScale = mid::defaultScaleIndex;
    for (int k = state.getNumChildren(); --k >= 0;)
    {
        const auto c = state.getChild (k);
        if (! c.hasType ("PARAM")) continue;
        const auto id = c.getProperty ("id").toString();
        if (id == mid::legacyRoot)  legacyRoot = juce::jlimit (0, 127, juce::roundToInt ((double) c.getProperty ("value")));
        else if (id == mid::legacyScale) legacyScale = juce::jlimit (0, tb::kNumScales - 1, juce::roundToInt ((double) c.getProperty ("value")));
        else continue;
        state.removeChild (k, nullptr);
    }
    const auto sys = state.getChildWithName ("System");
    state.removeChild (sys, nullptr);
    // проект с параметрами хоста (с 2026-12-24): их значения — последнее слово DAW. Правки сцены (System) могли их не
    // застать: значение из DAW переносится в правки таймером, а в headless-хосте он может не успеть или не работать
    bool hasHostParams = false;
    for (const auto& c : state)
        if (c.hasType ("PARAM") && c.getProperty ("id").toString() == hostctl::bodyId (0, hostctl::Mass)) { hasHostParams = true; break; }
#if THREEBODY_SOUND
    const auto soundState = state.getChildWithName ("Sound");
    state.removeChild (soundState, nullptr);
    const bool oldSoundDefaults = (int) state.getProperty ("soundDefaults", 0) < kSoundDefaultsVersion;
    {
        const auto sets = state.getChildWithName ("SoundSets");
        state.removeChild (sets, nullptr);
        soundSets.clear();
        for (const auto& t : sets)
            if (t.hasProperty ("scenario")) soundSets[(int) t.getProperty ("scenario")] = t.createCopy();
    }
    if (soundState.isValid()) sound->loadState (soundState);
#endif
    apvts.replaceState (state);

    const auto rebuildId = config.rebuildId;
    config = {};
    config.rebuildId = rebuildId + 1;
    if (sys.isValid())
    {
        config.scenario = (tb::Scenario) juce::jlimit (0, tb::kNumScenarios - 1, (int) sys.getProperty ("scenario", 0));
        config.randomize = (bool) sys.getProperty ("randomize", false);
        config.seed = (std::uint32_t) (juce::int64) sys.getProperty ("seed", 1);
        // Space; в старых проектах — поле центра масс ("Centre"): его ноты переходят в Space, но Space выключен
        const auto space = sys.getChildWithName ("Space");
        const auto c = space.isValid() ? space : sys.getChildWithName ("Centre");
        if (c.isValid())
        {
            config.spaceMode = space.isValid() ? (tb::SpaceMode) juce::jlimit (0, 2, (int) c.getProperty ("mode", 0)) : tb::SpaceMode::Off;
            config.spaceOver = space.isValid() && (bool) c.getProperty ("over", false);
            if (c.hasProperty ("scale")) { config.space.hasScale = true; config.space.scale = c.getProperty ("scale"); }
            if (c.hasProperty ("fieldScale"))
            { config.space.hasField = true; config.space.fieldScale = juce::jlimit (kFieldScaleMin, kFieldScaleMax, (double) c.getProperty ("fieldScale")); }
            loadNotes (c, config.space);
        }
        for (const auto& b : sys)
        {
            if (! b.hasType ("Body")) continue;
            const int i = b.getProperty ("index", -1);
            if (i < 0 || i >= tb::kMaxBodies) continue;
            auto& e = config.edits[(size_t) i];
            if (b.hasProperty ("mass"))  { e.hasMass = true;  e.mass = b.getProperty ("mass"); }
            if (b.hasProperty ("speed")) { e.hasSpeed = true; e.speed = b.getProperty ("speed"); }
            if (b.hasProperty ("role"))  { e.hasRole = true;  e.role = (tb::Role) juce::jlimit (0, 2, (int) b.getProperty ("role")); }
            if (b.hasProperty ("scale")) { e.hasScale = true; e.scale = b.getProperty ("scale"); }
            e.mute = (bool) b.getProperty ("mute", false);
            e.split = (bool) b.getProperty ("split", false);
            e.transpose = juce::jlimit (-36, 36, (int) b.getProperty ("transpose", 0));
            {
                juce::StringArray by; by.addTokens (b.getProperty ("transposeBy", "").toString(), ",", "");
                for (int q = 0; q < juce::jmin (by.size(), (int) tb::kMaxBodies); ++q) e.transposeBy[(size_t) q] = (std::int8_t) juce::jlimit (-36, 36, by[q].getIntValue());
            }
            if (b.hasProperty ("fieldScale"))
            { e.hasField = true; e.fieldScale = juce::jlimit (kFieldScaleMin, kFieldScaleMax, (double) b.getProperty ("fieldScale")); }
            loadNotes (b, e);
            if (b.hasProperty ("orbitShape") && b.hasProperty ("orbitSize"))
            {
                e.hasOrbit = true;
                e.orbitShape = juce::jlimit (-0.5, tb::kOrbitShapeMax, (double) b.getProperty ("orbitShape"));
                e.orbitSize = juce::jlimit (tb::kOrbitSizeMin, tb::kOrbitSizeMax, (double) b.getProperty ("orbitSize"));
            }
        }
    }

    rebuildBaseSystem();
    if (legacyRoot != mid::defaultRoot || legacyScale != mid::defaultScaleIndex)
    {
        auto bake = [&] (MidiSystemConfig::BodyEdit& e, const tb::Body& b)
        {
            if (legacyRoot != mid::defaultRoot && b.notes.root < 0)
            {
                if (! e.hasNotes) { e.notes = b.notes; e.hasNotes = true; }
                e.notes.root = legacyRoot;
            }
            if (legacyScale != mid::defaultScaleIndex && b.scale == tb::kDefaultScale) { e.hasScale = true; e.scale = legacyScale; }
        };
        for (int i = 0; i < baseSystem.count; ++i) bake (config.edits[(size_t) i], baseSystem[i]);
        bake (config.space, baseSystem.space);
        rebuildBaseSystem();
    }
    // значения параметров тел — поверх правок (только в проектах, где они есть: в старых DAW подставил бы всем
    // телам значения по умолчанию — лад и тонику, и проект зазвучал бы иначе)
    if (hasHostParams && legacyRoot == mid::defaultRoot && legacyScale == mid::defaultScaleIndex) // общих Root/Scale в таких проектах уже нет
    {
        auto c = config;
        if (overlayHostParams (c, host))
        {
            config.edits = c.edits;
            config.space = c.space;
            config.spaceMode = c.spaceMode;
            config.spaceOver = c.spaceOver;
            rebuildBaseSystem();
        }
    }
    hostForce = true; // параметры хоста — из загруженного проекта
    publishConfig();
#if THREEBODY_SOUND
    soundPalette (config.scenario);
    // состояние из версии, где у систем ещё не было своих наборов синтов: в отдельном приложении — начать с наборов
    // систем (проекты DAW не трогаем: там звучит то, что сохранено)
    if (oldSoundDefaults && wrapperType == wrapperType_Standalone)
    {
        soundSets.clear();
        soundDefaults (config.scenario);
    }
#endif
    sendChangeMessage();
}

juce::AudioProcessorEditor* ThreeBodyMidiProcessor::createEditor()
{
    return new ThreeBodyMidiEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ThreeBodyMidiProcessor();
}
