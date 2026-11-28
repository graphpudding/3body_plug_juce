#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace {
constexpr int kChunk = 32;           // control-тик: шаги физики и обновление голосов
constexpr int kMaxStepsPerChunk = 400;

std::atomic<float>* param (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getRawParameterValue (id);
    jassert (p != nullptr);
    return p;
}
} // namespace

ThreeBodyPadProcessor::ThreeBodyPadProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "ThreeBodyPad", createParameterLayout())
{
    pRun = param (apvts, pid::run);
    pTimeSpeed = param (apvts, pid::timeSpeed);
    pSync = param (apvts, pid::syncBpm);
    pMode = param (apvts, pid::noteMode);
    pGlideRange = param (apvts, pid::glideRange);
    pScale = param (apvts, pid::scale);
    pRoot = param (apvts, pid::root);
    pBand = param (apvts, pid::bandWidth);
    pField = param (apvts, pid::fieldRadius);
    pVoid = param (apvts, pid::voidNote);
    pMix = param (apvts, pid::mix);
    pInGain = param (apvts, pid::inputGain);
    pOutput = param (apvts, pid::output);

    // Аудио ещё не идёт — можно собрать систему напрямую.
    rebuildBaseSystem();
    applyFullConfig (config);
    updateTail();
}

bool ThreeBodyPadProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    auto ok = [] (const juce::AudioChannelSet& s)
    { return s == juce::AudioChannelSet::mono() || s == juce::AudioChannelSet::stereo(); };
    return ok (in) && ok (out);
}

double ThreeBodyPadProcessor::getTailLengthSeconds() const
{
    return tailSeconds.load();
}

void ThreeBodyPadProcessor::prepareToPlay (double sr, int samplesPerBlock)
{
    sampleRate = sr;
    chain.prepare (sr);
    for (auto* s : { &mixSmoothed, &inGainSmoothed, &outGainSmoothed })
        s->reset (sr, 0.03);
    mixSmoothed.setCurrentAndTargetValue (pMix->load());
    inGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pInGain->load()));
    outGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (pOutput->load()));
    loadMeasurer.reset (sr, samplesPerBlock);
}

// ── команды UI → аудио ───────────────────────────────────────────────────────

void ThreeBodyPadProcessor::push (const Command& c)
{
    // config уже обновлён вызывающим — при пересинхронизации достаточно его скопировать
    if (resyncPending.load (std::memory_order_acquire))
    {
        syncPendingConfig();
        // аудио могло забрать конфиг между проверкой и записью — флаг ставим заново
        resyncPending.store (true, std::memory_order_release);
        return;
    }
    if (fifo.getFreeSpace() < 1)
    {
        syncPendingConfig();
        resyncPending.store (true, std::memory_order_release);
        return;
    }
    const auto scope = fifo.write (1);
    if (scope.blockSize1 > 0)
        commands[(size_t) scope.startIndex1] = c;
    else if (scope.blockSize2 > 0)
        commands[(size_t) scope.startIndex2] = c;
}

void ThreeBodyPadProcessor::syncPendingConfig()
{
    const juce::SpinLock::ScopedLockType lock (pendingLock);
    pendingConfig = config;
}

void ThreeBodyPadProcessor::applyFullConfig (const SystemConfig& c)
{
    applyCommand ({ Command::Rebuild, 0, 0, (int) c.scenario, c.randomize, c.seed });
    for (int i = 0; i < sim.system().count; ++i)
    {
        const auto& e = c.edits[(size_t) i];
        if (e.hasMass)  applyCommand ({ Command::SetMass, i, e.mass, 0, false, 0 });
        if (e.hasSpeed) applyCommand ({ Command::SetSpeed, i, e.speed, 0, false, 0 });
        if (e.hasRole)  applyCommand ({ Command::SetRole, i, 0, (int) e.role, false, 0 });
        if (e.hasScale) applyCommand ({ Command::SetScale, i, 0, e.scale, false, 0 });
    }
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        Command m { Command::SetModule, i, 0, 0, false, 0 };
        m.module = c.modules[(size_t) i];
        applyCommand (m);
        applyCommand ({ Command::SetOrder, i, 0, c.order[(size_t) i], false, 0 });
    }
}

void ThreeBodyPadProcessor::pushFullConfig()
{
    Command rb;
    rb.type = Command::Rebuild;
    rb.ivalue = (int) config.scenario;
    rb.flag = config.randomize;
    rb.seed = config.seed;
    push (rb);

    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        if (e.hasMass)  push ({ Command::SetMass, i, e.mass, 0, false, 0 });
        if (e.hasSpeed) push ({ Command::SetSpeed, i, e.speed, 0, false, 0 });
        if (e.hasRole)  push ({ Command::SetRole, i, 0, (int) e.role, false, 0 });
        if (e.hasScale) push ({ Command::SetScale, i, 0, e.scale, false, 0 });
    }
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        Command m { Command::SetModule, i, 0, 0, false, 0 };
        m.module = config.modules[(size_t) i];
        push (m);
        push ({ Command::SetOrder, i, 0, config.order[(size_t) i], false, 0 });
    }
}

void ThreeBodyPadProcessor::updateTail()
{
    double t = 0;
    for (const auto& m : config.modules)
        if (m.type == tb::ModuleType::Resonator)
            t = juce::jmax (t, (double) m.decay * m.focus + (double) m.release);
        else if (m.type == tb::ModuleType::Shift)
            t = juce::jmax (t, (double) m.release + m.grainMs * 0.001);
        else if (m.type == tb::ModuleType::Bend)
            t = juce::jmax (t, m.grainMs * 0.001);
    tailSeconds.store (t);
}

void ThreeBodyPadProcessor::rebuildBaseSystem()
{
    baseSystem = tb::buildScenario (config.scenario, config.randomize, config.seed);
    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        auto& b = baseSystem[i];
        if (e.hasMass)  b.mass = e.mass;
        if (e.hasRole)  b.role = e.role;
        if (e.hasScale) b.scale = e.scale;
    }
}

void ThreeBodyPadProcessor::loadScenario (tb::Scenario s, bool randomize)
{
    // другой сценарий — другие тела: модули и порядок цепочки по умолчанию
    if (s != config.scenario)
    {
        config.modules = {};
        for (int i = 0; i < tb::kMaxBodies; ++i) config.order[(size_t) i] = i;
        updateTail();
    }
    config.scenario = s;
    config.randomize = randomize;
    resetSystem();
}

void ThreeBodyPadProcessor::resetSystem()
{
    if (config.randomize)
        config.seed = config.seed * 1664525u + 1013904223u; // новый вариант при каждом сбросе
    config.edits = {};
    rebuildBaseSystem();
    pushFullConfig();
    sendChangeMessage();
}

void ThreeBodyPadProcessor::setBodyMass (int i, double m)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasMass = true; e.mass = m;
    baseSystem[i].mass = m;
    push ({ Command::SetMass, i, m, 0, false, 0 });
}

void ThreeBodyPadProcessor::setBodySpeed (int i, double v)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasSpeed = true; e.speed = v;
    push ({ Command::SetSpeed, i, v, 0, false, 0 });
}

void ThreeBodyPadProcessor::setBodyRole (int i, tb::Role r)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasRole = true; e.role = r;
    baseSystem[i].role = r;
    push ({ Command::SetRole, i, 0, (int) r, false, 0 });
}

void ThreeBodyPadProcessor::setBodyScale (int i, int scale)
{
    if (i < 0 || i >= baseSystem.count) return;
    auto& e = config.edits[(size_t) i];
    e.hasScale = true; e.scale = scale;
    baseSystem[i].scale = scale;
    push ({ Command::SetScale, i, 0, scale, false, 0 });
}

void ThreeBodyPadProcessor::setBodyModule (int i, const tb::ModuleSettings& m)
{
    if (i < 0 || i >= tb::kMaxBodies) return;
    config.modules[(size_t) i] = m;
    updateTail();
    Command c { Command::SetModule, i, 0, 0, false, 0 };
    c.module = m;
    push (c);
}

void ThreeBodyPadProcessor::moveInChain (int i, int direction)
{
    auto chainList = config.chainOrder (baseSystem);
    const auto it = std::find (chainList.begin(), chainList.end(), i);
    if (it == chainList.end()) return;
    const auto pos = (int) (it - chainList.begin());
    const int other = pos + (direction < 0 ? -1 : 1);
    if (other < 0 || other >= (int) chainList.size()) return;
    std::swap (chainList[(size_t) pos], chainList[(size_t) other]);
    // перенумеровать ключи извлекателей подряд, сохраняя новый порядок
    for (size_t k = 0; k < chainList.size(); ++k)
    {
        config.order[(size_t) chainList[k]] = (int) k;
        push ({ Command::SetOrder, chainList[k], 0, (int) k, false, 0 });
    }
    sendChangeMessage();
}

void ThreeBodyPadProcessor::applyCommand (const Command& c)
{
    auto& sys = sim.system();
    const bool valid = c.body >= 0 && c.body < sys.count;
    switch (c.type)
    {
        case Command::Rebuild:
            sim.setSystem (tb::buildScenario ((tb::Scenario) juce::jlimit (0, tb::kNumPadScenarios - 1, c.ivalue), c.flag, c.seed));
            chain.releaseAll();
            stepAccumulator = 0;
            ++generation;
            break;
        case Command::SetMass:
            if (! valid) return;
            sys[c.body].mass = juce::jmax (1e-6, c.value);
            sim.recomputeAccelerations();
            break;
        case Command::SetSpeed:
            if (! valid) return;
            sim.setSpeed (c.body, juce::jmax (0.0, c.value));
            break;
        case Command::SetRole:
            if (! valid) return;
            sys[c.body].role = (tb::Role) juce::jlimit (0, 2, c.ivalue);
            return; // энергию не трогает
        case Command::SetScale:
            if (! valid) return;
            sys[c.body].scale = c.ivalue;
            return;
        case Command::SetModule:
            chain.setSettings (c.body, c.module);
            return;
        case Command::SetOrder:
            chain.setOrder (c.body, c.ivalue);
            return;
    }
    energy0 = sim.totalEnergy();
}

// ── аудио ────────────────────────────────────────────────────────────────────

void ThreeBodyPadProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (loadMeasurer, buffer.getNumSamples());
    midi.clear();

    // команды из UI
    {
        const int ready = fifo.getNumReady();
        if (ready > 0)
        {
            const auto scope = fifo.read (ready);
            for (int i = 0; i < scope.blockSize1; ++i) applyCommand (commands[(size_t) (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) applyCommand (commands[(size_t) (scope.startIndex2 + i)]);
        }

        if (resyncPending.load (std::memory_order_acquire))
        {
            const juce::SpinLock::ScopedTryLockType lock (pendingLock);
            if (lock.isLocked())
            {
                const SystemConfig c = pendingConfig;
                resyncPending.store (false, std::memory_order_release);
                applyFullConfig (c);
            }
        }
    }

    // параметры
    tb::MusicParams mp;
    mp.root = (int) pRoot->load();
    mp.defaultScale = juce::jlimit (0, tb::kNumScales - 1, (int) pScale->load());
    mp.bandScale = pBand->load();
    mp.fieldRadius = pField->load();
    mp.voidNote = (int) pVoid->load();
    mp.mode = (tb::NoteMode) juce::jlimit (0, 2, (int) pMode->load());

    const double glideRange = pGlideRange->load();

    mixSmoothed.setTargetValue (pMix->load());
    inGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (pInGain->load()));
    outGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (pOutput->load()));

    // скорость симуляции (шагов в секунду)
    double bpmFactor = 1.0;
    if (pSync->load() > 0.5f)
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto bpm = pos->getBpm())
                    bpmFactor = *bpm / 120.0;
    const double stepsPerSample = (pRun->load() > 0.5f ? 1.0 : 0.0)
                                * tb::SimConstants::stepsPerSecond * pTimeSpeed->load() * bpmFactor / sampleRate;

    const int numSamples = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    const float* inL = numIn > 0 ? buffer.getReadPointer (0) : nullptr;
    const float* inR = numIn > 1 ? buffer.getReadPointer (1) : inL;
    float* outL = buffer.getWritePointer (0);
    float* outR = numOut > 1 ? buffer.getWritePointer (1) : nullptr;

    float exL[kChunk], exR[kChunk], wetL[kChunk], wetR[kChunk], dryL[kChunk], dryR[kChunk];

    for (int start = 0; start < numSamples; start += kChunk)
    {
        const int n = juce::jmin (kChunk, numSamples - start);

        // физика: дробный аккумулятор шагов по сэмплам
        stepAccumulator += stepsPerSample * n;
        int steps = (int) stepAccumulator;
        if (steps > kMaxStepsPerChunk) { steps = kMaxStepsPerChunk; stepAccumulator = 0; }
        else stepAccumulator -= steps;
        for (int s = 0; s < steps; ++s)
            sim.step (tb::SimConstants::dt);

        tb::computeMusic (sim.system(), mp, frame);

        for (int i = 0; i < n; ++i)
        {
            dryL[i] = inL != nullptr ? inL[start + i] : 0.0f;
            dryR[i] = inR != nullptr ? inR[start + i] : 0.0f;
            const float g = inGainSmoothed.getNextValue();
            exL[i] = dryL[i] * g;
            exR[i] = dryR[i] * g;
        }

        chain.process (sim.system(), frame, mp, glideRange, exL, exR, wetL, wetR, n);
        // Solo: на выход только мокрый сигнал соло-модулей (плавно, без щелчка)
        mixSmoothed.setTargetValue (chain.soloActive() ? 1.0f : pMix->load());

        for (int i = 0; i < n; ++i)
        {
            const float mix = mixSmoothed.getNextValue();
            const float g = outGainSmoothed.getNextValue();
            const float wl = std::tanh (wetL[i]); // soft-clip мокрого сигнала
            const float wr = std::tanh (wetR[i]);
            if (outR != nullptr)
            {
                outL[start + i] = (dryL[i] * (1.0f - mix) + wl * mix) * g;
                outR[start + i] = (dryR[i] * (1.0f - mix) + wr * mix) * g;
            }
            else
            {
                outL[start + i] = (0.5f * (dryL[i] + dryR[i]) * (1.0f - mix) + 0.5f * (wl + wr) * mix) * g;
            }
        }
    }

    for (int ch = 2; ch < numOut; ++ch)
        buffer.clear (ch, 0, numSamples);

    publishSnapshot (numSamples);
}

void ThreeBodyPadProcessor::publishSnapshot (int numSamples)
{
    // дрейф энергии — раз в ~50 мс, это O(n²)
    if ((energyCountdown -= numSamples) <= 0)
    {
        energyCountdown = (int) (sampleRate * 0.05);
        lastDrift = std::abs (energy0) > 0 ? (sim.totalEnergy() - energy0) / std::abs (energy0) * 100.0 : 0.0;
    }

    const juce::SpinLock::ScopedTryLockType lock (snapshotLock);
    if (! lock.isLocked())
        return; // UI сейчас читает — пропускаем этот блок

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
    }
    snapshot.simTime = sim.time();
    snapshot.energyDrift = lastDrift;
    snapshot.voices = chain.activeVoices();
    snapshot.cpu = loadMeasurer.getLoadAsProportion();
}

SceneFieldParams ThreeBodyPadProcessor::getFieldParams() const
{
    return { pBand->load(), pField->load(), (int) pRoot->load() };
}

void ThreeBodyPadProcessor::copySnapshot (SceneSnapshot& out) const
{
    const juce::SpinLock::ScopedLockType lock (snapshotLock);
    out = snapshot;
}

// ── state ────────────────────────────────────────────────────────────────────

namespace {
juce::ValueTree moduleToTree (int index, const tb::ModuleSettings& m, int order)
{
    juce::ValueTree t ("Module");
    t.setProperty ("index", index, nullptr);
    t.setProperty ("order", order, nullptr);
    t.setProperty ("type", (int) m.type, nullptr);
    t.setProperty ("source", m.source, nullptr);
    t.setProperty ("volumeDb", m.volumeDb, nullptr);
    t.setProperty ("solo", m.solo, nullptr);
    t.setProperty ("mute", m.mute, nullptr);
    t.setProperty ("toOutput", m.toOutput, nullptr);
    t.setProperty ("decay", m.decay, nullptr);
    t.setProperty ("brightness", m.brightness, nullptr);
    t.setProperty ("focus", m.focus, nullptr);
    t.setProperty ("attack", m.attack, nullptr);
    t.setProperty ("release", m.release, nullptr);
    t.setProperty ("grainMs", m.grainMs, nullptr);
    t.setProperty ("spread", m.spread, nullptr);
    t.setProperty ("rangeOct", m.rangeOct, nullptr);
    t.setProperty ("bendAmount", m.bendAmount, nullptr);
    t.setProperty ("bendCurve", m.bendCurve, nullptr);
    t.setProperty ("bendResponse", m.bendResponse, nullptr);
    t.setProperty ("vibDepth", m.vibDepth, nullptr);
    t.setProperty ("vibRate", m.vibRate, nullptr);
    return t;
}

tb::ModuleSettings moduleFromTree (const juce::ValueTree& t)
{
    tb::ModuleSettings m;
    m.type = (tb::ModuleType) juce::jlimit (0, tb::kNumModuleTypes - 1, (int) t.getProperty ("type", 0));
    m.source = juce::jlimit (tb::kSourceInput, tb::kMaxBodies - 1, (int) t.getProperty ("source", tb::kSourceInput));
    m.volumeDb = juce::jlimit (tb::kVolumeMinDb, tb::kVolumeMaxDb, (float) t.getProperty ("volumeDb", m.volumeDb));
    m.solo = t.getProperty ("solo", m.solo);
    m.mute = t.getProperty ("mute", m.mute);
    m.toOutput = t.getProperty ("toOutput", m.toOutput);
    m.decay = t.getProperty ("decay", m.decay);
    m.brightness = t.getProperty ("brightness", m.brightness);
    m.focus = t.getProperty ("focus", m.focus);
    m.attack = t.getProperty ("attack", m.attack);
    m.release = t.getProperty ("release", m.release);
    m.grainMs = t.getProperty ("grainMs", m.grainMs);
    m.spread = t.getProperty ("spread", m.spread);
    m.rangeOct = t.getProperty ("rangeOct", m.rangeOct);
    m.bendAmount = t.getProperty ("bendAmount", m.bendAmount);
    m.bendCurve = t.getProperty ("bendCurve", m.bendCurve);
    m.bendResponse = t.getProperty ("bendResponse", m.bendResponse);
    m.vibDepth = t.getProperty ("vibDepth", m.vibDepth);
    m.vibRate = t.getProperty ("vibRate", m.vibRate);
    return m;
}
} // namespace

void ThreeBodyPadProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    juce::ValueTree sys ("System");
    sys.setProperty ("scenario", (int) config.scenario, nullptr);
    sys.setProperty ("randomize", config.randomize, nullptr);
    sys.setProperty ("seed", (juce::int64) config.seed, nullptr);
    for (int i = 0; i < baseSystem.count; ++i)
    {
        const auto& e = config.edits[(size_t) i];
        if (! (e.hasMass || e.hasSpeed || e.hasRole || e.hasScale))
            continue;
        juce::ValueTree b ("Body");
        b.setProperty ("index", i, nullptr);
        if (e.hasMass)  b.setProperty ("mass", e.mass, nullptr);
        if (e.hasSpeed) b.setProperty ("speed", e.speed, nullptr);
        if (e.hasRole)  b.setProperty ("role", (int) e.role, nullptr);
        if (e.hasScale) b.setProperty ("scale", e.scale, nullptr);
        sys.appendChild (b, nullptr);
    }
    for (int i = 0; i < tb::kMaxBodies; ++i)
        sys.appendChild (moduleToTree (i, config.modules[(size_t) i], config.order[(size_t) i]), nullptr);

    state.removeChild (state.getChildWithName ("System"), nullptr);
    state.appendChild (sys, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ThreeBodyPadProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto sys = state.getChildWithName ("System");
    state.removeChild (sys, nullptr);
    apvts.replaceState (state);

    config = {};
    if (sys.isValid())
    {
        config.scenario = (tb::Scenario) juce::jlimit (0, tb::kNumPadScenarios - 1, (int) sys.getProperty ("scenario", 0));
        config.randomize = (bool) sys.getProperty ("randomize", false);
        config.seed = (std::uint32_t) (juce::int64) sys.getProperty ("seed", 1);
        for (const auto& b : sys)
        {
            const int i = b.getProperty ("index", -1);
            if (b.hasType ("Module"))
            {
                if (i >= 0 && i < tb::kMaxBodies)
                {
                    config.modules[(size_t) i] = moduleFromTree (b);
                    config.order[(size_t) i] = b.getProperty ("order", i);
                }
                continue;
            }
            if (i < 0 || i >= tb::kMaxBodies) continue;
            auto& e = config.edits[(size_t) i];
            if (b.hasProperty ("mass"))  { e.hasMass = true;  e.mass = b.getProperty ("mass"); }
            if (b.hasProperty ("speed")) { e.hasSpeed = true; e.speed = b.getProperty ("speed"); }
            if (b.hasProperty ("role"))  { e.hasRole = true;  e.role = (tb::Role) juce::jlimit (0, 2, (int) b.getProperty ("role")); }
            if (b.hasProperty ("scale")) { e.hasScale = true; e.scale = b.getProperty ("scale"); }
        }
    }

    rebuildBaseSystem();
    updateTail();
    pushFullConfig();
    sendChangeMessage();
}

juce::AudioProcessorEditor* ThreeBodyPadProcessor::createEditor()
{
    return new ThreeBodyPadEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ThreeBodyPadProcessor();
}
