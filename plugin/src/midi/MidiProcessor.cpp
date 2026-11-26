#include "MidiProcessor.h"
#include "MidiEditor.h"

namespace {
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
      apvts (*this, nullptr, "ThreeBodyMidi", mid::createLayout())
{
    pRun = param (apvts, mid::run);
    pTimeSpeed = param (apvts, mid::timeSpeed);
    pSync = param (apvts, mid::syncBpm);
    pFollow = param (apvts, mid::followPlay);
    pScale = param (apvts, mid::scale);
    pRoot = param (apvts, mid::root);
    pBand = param (apvts, mid::bandWidth);
    pField = param (apvts, mid::fieldRadius);
    pSnap = param (apvts, mid::snap);
    pOutMode = param (apvts, mid::outMode);
    pBendRange = param (apvts, mid::bendRange);
    pOutside = param (apvts, mid::outside);
    pRestrike = param (apvts, mid::restrike);
    pVoid = param (apvts, mid::voidNote);
    pVelocity = param (apvts, mid::velocity);
    pCcProx = param (apvts, mid::ccProximity);
    pCcSpeed = param (apvts, mid::ccSpeed);

    rebuildBaseSystem();
    pendingConfig = config;
    voices.reset();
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
}

// ── конфиг UI → аудио ────────────────────────────────────────────────────────

void ThreeBodyMidiProcessor::publishConfig()
{
    std::uint32_t mask = 0;
    for (int i = 0; i < tb::kMaxBodies; ++i)
        if (config.edits[(size_t) i].mute) mask |= 1u << i;
    muteMask.store (mask, std::memory_order_relaxed);
    {
        const juce::SpinLock::ScopedLockType lock (pendingLock);
        pendingConfig = config;
    }
    pendingVersion.fetch_add (1, std::memory_order_release);
}

void ThreeBodyMidiProcessor::rebuildBaseSystem()
{
    baseSystem = tb::buildScenario (config.scenario, config.randomize, config.seed);
    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        auto& b = baseSystem[i];
        if (e.hasMass)  b.mass = e.mass;
        if (e.hasRole)  b.role = e.role;
        if (e.hasScale) b.scale = e.scale;
        if (e.hasVoid)  b.voidNote = e.voidNote;
    }
}

void ThreeBodyMidiProcessor::loadScenario (tb::Scenario s, bool randomize)
{
    if (s != config.scenario) // другие тела — Mute сбрасывается
        for (auto& e : config.edits) e.mute = false;
    config.scenario = s;
    config.randomize = randomize;
    resetSystem();
}

void ThreeBodyMidiProcessor::resetSystem()
{
    if (config.randomize)
        config.seed = config.seed * 1664525u + 1013904223u;
    // Reset сбрасывает правки тел, но Mute сохраняет (как модули в Pad)
    std::array<bool, tb::kMaxBodies> mutes {};
    for (int i = 0; i < tb::kMaxBodies; ++i) mutes[(size_t) i] = config.edits[(size_t) i].mute;
    config.edits = {};
    for (int i = 0; i < tb::kMaxBodies; ++i) config.edits[(size_t) i].mute = mutes[(size_t) i];
    ++config.rebuildId;
    rebuildBaseSystem();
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
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasScale = true; e.scale = scale;
    baseSystem[i].scale = scale;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyVoidNote (int i, int note)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasVoid = true; e.voidNote = note < 0 ? -1 : juce::jlimit (0, 127, note);
    baseSystem[i].voidNote = e.voidNote;
    publishConfig();
}

void ThreeBodyMidiProcessor::setBodyMute (int i, bool mute)
{
    if (i < 0 || i >= tb::kMaxBodies) return;
    config.edits[(size_t) i].mute = mute;
    publishConfig();
}

void ThreeBodyMidiProcessor::buildSystem (const MidiSystemConfig& c)
{
    sim.setSystem (tb::buildScenario (c.scenario, c.randomize, c.seed));
    auto& sys = sim.system();
    for (int i = 0; i < sys.count; ++i)
    {
        const auto& e = c.edits[(size_t) i];
        if (e.hasMass)  sys[i].mass = juce::jmax (1e-6, e.mass);
        if (e.hasRole)  sys[i].role = e.role;
        if (e.hasScale) sys[i].scale = e.scale;
        if (e.hasVoid)  sys[i].voidNote = e.voidNote;
    }
    sim.recomputeAccelerations();
    for (int i = 0; i < sys.count; ++i)
        if (c.edits[(size_t) i].hasSpeed)
            sim.setSpeed (i, juce::jmax (0.0, c.edits[(size_t) i].speed));
    stepAccumulator = 0;
    energy0 = sim.totalEnergy();
    ++generation;
}

// Применить новый конфиг: пересборка — только если сменился сценарий или был
// Reset; иначе — только изменившиеся правки (тела летят дальше).
void ThreeBodyMidiProcessor::applyConfig (const MidiSystemConfig& c, juce::MidiBuffer& midi, int sampleOffset)
{
    const bool rebuild = ! built || c.rebuildId != applied.rebuildId || c.scenario != applied.scenario
                      || c.randomize != applied.randomize || c.seed != applied.seed;
    if (rebuild)
    {
        events.clear();
        voices.allNotesOff (events);
        flush (midi, sampleOffset);
        buildSystem (c);
        built = true;
        applied = c;
        return;
    }

    auto& sys = sim.system();
    bool energyChanged = false;
    for (int i = 0; i < sys.count; ++i)
    {
        const auto& e = c.edits[(size_t) i];
        const auto& a = applied.edits[(size_t) i];
        if (e.hasMass && (! a.hasMass || differs (e.mass, a.mass)))
        {
            sys[i].mass = juce::jmax (1e-6, e.mass);
            sim.recomputeAccelerations();
            energyChanged = true;
        }
        if (e.hasSpeed && (! a.hasSpeed || differs (e.speed, a.speed)))
        {
            sim.setSpeed (i, juce::jmax (0.0, e.speed));
            energyChanged = true;
        }
        if (e.hasRole && (! a.hasRole || e.role != a.role))
            sys[i].role = e.role;
        if (e.hasScale && (! a.hasScale || e.scale != a.scale))
            sys[i].scale = e.scale;
        if (e.hasVoid && (! a.hasVoid || e.voidNote != a.voidNote))
            sys[i].voidNote = e.voidNote;
    }
    if (energyChanged)
        energy0 = sim.totalEnergy();
    applied = c;
}

// ── аудио ────────────────────────────────────────────────────────────────────

tb::MidiVoiceParams ThreeBodyMidiProcessor::readParams() const
{
    tb::MidiVoiceParams p;
    p.root = (int) pRoot->load();
    p.defaultScale = juce::jlimit (0, tb::kNumScales - 1, (int) pScale->load());
    p.bandScale = pBand->load();
    p.fieldRadius = pField->load();
    p.snap = pSnap->load();
    p.glideSeconds = 0.02; // только убрать «лесенку» MIDI; темп движения задаёт Time speed
    p.bendRange = juce::jlimit (1, 48, (int) pBendRange->load());
    p.mode = outputMode();
    p.outside = (tb::OutsideMode) juce::jlimit (0, 1, (int) pOutside->load());
    p.voidNote = (int) pVoid->load();
    p.velocity = (int) pVelocity->load();
    p.ccProximity = (int) pCcProx->load();
    p.ccSpeed = (int) pCcSpeed->load();
    p.restrike = pRestrike->load() > 0.5f;
    p.muteMask = muteMask.load (std::memory_order_relaxed);
    return p;
}

void ThreeBodyMidiProcessor::flush (juce::MidiBuffer& midi, int sampleOffset)
{
    for (int i = 0; i < events.count; ++i)
    {
        const auto& e = events.events[i];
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

void ThreeBodyMidiProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    buffer.clear();
    midi.clear();
    if (! bypassedOff)
    {
        events.clear();
        voices.allNotesOff (events);
        flush (midi, 0);
        bypassedOff = true;
    }
}

void ThreeBodyMidiProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (loadMeasurer, buffer.getNumSamples());
    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    midi.clear(); // входящие ноты не пропускаем — на выходе только тела
    bypassedOff = false;

    // свежий конфиг из UI
    const auto version = pendingVersion.load (std::memory_order_acquire);
    if (version != appliedVersion)
    {
        const juce::SpinLock::ScopedTryLockType lock (pendingLock);
        if (lock.isLocked())
        {
            const MidiSystemConfig c = pendingConfig;
            appliedVersion = version;
            applyConfig (c, midi, 0);
        }
    }
    if (! built)
    {
        buildSystem (applied);
        built = true;
    }

    // транспорт и темп
    double bpmFactor = 1.0;
    bool playing = true;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (pSync->load() > 0.5f)
                if (auto bpm = pos->getBpm())
                    bpmFactor = *bpm / 120.0;
            if (pFollow->load() > 0.5f)
                playing = pos->getIsPlaying();
        }

    if (! playing)
    {
        if (wasPlaying)
        {
            events.clear();
            voices.allNotesOff (events);
            flush (midi, 0);
        }
        wasPlaying = false;
        publishSnapshot (numSamples);
        return;
    }
    wasPlaying = true;

    const auto vp = readParams();
    const double stepsPerSample = (pRun->load() > 0.5f ? 1.0 : 0.0)
                                * tb::SimConstants::stepsPerSecond * pTimeSpeed->load() * bpmFactor / sampleRate;

    for (int start = 0; start < numSamples; start += kChunk)
    {
        const int n = juce::jmin (kChunk, numSamples - start);

        stepAccumulator += stepsPerSample * n;
        int steps = (int) stepAccumulator;
        if (steps > kMaxStepsPerChunk) { steps = kMaxStepsPerChunk; stepAccumulator = 0; }
        else stepAccumulator -= steps;
        for (int s = 0; s < steps; ++s)
            sim.step (tb::SimConstants::dt);

        // на паузе ноты держатся на тех высотах, где тела замерли
        events.clear();
        voices.update (sim.system(), vp, n / sampleRate, events);
        flush (midi, start);
    }

    publishSnapshot (numSamples);
}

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
    mp.defaultScale = juce::jlimit (0, tb::kNumScales - 1, (int) pScale->load());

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
    }
    snapshot.simTime = sim.time();
    snapshot.energyDrift = lastDrift;
    snapshot.voices = voices.activeNotes();
    snapshot.cpu = loadMeasurer.getLoadAsProportion();
    snapshot.root = (int) pRoot->load();
}

void ThreeBodyMidiProcessor::copySnapshot (SceneSnapshot& out) const
{
    const juce::SpinLock::ScopedLockType lock (snapshotLock);
    out = snapshot;
}

SceneFieldParams ThreeBodyMidiProcessor::getFieldParams() const
{
    return { pBand->load(), pField->load(), (int) pRoot->load() };
}

// ── state ────────────────────────────────────────────────────────────────────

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
        if (! (e.hasMass || e.hasSpeed || e.hasRole || e.hasScale || e.hasVoid || e.mute))
            continue;
        juce::ValueTree b ("Body");
        b.setProperty ("index", i, nullptr);
        if (e.hasMass)  b.setProperty ("mass", e.mass, nullptr);
        if (e.hasSpeed) b.setProperty ("speed", e.speed, nullptr);
        if (e.hasRole)  b.setProperty ("role", (int) e.role, nullptr);
        if (e.hasScale) b.setProperty ("scale", e.scale, nullptr);
        if (e.hasVoid)  b.setProperty ("spaceNote", e.voidNote, nullptr);
        if (e.mute)     b.setProperty ("mute", true, nullptr);
        sys.appendChild (b, nullptr);
    }

    state.removeChild (state.getChildWithName ("System"), nullptr);
    state.appendChild (sys, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ThreeBodyMidiProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto sys = state.getChildWithName ("System");
    state.removeChild (sys, nullptr);
    apvts.replaceState (state);

    const auto rebuildId = config.rebuildId;
    config = {};
    config.rebuildId = rebuildId + 1;
    if (sys.isValid())
    {
        config.scenario = (tb::Scenario) juce::jlimit (0, tb::kNumScenarios - 1, (int) sys.getProperty ("scenario", 0));
        config.randomize = (bool) sys.getProperty ("randomize", false);
        config.seed = (std::uint32_t) (juce::int64) sys.getProperty ("seed", 1);
        for (const auto& b : sys)
        {
            const int i = b.getProperty ("index", -1);
            if (i < 0 || i >= tb::kMaxBodies) continue;
            auto& e = config.edits[(size_t) i];
            if (b.hasProperty ("mass"))  { e.hasMass = true;  e.mass = b.getProperty ("mass"); }
            if (b.hasProperty ("speed")) { e.hasSpeed = true; e.speed = b.getProperty ("speed"); }
            if (b.hasProperty ("role"))  { e.hasRole = true;  e.role = (tb::Role) juce::jlimit (0, 2, (int) b.getProperty ("role")); }
            if (b.hasProperty ("scale")) { e.hasScale = true; e.scale = b.getProperty ("scale"); }
            e.mute = (bool) b.getProperty ("mute", false);
            if (b.hasProperty ("spaceNote")) { e.hasVoid = true; e.voidNote = juce::jlimit (-1, 127, (int) b.getProperty ("spaceNote")); }
        }
    }

    rebuildBaseSystem();
    publishConfig();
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
