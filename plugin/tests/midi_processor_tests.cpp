// Headless-тесты процессора 3Body MIDI (через createPluginFilter, без хоста):
// MIDI-поток по блокам, баланс нот, пауза, смена сценария, bypass, транспорт, state.

#include <JuceHeader.h>
#include "../src/midi/MidiProcessor.h"
#if THREEBODY_SOUND
 #include "../src/midi/SoundBank.h"
#endif

#include <map>
#include <set>

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

// Что держит синт на каждом канале.
struct Listener
{
    std::map<int, std::multiset<int>> held;
    int noteOns = 0, noteOffs = 0, bends = 0, ccs = 0, ccOther = 0, badOff = 0, other = 0;

    void feed (const juce::MidiBuffer& midi, int blockSize)
    {
        int lastPos = 0;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            CHECK (meta.samplePosition >= 0 && meta.samplePosition < blockSize, "event outside the block");
            CHECK (meta.samplePosition >= lastPos, "events not ordered");
            lastPos = meta.samplePosition;
            const int ch = m.getChannel();
            if (m.isNoteOn()) { ++noteOns; held[ch].insert (m.getNoteNumber()); }
            else if (m.isNoteOff())
            {
                ++noteOffs;
                auto& s = held[ch];
                const auto it = s.find (m.getNoteNumber());
                if (it == s.end()) ++badOff; else s.erase (it);
            }
            else if (m.isPitchWheel()) ++bends;
            else if (m.isController())
            {
                ++ccs;
                const int n = m.getControllerNumber();
                if (n != 100 && n != 101 && n != 6 && n != 38) ++ccOther; // всё, кроме RPN
            }
            else ++other;
        }
    }

    int heldCount() const { int n = 0; for (const auto& [c, s] : held) n += (int) s.size(); return n; }
    int maxPerChannel() const { size_t n = 0; for (const auto& [c, s] : held) n = std::max (n, s.size()); return (int) n; }
};

struct FakePlayHead : juce::AudioPlayHead
{
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying (playing);
        p.setBpm (120.0);
        return p;
    }
};

static std::unique_ptr<ThreeBodyMidiProcessor> makeProcessor (double sr, int block)
{
    std::unique_ptr<ThreeBodyMidiProcessor> p (dynamic_cast<ThreeBodyMidiProcessor*> (createPluginFilter()));
    p->setRateAndBufferSizeDetails (sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

static void setParam (ThreeBodyMidiProcessor& p, const char* id, float plainValue)
{
    auto* prm = p.getAPVTS().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (plainValue));
}

static void run (ThreeBodyMidiProcessor& p, Listener& l, double seconds, int block, bool bypassed = false)
{
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    const int blocks = (int) (seconds * p.getSampleRate() / block);
    for (int b = 0; b < blocks; ++b)
    {
        buf.clear();
        midi.clear();
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0); // вход должен игнорироваться
        if (bypassed) p.processBlockBypassed (buf, midi);
        else p.processBlock (buf, midi);
        l.feed (midi, block);
        CHECK (buf.getMagnitude (0, block) <= 0.0f, "audio output must be silent");
    }
}

static void testBlocksAndBalance()
{
    for (int block : { 1, 17, 64, 512 })
    {
        auto p = makeProcessor (48000, block);
        p->loadScenario (tb::Scenario::StarPlanets, false);
        Listener l;
        run (*p, l, 3.0, block);
        std::printf ("block %3d: note-ons %d, offs %d, bends %d, cc %d, held %d\n",
                     block, l.noteOns, l.noteOffs, l.bends, l.ccs, l.heldCount());
        CHECK (l.noteOns > 0 && l.bends > 0 && l.ccs > 0, "block %d: no MIDI", block);
        CHECK (l.badOff == 0 && l.other == 0, "block %d: bad events", block);
        CHECK (l.maxPerChannel() <= 1, "block %d: chord on one channel", block);
        CHECK (l.heldCount() > 0, "block %d: nothing held", block);
        // бенд не шлётся чаще раза в 2 мс на канал
        const double bendsPerSec = l.bends / 3.0;
        CHECK (bendsPerSec < 16 * 520, "block %d: bend flood %.0f/s", block, bendsPerSec);

        // пауза: ноты держатся, новых нет
        setParam (*p, mid::run, 0.0f);
        Listener pause;
        pause.held = l.held;
        run (*p, pause, 1.0, block);
        CHECK (pause.noteOns == 0 && pause.heldCount() == l.heldCount(), "block %d: pause changed notes", block);
        setParam (*p, mid::run, 1.0f);

        // смена сценария: всё погашено до новых нот
        p->loadScenario (tb::Scenario::Figure8, false);
        Listener sw;
        sw.held = l.held;
        run (*p, sw, 0.5, block);
        CHECK (sw.badOff == 0 && sw.maxPerChannel() <= 1, "block %d: scenario switch left old notes", block);

        // bypass гасит всё
        Listener by;
        by.held = sw.held;
        run (*p, by, 0.1, block, true);
        CHECK (by.heldCount() == 0, "block %d: bypass left %d notes", block, by.heldCount());
    }
}

static void testMute()
{
    auto p = makeProcessor (48000, 256);
    setParam (*p, mid::outMode, 0.0f); // Channels: каналы извлекателям подряд с 1
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    run (*p, l, 0.5, 256);
    CHECK (! l.held[1].empty(), "body 1 (first extractor) plays on ch 1");
    p->setBodyMute (1, true);
    run (*p, l, 0.2, 256);
    CHECK (l.held[1].empty() && ! l.held[2].empty(), "mute body 1: ch 1 silent, others keep their channels and play");
    p->setBodySplit (1, true);
    p->resetSystem();
    CHECK (p->getConfig().edits[1].mute, "Reset keeps Mute");
    CHECK (p->getConfig().edits[1].split && p->channelMap().split[1], "Reset keeps Split");
    p->loadScenario (tb::Scenario::Figure8, false);
    CHECK (! p->getConfig().edits[1].mute, "new scenario clears Mute");
    CHECK (! p->getConfig().edits[1].split, "new scenario clears Split");
    std::printf ("mute ok\n");
}

// Транспорт хоста: Stop — ноты гаснут и тела замирают, Play — летят дальше с того же места.
static void testTransport()
{
    auto p = makeProcessor (48000, 256);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.heldCount() > 0, "playing: notes sound");
    SceneSnapshot a, b;
    p->copySnapshot (a);
    ph.playing = false;
    run (*p, l, 1.0, 256);
    p->copySnapshot (b);
    CHECK (l.heldCount() == 0, "stopped: all notes off (%d held)", l.heldCount());
    CHECK (a.simTime < b.simTime + 1e-9 && b.simTime - a.simTime < 0.2, "stopped: bodies freeze (t %.2f → %.2f)", a.simTime, b.simTime);
    ph.playing = true;
    run (*p, l, 0.5, 256);
    SceneSnapshot c;
    p->copySnapshot (c);
    CHECK (l.heldCount() > 0 && c.simTime > b.simTime, "play again: continue from the same place");
    CHECK (l.badOff == 0, "transport: events ok");
    p->setPlayHead (nullptr);
    std::printf ("transport ok\n");
}

// Значения зашиты (бенд ±1, без CC): CC не шлются.
static void testFixedValues()
{
    auto p = makeProcessor (48000, 256);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.heldCount() > 0, "fixed: notes play");
    CHECK (l.ccOther == 0, "fixed: %d CC besides RPN/MCM sent", l.ccOther);
    std::printf ("fixed values ok\n");
}

static void testMpe()
{
    auto p = makeProcessor (48000, 256);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    setParam (*p, mid::outMode, 1.0f);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.held[1].empty(), "MPE: nothing on master channel");
    CHECK (l.heldCount() > 0 && l.maxPerChannel() <= 1, "MPE: one note per member channel");
    std::printf ("mpe: held %d notes\n", l.heldCount());
}

static void testState()
{
    auto a = makeProcessor (48000, 256);
    a->loadScenario (tb::Scenario::DoubleBinary, false);
    a->setBodyRole (1, tb::Role::Carrier);
    a->setBodyScale (1, 2);
    a->setBodyMass (0, 3.5);
    a->setBodySplit (3, true);
    a->setBodyMute (3, true);
    a->setBodyFieldScale (0, 2.0);
    setParam (*a, mid::timeSpeed, 3.0f);
    setParam (*a, mid::root, 50.0f);
    juce::MemoryBlock mb;
    a->getStateInformation (mb);

    auto b = makeProcessor (48000, 256);
    b->setStateInformation (mb.getData(), (int) mb.getSize());
    const auto& c = b->getConfig();
    CHECK (c.scenario == tb::Scenario::DoubleBinary, "state: scenario");
    CHECK (c.edits[1].hasRole && c.edits[1].role == tb::Role::Carrier && c.edits[1].scale == 2, "state: body edits");
    CHECK (c.edits[3].split && b->getBaseSystem()[3].splitChannels && b->channelMap().split[3], "state: split by field");
    CHECK (c.edits[3].mute && ! c.edits[2].mute, "state: mute");
    CHECK (c.edits[0].hasField && std::abs (b->getBaseSystem()[0].fieldScale - 2.0) < 1e-9, "state: field size");
    CHECK (c.edits[0].hasMass && std::abs (c.edits[0].mass - 3.5) < 1e-9, "state: mass");
    CHECK (std::abs (b->getAPVTS().getRawParameterValue (mid::timeSpeed)->load() - 3.0f) < 1e-3, "state: time speed");
    CHECK ((int) b->getAPVTS().getRawParameterValue (mid::root)->load() == 50, "state: root");
    CHECK (std::string (b->getParameters()[0]->getName (32).toRawUTF8()) == "Time speed"
           && std::string (b->getParameters()[1]->getName (32).toRawUTF8()) == "Root", "first two parameters: Time speed, Root (Ableton X-Y pad)");
#if THREEBODY_SOUND
    const int panelParams = 7; // + Sound, Sound volume; ручки инструментов тел в DAW не выставляются
#else
    const int panelParams = 5;
#endif
    CHECK (b->getParameters().size() == panelParams, "only panel parameters are exposed (%d)", b->getParameters().size());
    Listener l;
    run (*b, l, 0.5, 256);
    CHECK (l.badOff == 0, "restored: events ok");
    std::printf ("state ok\n");
}

// Размер поля: авто под конструкцию, ползунок Field — множитель к нему.
static void testFieldSize()
{
    auto p = makeProcessor (48000, 256);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    setParam (*p, mid::run, 0.0f);
    run (*p, l, 0.05, 256);
    SceneSnapshot s1, s2;
    p->copySnapshot (s1);
    p->setBodyFieldScale (0, 1.5);
    run (*p, l, 0.05, 256);
    p->copySnapshot (s2);
    CHECK (s1.bodies[0].role == tb::Role::Carrier && s1.bodies[0].fieldRadius > 0, "auto field fitted");
    CHECK (std::abs (s2.bodies[0].fieldRadius / s1.bodies[0].fieldRadius - 1.5) < 1e-3,
           "field 150%%: radius %.2f → %.2f", s1.bodies[0].fieldRadius, s2.bodies[0].fieldRadius);
    p->resetSystem(); // Reset сбрасывает правки — снова авто
    run (*p, l, 0.05, 256);
    p->copySnapshot (s2);
    CHECK (std::abs (s2.bodies[0].fieldRadius - s1.bodies[0].fieldRadius) < 1e-3, "reset → auto field");
    std::printf ("field size ok\n");
}


// Ручки орбиты: правка тела и макро сохраняются в проекте; Reset — к сценарию.
static void testOrbitState()
{
    auto a = makeProcessor (48000, 256);
    a->loadScenario (tb::Scenario::MusComet, false);
    CHECK (a->hasOrbitKnobs() && a->nominalOrbit (1).valid && a->getBaseSystem()[0].orbitRoot,
           "comet: own knobs on the comet, the sun's knobs drive orbits around it");
    a->setBodyOrbit (1, 0.3, 0.8);
    Listener l;
    run (*a, l, 1.0, 256);
    juce::MemoryBlock mb;
    a->getStateInformation (mb);
    auto b = makeProcessor (48000, 256);
    b->setStateInformation (mb.getData(), (int) mb.getSize());
    const auto& e = b->getConfig().edits[1];
    CHECK (e.hasOrbit && std::abs (e.orbitShape - 0.3) < 1e-9 && std::abs (e.orbitSize - 0.8) < 1e-9, "state: orbit knobs");
    run (*b, l, 0.5, 256);
    CHECK (l.badOff == 0, "orbit: events ok");
    a->loadScenario (tb::Scenario::BtwTwoStar8, false);
    CHECK (a->hasOrbitKnobs() && ! a->nominalOrbit (0).valid && ! a->getBaseSystem()[0].orbitRoot, "spinning star: no knobs");
    // ручки центрального тела ведут орбиты вокруг него
    auto c = makeProcessor (48000, 256);
    c->loadScenario (tb::Scenario::MusComet, false);
    run (*c, l, 0.2, 256);
    SceneSnapshot s0, s1;
    c->copySnapshot (s0);
    c->setBodyOrbit (0, -0.4, 1.0);
    run (*c, l, 0.2, 256);
    c->copySnapshot (s1);
    CHECK (s0.bodies[1].targetE > 0.8f && std::abs (s1.bodies[1].targetE - (s0.bodies[1].targetE - 0.4f)) < 0.02f,
           "sun Sh -0.4 → comet target e %.2f → %.2f", s0.bodies[1].targetE, s1.bodies[1].targetE);
    std::printf ("orbit state ok\n");
}

// Ноты поля носителя и Space сохраняются в проекте и доходят до снимка.
static void testFieldNotes()
{
    auto a = makeProcessor (48000, 256);
    a->loadScenario (tb::Scenario::MusComet, false);
    tb::FieldNotes n;
    n.octaves = 2; n.shift = -1; n.root = 50; n.inverted = true; n.customMask = 0x0091; n.curve[1] = 0.1f;
    a->setBodyNotes (0, n);
    a->setBodyScale (0, tb::kCustomScale);
    a->setSpaceMode (tb::SpaceMode::Sequence);
    a->setSpaceOver (true);
    a->setBodyScale (ThreeBodyMidiProcessor::kSpace, 2);
    Listener l;
    run (*a, l, 0.3, 256);
    SceneSnapshot s;
    a->copySnapshot (s);
    CHECK (s.bodies[0].rings.last == 6, "custom 3 notes × 2 octaves → 7 rings (got %d)", s.bodies[0].rings.last + 1);
    CHECK (s.bodies[0].rings.note[0] == 50 - 12 + 24, "inverted, shifted: top note at the carrier (%d)", s.bodies[0].rings.note[0]);
    CHECK (s.spaceMode == tb::SpaceMode::Sequence && s.spaceRings.last == 7 && s.spaceRings.edge[8] > 30, "space rings, natural minor");
    juce::MemoryBlock mb;
    a->getStateInformation (mb);
    auto b = makeProcessor (48000, 256);
    b->setStateInformation (mb.getData(), (int) mb.getSize());
    const auto& e = b->getConfig().edits[0];
    CHECK (e.hasNotes && e.notes.octaves == 2 && e.notes.shift == -1 && e.notes.root == 50 && e.notes.inverted
           && e.notes.customMask == 0x0091 && std::abs (e.notes.curve[1] - 0.1f) < 1e-4, "state: field notes");
    CHECK (b->getConfig().spaceMode == tb::SpaceMode::Sequence && b->getConfig().spaceOver && b->getConfig().space.scale == 2, "state: space");
    std::printf ("field notes ok\n");
}

#if THREEBODY_SOUND
// Встроенный звук: свой синт у каждой пары «извлекатель + поле»; две кометы одного Солнца — два синта,
// комета в двух полях — два своих; Stop гасит; тип, пресет и ручки пар — в состоянии плагина.
static void testSound()
{
    using SB = SoundBank;
    auto p = makeProcessor (48000, 256);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    p->loadScenario (tb::Scenario::MusCanon, false); // Солнце + 3 кометы
    auto& bank = p->soundBank();
    juce::AudioBuffer<float> buf (2, 256);
    juce::MidiBuffer midi;
    int sounded[tb::kMaxBodies][SB::kFields] {};
    int together = 0; // блоков, где у одного тела звучат два его синта (в двух полях)
    auto render = [&] (ThreeBodyMidiProcessor& proc, double seconds, float& peak, double& energy, int& wrong)
    {
        peak = 0; energy = 0; wrong = 0;
        auto& bk = proc.soundBank();
        const auto& sys = proc.getBaseSystem();
        for (int b = 0; b < (int) (seconds * 48000 / 256); ++b)
        {
            buf.clear(); midi.clear();
            proc.processBlock (buf, midi);
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < 256; ++k)
                {
                    const float v = buf.getSample (c, k);
                    CHECK (std::isfinite (v), "sound: NaN / inf");
                    peak = std::max (peak, std::abs (v));
                    energy += (double) v * v;
                }
            for (int i = 0; i < tb::kMaxBodies; ++i)
            {
                int fieldsSounding = 0;
                for (int f = 0; f < SB::kFields; ++f)
                {
                    if (bk.activeVoices (i, f) == 0) continue;
                    ++sounded[i][f];
                    const bool fieldOk = f == SB::kSpaceField || (f < sys.count && sys[f].role == tb::Role::Carrier);
                    if (i >= sys.count || sys[i].role != tb::Role::Extractor || ! fieldOk) ++wrong;
                    if (f != SB::kSpaceField) ++fieldsSounding;
                }
                if (fieldsSounding >= 2) ++together;
            }
        }
    };
    float peak; double energy; int wrong;
    render (*p, 1.0, peak, energy, wrong);
    CHECK (peak == 0.0f, "sound off by default: silent (%.3g)", (double) peak);

    setParam (*p, mid::sound, 1.0f);
    render (*p, 6.0, peak, energy, wrong);
    const double rms = std::sqrt (energy / (6.0 * 48000 * 2));
    int comets = 0;
    for (int i = 1; i <= 3; ++i) comets += sounded[i][0] > 0 ? 1 : 0;
    std::printf ("  sound: Canon peak %.2f, rms %.1f dB, comets in their own synths: %d\n", (double) peak,
                 20 * std::log10 (rms + 1e-12), comets);
    CHECK (rms > 1e-3 && peak <= 1.0f, "sound on: audible and not clipping (peak %.2f)", (double) peak);
    CHECK (wrong == 0, "sound: only extractor + field synths play (%d)", wrong);
    CHECK (comets == 3, "sound: each comet plays its own synth in the Sun's field (%d)", comets);
    // у системы — свой набор синтов: соседние тела получают разные инструменты
    CHECK (bank.typeOf (1, 0) != bank.typeOf (2, 0)
           || bank.presetOf (1, 0, bank.typeOf (1, 0)) != bank.presetOf (2, 0, bank.typeOf (2, 0)),
           "sound: neighbours get different instruments by default");

    // Stop: ноты гаснут, хвосты доигрывают и затихают
    ph.playing = false;
    render (*p, 10.0, peak, energy, wrong);
    int held = 0;
    for (int i = 0; i < tb::kMaxBodies; ++i)
        for (int f = 0; f < SB::kFields; ++f) held += bank.activeVoices (i, f);
    CHECK (held == 0, "sound: Stop releases every synth (%d voices)", held);
    ph.playing = true;

    // состояние: тип, пресет и ручка синта пары
    bank.setType (1, 0, SB::Noise);
    bank.applyPreset (1, 0, SB::Noise, 10);
    bank.params (1, 0, SB::Noise).getParameter ("sn_macro")->setValueNotifyingHost (0.9f);
    juce::MemoryBlock mb;
    p->getStateInformation (mb);
    auto q = makeProcessor (48000, 256);
    q->setStateInformation (mb.getData(), (int) mb.getSize());
    auto& qb = q->soundBank();
    CHECK (qb.typeOf (1, 0) == SB::Noise && qb.presetOf (1, 0, SB::Noise) == 10
           && std::abs (qb.params (1, 0, SB::Noise).getParameter ("sn_macro")->getValue() - 0.9f) < 1e-3,
           "sound state: type %d, preset %d", qb.typeOf (1, 0), qb.presetOf (1, 0, SB::Noise));
    CHECK (qb.typeOf (2, 0) == bank.typeOf (2, 0) && qb.presetOf (2, 0, bank.typeOf (2, 0)) == bank.presetOf (2, 0, bank.typeOf (2, 0)),
           "sound state: other pairs untouched");
    CHECK (q->getAPVTS().getRawParameterValue (mid::sound)->load() > 0.5f, "sound state: Sound on");

    // сменили синт пары на ходу: новый сразу играет звучащую ноту
    q->loadScenario (tb::Scenario::MusCanon, false);
    q->setPlayHead (&ph);
    render (*q, 2.0, peak, energy, wrong);
    qb.setType (1, 0, SB::VA);
    render (*q, 1.0, peak, energy, wrong);
    CHECK (qb.activeVoices (1, 0) > 0 && peak > 1e-3f, "sound: switching a pair's synth keeps its notes playing");
    q->setPlayHead (nullptr);
    p->setPlayHead (nullptr);

    // два поля: комета вокруг пары звёзд — в обоих полях сразу, играет два своих синта
    {
        auto r = makeProcessor (48000, 256);
        r->setPlayHead (&ph);
        setParam (*r, mid::sound, 1.0f);
        r->loadScenario (tb::Scenario::MusChords, false);
        together = 0;
        render (*r, 4.0, peak, energy, wrong);
        CHECK (together > 0 && wrong == 0, "sound: a body in two fields plays its two synths (%d blocks)", together);
        r->setPlayHead (nullptr);
    }

    // Sound включили на паузе: ноты уже держатся — синты их слышат сразу
    {
        auto r = makeProcessor (48000, 256);
        setParam (*r, mid::run, 0.0f);
        r->loadScenario (tb::Scenario::MusCanon, false);
        juce::AudioBuffer<float> b2 (2, 256);
        juce::MidiBuffer m2;
        for (int k = 0; k < 100; ++k) { b2.clear(); m2.clear(); r->processBlock (b2, m2); }
        setParam (*r, mid::sound, 1.0f);
        float pk = 0;
        for (int k = 0; k < 200; ++k) { b2.clear(); m2.clear(); r->processBlock (b2, m2); pk = std::max (pk, b2.getMagnitude (0, 256)); }
        int voices = 0;
        for (int i = 0; i < tb::kMaxBodies; ++i)
            for (int f = 0; f < SB::kFields; ++f) voices += r->soundBank().activeVoices (i, f);
        CHECK (voices > 0 && pk > 1e-3f, "sound on while paused: held notes play (%d voices, peak %.3g)", voices, (double) pk);
    }

    // много звучащих пар: сумма не перегружает выход; нагрузка (блок 64) со звуком и без
    for (auto sc : { tb::Scenario::MusEnsemble, tb::Scenario::Swarm, tb::Scenario::SolarSystem, tb::Scenario::BtwTriangle })
    {
        double ms[2] {};
        float pk = 0;
        for (int on = 0; on < 2; ++on)
        {
            auto r = makeProcessor (48000, 64);
            r->loadScenario (sc, false);
            setParam (*r, mid::sound, (float) on);
            juce::AudioBuffer<float> b2 (2, 64);
            juce::MidiBuffer m2;
            const int blocks = 8 * 48000 / 64;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            for (int k = 0; k < blocks; ++k)
            {
                b2.clear(); m2.clear();
                r->processBlock (b2, m2);
                if (on) pk = std::max ({ pk, b2.getMagnitude (0, 0, 64), b2.getMagnitude (1, 0, 64) });
            }
            ms[on] = (juce::Time::getMillisecondCounterHiRes() - t0) / 8.0; // мс на секунду звука
        }
        std::printf ("  sound %-20s peak %.2f, CPU %.1f ms/s off, %.1f ms/s on (%.1f%% of a core)\n",
                     tb::scenarioLabel (sc), (double) pk, ms[0], ms[1], ms[1] / 10.0);
        CHECK (pk <= 1.0f, "%s: sound output over 0 dBFS (%.2f)", tb::scenarioLabel (sc), (double) pk);
    }
    // Orbit: чтение из кольцевого буфера не выходит за его конец; невозможные числа не застревают в синте
    {
        for (int len : { 2408, 76808 })
            for (int w = 0; w < len; w += 7)
                for (float eps : { 0.0f, 1.0e-6f, 1.0e-4f, 1.0e-3f, 0.5f })
                {
                    const float at = orbit::detail::ringPos (w, (float) w + eps, len);
                    if (! (at >= 0.0f && at < (float) len)) { CHECK (false, "orbit: ring read at %g of %d", (double) at, len); }
                }
        const auto& choir = orbit::presets()[44]; // Silk Choir
        orbit::Synth synth;
        synth.prepare (48000.0);
        synth.setPreset (&choir);
        const auto ctl = orbit::defaultControls (choir);
        orbit::Motion m; m.pos[0] = 3; m.vel[2] = 1; m.blockSeconds = 256.0 / 48000.0;
        float l[256], r[256]; bool finite = true; float peakAfter = 0;
        for (int k = 0; k < 800; ++k)
        {
            auto mm = m;
            if (k == 100) mm.pos[0] = std::numeric_limits<double>::quiet_NaN();
            if (k == 120) mm.vel[0] = std::numeric_limits<double>::infinity();
            synth.beginBlock (ctl, mm);
            if (k % 200 == 0) synth.noteOn (60 + k / 200, k == 200 ? std::numeric_limits<float>::quiet_NaN() : 0.8f);
            synth.render (l, r, 256);
            for (int i = 0; i < 256; ++i)
            {
                finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
                if (k > 500) peakAfter = std::max (peakAfter, std::abs (l[i]));
            }
        }
        CHECK (finite, "orbit: NaN in, finite sound out");
        CHECK (peakAfter > 0.01f, "orbit: sound returns after NaN (peak %g)", (double) peakAfter);
    }
    std::printf ("sound ok\n");
}
#endif

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    testBlocksAndBalance();
    testMute();
    testTransport();
    testFixedValues();
    testMpe();
    testState();
    testFieldSize();
    testOrbitState();
    testFieldNotes();
#if THREEBODY_SOUND
    testSound();
#endif
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
