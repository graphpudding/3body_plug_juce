// Headless-тесты процессора 3Body MIDI (через createPluginFilter, без хоста):
// MIDI-поток по блокам, баланс нот, пауза, смена сценария, bypass, транспорт, state.

#include <JuceHeader.h>
#include "../src/midi/MidiProcessor.h"
#if THREEBODY_SOUND
 #include "../src/midi/SoundBank.h"
#endif

#include <functional>
#include <map>
#include <set>
#include <thread>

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

// Параметры хоста (HostControl.h): 16 слотов тел и Space
static constexpr int kHostParams = tb::kMaxBodies * hostctl::kBodyProps + hostctl::kSpaceProps;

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
        // без встроенного звука аудиовыход — тишина
        if (p.getAPVTS().getRawParameterValue (mid::sound) == nullptr || p.getAPVTS().getRawParameterValue (mid::sound)->load() < 0.5f)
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
#if THREEBODY_SOUND
    CHECK (std::string (b->getParameters()[0]->getName (32).toRawUTF8()) == "Time speed"
           && std::string (b->getParameters()[1]->getName (32).toRawUTF8()) == "Sound volume",
           "first two parameters: Time speed, Sound volume (Ableton X-Y pad)");
    const int panelParams = 5 + kHostParams; // Time speed, Sound volume, Sound, Output, Run + сцена; ручки синтов — не в DAW
#else
    const int panelParams = 3 + kHostParams;
#endif
    CHECK (b->getAPVTS().getParameter ("root") == nullptr && b->getAPVTS().getParameter ("scale") == nullptr,
           "old global Root / Scale are gone");
    CHECK (b->getParameters().size() == panelParams, "only panel parameters are exposed (%d)", b->getParameters().size());
    Listener l;
    run (*b, l, 0.5, 256);
    CHECK (l.badOff == 0, "restored: events ok");
    std::printf ("state ok\n");
}

// Размер поля: авто под конструкцию, ползунок Field — множитель к нему.

static std::uint64_t midiHashOf (ThreeBodyMidiProcessor& p, double seconds)
{
    FakePlayHead ph;
    p.setPlayHead (&ph);
    juce::AudioBuffer<float> buf (2, 256);
    juce::MidiBuffer midi;
    std::uint64_t h = 1469598103934665603ull;
    for (int b = 0; b < (int) (seconds * p.getSampleRate() / 256); ++b)
    {
        buf.clear(); midi.clear();
        p.processBlock (buf, midi);
        for (const auto m : midi)
        {
            const auto mm = m.getMessage();
            h = (h ^ (std::uint64_t) m.samplePosition) * 1099511628211ull;
            for (int k = 0; k < mm.getRawDataSize(); ++k) h = (h ^ mm.getRawData()[k]) * 1099511628211ull;
        }
    }
    p.setPlayHead (nullptr);
    return h;
}

static float hostValue (ThreeBodyMidiProcessor& p, const juce::String& id) { return p.getAPVTS().getRawParameterValue (id)->load(); }

// Правка из хоста играет так же, как та же правка из UI; UI пишет в параметры; хост → проект; имена — по сцене
static void testHostParams()
{
    using namespace hostctl;
    const auto sc = tb::Scenario::StarPlanets;
    auto ui = makeProcessor (48000, 256), hostP = makeProcessor (48000, 256);
    ui->loadScenario (sc, false);
    hostP->loadScenario (sc, false);
    const auto& scene = ui->getConfig().scene;
    CHECK (scene.count >= 3, "host: scene bodies %d", scene.count);

    // имена: слот — тело сцены; пустой слот — прочерк
    const auto name0 = hostP->getAPVTS().getParameter (bodyId (0, Mass))->getName (64);
    CHECK (name0.contains (hostP->getBaseSystem()[0].name) && name0.endsWith ("Mass"), "host: slot name '%s'", name0.toRawUTF8());
    CHECK (! hostP->getAPVTS().getParameter (bodyId (15, Mass))->getName (64).contains (hostP->getBaseSystem()[0].name), "host: empty slot name");

    // при выборе сцены — «как в сцене»
    CHECK (std::abs (hostValue (*hostP, bodyId (1, Mass)) - 1.0f) < 1e-4f && hostValue (*hostP, bodyId (1, Transpose)) == 0.0f
           && (int) hostValue (*hostP, bodyId (0, Scale)) == scaleToChoice (scene.scale[0], mid::defaultScaleIndex),
           "host: neutral after scene load");

    // одни и те же правки: в UI — через API, в хосте — параметрами
    const int planet = 1, carrier = 0;
    ui->setBodyMass (planet, scene.mass[planet] * 2.0);
    setParam (*hostP, bodyId (planet, Mass).toRawUTF8(), 2.0f);
    // дробные значения параметр хранит в float через 0…1: UI берёт ровно то, что отдал параметр
    setParam (*hostP, bodyId (carrier, Rings).toRawUTF8(), 1.5f);
    ui->setBodyFieldScale (carrier, (double) hostValue (*hostP, bodyId (carrier, Rings)));
    setParam (*hostP, bodyId (2, Shape).toRawUTF8(), 0.2f);
    setParam (*hostP, bodyId (2, Size).toRawUTF8(), 1.3f);
    {
        const double sh = (double) hostValue (*hostP, bodyId (2, Shape)), sz = (double) hostValue (*hostP, bodyId (2, Size));
        ui->setBodyOrbit (2, scene.orbitRoot[2] ? sh : scene.shape0[2] + sh, sz);
    }
    ui->setBodyTranspose (planet, 5);
    setParam (*hostP, bodyId (planet, Transpose).toRawUTF8(), 5.0f);
    ui->setBodyScale (carrier, 0);
    setParam (*hostP, bodyId (carrier, Scale).toRawUTF8(), 0.0f);
    {
        auto n = ui->getBaseSystem()[carrier].notes;
        n.root = 50; n.octaves = 2; n.shift = -1; n.inverted = true;
        ui->setBodyNotes (carrier, n);
    }
    setParam (*hostP, bodyId (carrier, Root).toRawUTF8(), 50.0f);
    setParam (*hostP, bodyId (carrier, Octaves).toRawUTF8(), 2.0f);
    setParam (*hostP, bodyId (carrier, Shift).toRawUTF8(), -1.0f);
    setParam (*hostP, bodyId (carrier, High).toRawUTF8(), 1.0f);
    ui->setSpaceMode (tb::SpaceMode::Sequence);
    setParam (*hostP, spaceId (SMode).toRawUTF8(), 2.0f);
    setParam (*hostP, spaceId (SRings).toRawUTF8(), 0.8f);
    ui->setBodyFieldScale (ThreeBodyMidiProcessor::kSpace, (double) hostValue (*hostP, spaceId (SRings)));

    // UI → хост: параметры показывают правки
    CHECK (std::abs (hostValue (*ui, bodyId (planet, Mass)) - 2.0f) < 1e-3f && hostValue (*ui, bodyId (planet, Transpose)) == 5.0f
           && (int) hostValue (*ui, bodyId (carrier, Root)) == 50 && (int) hostValue (*ui, spaceId (SMode)) == 2,
           "host: UI edits are written to the host parameters");

    // играет одинаково (хост — без message thread: только аудиопоток, как в оффлайн-рендере)
    const auto hu = midiHashOf (*ui, 6.0), hh = midiHashOf (*hostP, 6.0);
    CHECK (hu == hh, "host: parameters play like the same UI edits");

    // хост → config (таймер) → проект: сохранённый проект играет так же
    hostP->syncHostParams();
    const auto& ce = hostP->getConfig().edits;
    CHECK (ce[planet].hasMass && std::abs (ce[planet].mass - scene.mass[planet] * 2.0) < 1e-3 * scene.mass[planet]
           && ce[planet].transpose == 5 && ce[carrier].hasNotes && ce[carrier].notes.root == 50
           && hostP->getConfig().spaceMode == tb::SpaceMode::Sequence, "host: parameters reach the config");
    juce::MemoryBlock mb;
    hostP->getStateInformation (mb);
    auto again = makeProcessor (48000, 256);
    again->setStateInformation (mb.getData(), (int) mb.getSize());
    auto ref = makeProcessor (48000, 256);
    ref->setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (midiHashOf (*again, 4.0) == midiHashOf (*ref, 4.0), "host: saved project plays deterministically");
    CHECK (std::abs (hostValue (*again, bodyId (planet, Mass)) - 2.0f) < 1e-3f, "host: parameters restored with the project");

    // смена сцены: параметры — «как в новой сцене», имена — её тела
    again->loadScenario (tb::Scenario::MusCanon, false);
    CHECK (std::abs (hostValue (*again, bodyId (planet, Mass)) - 1.0f) < 1e-4f && hostValue (*again, bodyId (planet, Transpose)) == 0.0f,
           "host: neutral after scene change");
    CHECK (again->getAPVTS().getParameter (bodyId (0, Mass))->getName (64).contains (again->getBaseSystem()[0].name), "host: names follow the scene");

    // Reset: масса и ноты — к сцене, Mute и транспонирование остаются (как в UI)
    setParam (*again, bodyId (1, Mute).toRawUTF8(), 1.0f);
    setParam (*again, bodyId (1, Mass).toRawUTF8(), 3.0f);
    again->syncHostParams();
    again->resetSystem();
    CHECK (hostValue (*again, bodyId (1, Mute)) > 0.5f && std::abs (hostValue (*again, bodyId (1, Mass)) - 1.0f) < 1e-4f,
           "host: Reset keeps Mute, resets Mass");
    std::printf ("host params ok\n");
}

// Значения из хоста плагин обратно в хост не пишет: правка в UI другого тела не сбрасывает автоматизацию,
// синхронизация не шлёт уведомлений, значение у предела (Shape) не дёргается каждый тик
struct ParamCounter : juce::AudioProcessorListener
{
    int changes = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changes; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
};

static void testHostNoWriteBack()
{
    using namespace hostctl;
    auto p = makeProcessor (48000, 256);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    const auto& scene = p->getConfig().scene;
    // тело с орбитой не у центра; Shape — в ту сторону, где форма упрётся в предел
    int orb = -1;
    for (int i = 0; i < scene.count && orb < 0; ++i) if (! scene.orbitRoot[(size_t) i] && scene.shape0[(size_t) i] > 0) orb = i;
    CHECK (orb >= 0, "no-write-back: no orbiting body");
    if (orb < 0) return;
    const float shapeEdge = scene.shape0[(size_t) orb] < 0.5 ? -0.5f : 0.5f;

    setParam (*p, bodyId (1, Mass).toRawUTF8(), 2.0f);
    setParam (*p, bodyId (orb, Shape).toRawUTF8(), shapeEdge);
    ParamCounter counter;
    p->addListener (&counter);

    // правка в UI другого свойства до синхронизации — масса из хоста цела
    p->setBodyTranspose (2, 3);
    CHECK (std::abs (hostValue (*p, bodyId (1, Mass)) - 2.0f) < 1e-3f, "no-write-back: UI edit kept the host's Mass (%.3f)",
           hostValue (*p, bodyId (1, Mass)));
    CHECK (counter.changes == 1, "no-write-back: UI edit notified %d parameters (want 1: its own)", counter.changes);

    counter.changes = 0;
    for (int k = 0; k < 4; ++k) p->syncHostParams();
    CHECK (counter.changes == 0, "no-write-back: sync wrote %d parameters back to the host", counter.changes);
    CHECK (std::abs (hostValue (*p, bodyId (orb, Shape)) - shapeEdge) < 1e-4f, "no-write-back: clamped Shape left as the host set it");
    const auto e1 = p->getConfig().edits[(size_t) orb];
    p->syncHostParams();
    const auto e2 = p->getConfig().edits[(size_t) orb];
    CHECK (e1.hasOrbit && e1.orbitShape == e2.orbitShape && e1.orbitSize == e2.orbitSize, "no-write-back: clamped Shape settles");
    CHECK (std::abs (p->getConfig().edits[1].mass - scene.mass[1] * 2.0) < 1e-3 * scene.mass[1], "no-write-back: Mass reached the config");

    // аудиопоток: после применения правка не дёргается (иначе — пересчёт каждый блок)
    Listener l;
    FakePlayHead ph;
    p->setPlayHead (&ph);
    run (*p, l, 0.5, 256);
    p->setPlayHead (nullptr);
    CHECK (counter.changes == 0, "no-write-back: audio wrote %d parameters", counter.changes);
    p->removeListener (&counter);
    std::printf ("host no write-back ok\n");
}

// Значения параметров в проекте, которые не успели попасть в правки (headless-хост: таймер не сработал до
// сохранения), после загрузки играют — а не сбрасываются в «как в сцене». Старые проекты без параметров тел — как раньше.
// Жест окна (зажата мышь / открыт список): правки одного параметра — одним жестом для DAW (запись в режиме Touch);
// без жеста — каждая правка своим коротким жестом
struct GestureCounter : juce::AudioProcessorListener
{
    int begins = 0, ends = 0, changes = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changes; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++begins; }
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++ends; }
};

static void testUiGesture()
{
    auto p = makeProcessor (48000, 256);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    GestureCounter g;
    p->addListener (&g);
    p->beginUiGesture();
    for (int t = 1; t <= 5; ++t) p->setBodyTranspose (1, t); // как перетаскивание ползунка
    CHECK (g.begins == 1 && g.ends == 0 && g.changes == 5, "gesture: drag - begins %d ends %d changes %d", g.begins, g.ends, g.changes);
    p->endUiGesture();
    CHECK (g.begins == 1 && g.ends == 1, "gesture: closed once (ends %d)", g.ends);
    g = {};
    p->setBodyTranspose (1, 0);
    p->setBodyTranspose (1, 2);
    CHECK (g.begins == 2 && g.ends == 2, "gesture: without a window gesture each edit is its own (%d/%d)", g.begins, g.ends);
    p->removeListener (&g);
    std::printf ("ui gesture ok\n");
}

static void testHostParamsLoad()
{
    using namespace hostctl;
    const auto sc = tb::Scenario::StarPlanets;
    struct Case { const char* name; std::function<void (ThreeBodyMidiProcessor&)> ui, host; };
    std::vector<Case> cases {
        { "transpose", [] (auto& p) { p.setBodyTranspose (1, 7); }, [] (auto& p) { setParam (p, bodyId (1, Transpose).toRawUTF8(), 7.0f); } },
        { "mute", [] (auto& p) { p.setBodyMute (1, true); }, [] (auto& p) { setParam (p, bodyId (1, Mute).toRawUTF8(), 1.0f); } },
        { "scale", [] (auto& p) { p.setBodyScale (0, 0); }, [] (auto& p) { setParam (p, bodyId (0, Scale).toRawUTF8(), 0.0f); } },
        { "root", [] (auto& p) { auto n = p.getBaseSystem()[0].notes; n.root = 53; p.setBodyNotes (0, n); },
                  [] (auto& p) { setParam (p, bodyId (0, Root).toRawUTF8(), 53.0f); } },
        { "mass", [] (auto& p) { p.setBodyMass (1, p.getConfig().scene.mass[1] * 2.0); }, [] (auto& p) { setParam (p, bodyId (1, Mass).toRawUTF8(), 2.0f); } },
        { "space", [] (auto& p) { p.setSpaceMode (tb::SpaceMode::Sequence); }, [] (auto& p) { setParam (p, spaceId (SMode).toRawUTF8(), 2.0f); } },
    };
    for (auto& c : cases)
    {
        auto ref = makeProcessor (48000, 256);
        ref->loadScenario (sc, false);
        c.ui (*ref);
        auto saved = makeProcessor (48000, 256);
        saved->loadScenario (sc, false);
        c.host (*saved); // без syncHostParams: правки сцены этого значения не знают
        juce::MemoryBlock mb;
        saved->getStateInformation (mb);
        auto loaded = makeProcessor (48000, 256);
        loaded->setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (midiHashOf (*loaded, 6.0) == midiHashOf (*ref, 6.0), "host load: %s from the project plays", c.name);
        // и параметры, и правки — как у той же правки из UI (Space на этой сцене за 6 с не звучит — по звуку не видно)
        for (int k = 0; k < loaded->getAPVTS().processor.getParameters().size(); ++k)
        {
            auto* lp = dynamic_cast<juce::RangedAudioParameter*> (loaded->getParameters()[k]);
            auto* rp = dynamic_cast<juce::RangedAudioParameter*> (ref->getParameters()[k]);
            if (lp != nullptr && rp != nullptr && std::abs (lp->getValue() - rp->getValue()) > 1e-4f)
            { CHECK (false, "host load: %s: parameter %s differs", c.name, lp->getParameterID().toRawUTF8()); break; }
        }
        CHECK (loaded->getConfig().spaceMode == ref->getConfig().spaceMode, "host load: %s: Space mode", c.name);
    }
    std::printf ("host params load ok\n");
}

// Два сброса. ↺ у Play (restartSystem): тела — на старт сцены, все настройки и параметры DAW остаются.
// «Сбросить всё» (resetAll): сцена, Space, синты и общие ручки — как у только что открытого плагина.
static void testRestartAndResetAll()
{
    using namespace hostctl;
    const auto sc = tb::Scenario::StarPlanets;
    auto edit = [] (ThreeBodyMidiProcessor& q)
    {
        q.setBodyMass (1, q.getBaseSystem()[1].mass * 2.0);
        q.setBodyMute (0, true);
        q.setBodyTranspose (1, 5);
        q.setSpaceMode (tb::SpaceMode::Fill);
        setParam (q, mid::timeSpeed, 3.0f);
        setParam (q, mid::soundVolume, -20.0f);
    };
    auto positions = [] (ThreeBodyMidiProcessor& q)
    {
        SceneSnapshot snap;
        q.copySnapshot (snap);
        std::vector<float> v;
        for (int i = 0; i < snap.count; ++i) { v.push_back (snap.bodies[i].x); v.push_back (snap.bodies[i].y); v.push_back (snap.bodies[i].z); }
        return v;
    };
    Listener l;

    // ↺: правки на месте, система — со старта (как у той же сцены с теми же правками, ещё не летавшей)
    auto p = makeProcessor (48000, 256), ref = makeProcessor (48000, 256);
    p->loadScenario (sc, false); ref->loadScenario (sc, false);
    edit (*p); edit (*ref);
    run (*p, l, 2.0, 256);
    const float massParam = hostValue (*p, bodyId (1, Mass));
    p->restartSystem();
    ref->restartSystem();
    setParam (*p, mid::run, 0.0f); setParam (*ref, mid::run, 0.0f);
    run (*p, l, 0.01, 256); run (*ref, l, 0.01, 256);
    const auto& c = p->getConfig();
    CHECK (c.edits[1].hasMass && c.edits[0].mute && c.edits[1].transpose == 5 && c.spaceMode == tb::SpaceMode::Fill,
           "restart: edits kept");
    CHECK (std::abs (hostValue (*p, bodyId (1, Mass)) - massParam) < 1e-5f && std::abs (massParam - 2.0f) < 1e-3f,
           "restart: host Mass kept (%.3f)", massParam);
    CHECK (std::abs (hostValue (*p, mid::timeSpeed) - 3.0f) < 1e-3f, "restart: time speed kept");
    {
        const auto a = positions (*p), b = positions (*ref);
        bool same = a.size() == b.size() && ! a.empty();
        for (size_t k = 0; same && k < a.size(); ++k) same = std::abs (a[k] - b[k]) < 1e-4f;
        CHECK (same, "restart: bodies back at the start");
    }

    // «сбросить всё»: как свежий плагин с этой сценой
    auto fresh = makeProcessor (48000, 256);
    fresh->loadScenario (sc, false);
    auto q = makeProcessor (48000, 256);
    q->loadScenario (sc, false);
    edit (*q);
    setParam (*q, mid::outMode, 0.0f);
#if THREEBODY_SOUND
    {
        const auto first = q->soundBank().saveState().getChild (0); // пара, что уже есть в сцене
        const int b = first.getProperty ("body"), f = first.getProperty ("field");
        auto& bank = q->soundBank();
        bank.setType (b, f, (bank.typeOf (b, f) + 1) % SoundBank::kNumTypes);
        bank.applyPreset (b, f, bank.typeOf (b, f), 3);
        for (auto* prm : bank.params (b, f, SoundBank::VA).processor.getParameters())
            prm->setValueNotifyingHost (prm->getDefaultValue() > 0.5f ? 0.1f : 0.9f); // все ручки VA — не по умолчанию
    }
    CHECK (! q->soundBank().saveState().isEquivalentTo (fresh->soundBank().saveState()), "reset all: synth changed before reset");
#endif
    q->resetAll();
    const auto& qc = q->getConfig();
    bool clean = qc.spaceMode == tb::SpaceMode::Off && ! qc.spaceOver;
    for (const auto& e : qc.edits) clean = clean && ! e.hasMass && ! e.mute && e.transpose == 0 && ! e.split;
    CHECK (clean, "reset all: edits, Mute, Transpose and Space cleared");
    for (const char* id : { mid::timeSpeed, mid::outMode, mid::soundVolume, mid::run })
        CHECK (std::abs (hostValue (*q, id) - hostValue (*fresh, id)) < 1e-4f, "reset all: %s as new", id);
    for (int i = 0; i < tb::kMaxBodies; ++i)
        for (int k = 0; k < kBodyProps; ++k)
            if (std::abs (q->getAPVTS().getParameter (bodyId (i, (BodyProp) k))->getValue()
                          - fresh->getAPVTS().getParameter (bodyId (i, (BodyProp) k))->getValue()) > 1e-4f)
            { CHECK (false, "reset all: host param %s", bodyId (i, (BodyProp) k).toRawUTF8()); i = tb::kMaxBodies; break; }
#if THREEBODY_SOUND
    {
        const auto a = q->soundBank().saveState(), b = fresh->soundBank().saveState();
        const bool same = a.isEquivalentTo (b);
        if (! same) std::printf ("%s\n---\n%s\n", a.toXmlString().substring (0, 1500).toRawUTF8(), b.toXmlString().substring (0, 1500).toRawUTF8());
        CHECK (same, "reset all: synths as in the scene (%d vs %d pairs)", a.getNumChildren(), b.getNumChildren());
    }
#endif
    CHECK (midiHashOf (*q, 6.0) == midiHashOf (*fresh, 6.0), "reset all: plays like a fresh plugin");
    std::printf ("restart & reset all ok\n");
}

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

// Проекты, сохранённые в 0.3.1 (tests/fixtures/v031_*.bin, записаны сборкой ветки main),
// открываются текущей версией: сценарий, правки тел, ноты, Space, параметры и синты на месте.
static juce::MemoryBlock fixture (const char* name)
{
    juce::MemoryBlock mb;
    const auto f = juce::File (THREEBODY_FIXTURES_DIR).getChildFile (name);
    CHECK (f.loadFileAsData (mb) && mb.getSize() > 0, "fixture %s missing", name);
    return mb;
}

static void testOldProjects()
{
    // Как звучит проект: MIDI за 1 с. Старый проект должен играть ровно то же, что та же сцена,
    // собранная заново в текущей версии (reference — те же правки, что при записи фикстуры).
    struct Played { int ons = 0, offs = 0, bends = 0, held = 0; };
    auto play = [] (ThreeBodyMidiProcessor& p, const char* name)
    {
        Listener l;
        FakePlayHead ph;
        p.setPlayHead (&ph);
        run (p, l, 1.0, 256);
        p.setPlayHead (nullptr);
        CHECK (l.badOff == 0 && l.other == 0, "%s: events ok after load", name);
        return Played { l.noteOns, l.noteOffs, l.bends, l.heldCount() };
    };
    auto load = [&] (const char* name, std::function<void (ThreeBodyMidiProcessor&)> reference)
    {
        auto p = makeProcessor (48000, 256);
        const auto mb = fixture (name);
        p->setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (p->loadedStateVersion() == 0, "%s: 0.3.1 state has no stateVersion", name);
        auto r = makeProcessor (48000, 256);
        reference (*r);
        const auto got = play (*p, name), want = play (*r, name);
        std::printf ("  %s: note-ons %d (fresh %d), bends %d (fresh %d)\n", name, got.ons, want.ons, got.bends, want.bends);
        CHECK (got.ons == want.ons && got.offs == want.offs && got.bends == want.bends && got.held == want.held,
               "%s: plays differently from the same scene built now", name);
        return p;
    };
    {
        auto p = load ("v031_default.bin", [] (ThreeBodyMidiProcessor&) {});
        CHECK (p->getConfig().scenario == tb::Scenario::Figure8 || (int) p->getConfig().scenario == 0, "default: scenario 0");
    }
    {
        auto p = load ("v031_edits.bin", [] (ThreeBodyMidiProcessor& a)
        {
            a.loadScenario (tb::Scenario::DoubleBinary, false);
            a.setBodyRole (1, tb::Role::Carrier);
            a.setBodyScale (1, 2);
            a.setBodyMass (0, 3.5);
            a.setBodySplit (3, true);
            a.setBodyMute (3, true);
            a.setBodyFieldScale (0, 2.0);
            setParam (a, mid::timeSpeed, 3.0f);
            // в 0.3.1 общий Root = 50: поля с Default тоники играли от него — теперь он вшит в них
            for (int i = 0; i < a.getBaseSystem().count; ++i)
                if (a.getBaseSystem()[i].notes.root < 0) { auto n = a.getBaseSystem()[i].notes; n.root = 50; a.setBodyNotes (i, n); }
            setParam (a, mid::outMode, 1.0f);
        });
        const auto& c = p->getConfig();
        CHECK (c.scenario == tb::Scenario::DoubleBinary, "edits: scenario %d", (int) c.scenario);
        CHECK (c.edits[1].hasRole && c.edits[1].role == tb::Role::Carrier && c.edits[1].scale == 2, "edits: body 1 carrier, scale 2");
        CHECK (c.edits[3].split && c.edits[3].mute && ! c.edits[2].mute, "edits: split + mute body 3");
        CHECK (c.edits[0].hasField && std::abs (c.edits[0].fieldScale - 2.0) < 1e-9, "edits: field size");
        CHECK (c.edits[0].hasMass && std::abs (c.edits[0].mass - 3.5) < 1e-9, "edits: mass");
        CHECK (std::abs (p->getAPVTS().getRawParameterValue (mid::timeSpeed)->load() - 3.0f) < 1e-3, "edits: time speed");
        CHECK (p->getAPVTS().getRawParameterValue (mid::outMode)->load() > 0.5f, "edits: MPE output");
    }
    {
        auto p = load ("v031_notes_space.bin", [] (ThreeBodyMidiProcessor& a)
        {
            a.loadScenario (tb::Scenario::MusComet, false);
            tb::FieldNotes n;
            n.octaves = 2; n.shift = -1; n.root = 50; n.inverted = true; n.customMask = 0x0091; n.curve[1] = 0.1f;
            a.setBodyNotes (0, n);
            a.setBodyScale (0, tb::kCustomScale);
            a.setSpaceMode (tb::SpaceMode::Sequence);
            a.setSpaceOver (true);
            a.setBodyScale (ThreeBodyMidiProcessor::kSpace, 2);
            a.setBodyOrbit (0, -0.4, 1.2);
        });
        const auto& c = p->getConfig();
        CHECK (c.scenario == tb::Scenario::MusComet, "notes: scenario %d", (int) c.scenario);
        const auto& n = c.edits[0].notes;
        CHECK (c.edits[0].hasNotes && n.octaves == 2 && n.shift == -1 && n.root == 50 && n.inverted && n.customMask == 0x0091
               && std::abs (n.curve[1] - 0.1f) < 1e-4f, "notes: field notes of body 0");
        CHECK (c.edits[0].hasScale && c.edits[0].scale == tb::kCustomScale, "notes: custom scale");
        CHECK (c.spaceMode == tb::SpaceMode::Sequence && c.spaceOver && c.space.hasScale && c.space.scale == 2, "notes: Space");
        CHECK (c.edits[0].hasOrbit && std::abs (c.edits[0].orbitShape + 0.4) < 1e-9 && std::abs (c.edits[0].orbitSize - 1.2) < 1e-9, "notes: orbit");
    }
#if THREEBODY_SOUND
    {
        using SB = SoundBank;
        auto p = load ("v031_sound.bin", [] (ThreeBodyMidiProcessor& a)
        {
            a.loadScenario (tb::Scenario::MusCanon, false);
            setParam (a, mid::sound, 1.0f);
        });
        auto& b = p->soundBank();
        CHECK (p->getConfig().scenario == tb::Scenario::MusCanon, "sound: scenario");
        CHECK (p->getAPVTS().getRawParameterValue (mid::sound)->load() > 0.5f, "sound: Sound on");
        CHECK (b.typeOf (1, 0) == SB::Noise && b.presetOf (1, 0, SB::Noise) == 10
               && std::abs (b.params (1, 0, SB::Noise).getParameter ("sn_macro")->getValue() - 0.9f) < 1e-3,
               "sound: body 1 synth (type %d, preset %d)", b.typeOf (1, 0), b.presetOf (1, 0, SB::Noise));
    }
#endif
    // новое состояние помечено текущей версией
    {
        auto a = makeProcessor (48000, 256);
        juce::MemoryBlock mb;
        a->getStateInformation (mb);
        auto b = makeProcessor (48000, 256);
        b->setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (b->loadedStateVersion() == ThreeBodyMidiProcessor::kStateVersion, "new state: version %d", b->loadedStateVersion());
    }
    std::printf ("old projects ok\n");
}

// ── Граничные случаи хоста ─────────────────────────────────────────────────────

struct NoPositionPlayHead : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override { return {}; }
};

// Один блок любого размера (в том числе 0) с проверкой выхода.
static void block (ThreeBodyMidiProcessor& p, Listener& l, juce::AudioBuffer<float>& buf, int n, float* peak = nullptr)
{
    juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), buf.getNumChannels(), n);
    thread_local juce::MidiBuffer midi; // как у хоста: один буфер на все блоки
    midi.clear();
    p.processBlock (view, midi);
    if (n > 0) l.feed (midi, n);
    else CHECK (midi.isEmpty(), "0-sample block: %d MIDI events", midi.getNumEvents());
    for (int c = 0; c < view.getNumChannels(); ++c)
        for (int k = 0; k < n; ++k)
        {
            const float v = view.getSample (c, k);
            CHECK (std::isfinite (v), "audio NaN / inf");
            if (peak != nullptr) *peak = std::max (*peak, std::abs (v));
        }
}

// Ноты, которые ещё держит синт, — либо плагин их помнит (и отпустит), либо они повисли.
// Проверка: канал не держит две ноты сразу и в конце Stop всё отпущено.
static void expectAllReleased (ThreeBodyMidiProcessor& p, Listener& l, int blockSize, const char* what)
{
    FakePlayHead stop;
    stop.playing = false;
    p.setPlayHead (&stop);
    juce::AudioBuffer<float> buf (2, blockSize);
    for (int b = 0; b < 4; ++b) block (p, l, buf, blockSize);
    CHECK (l.heldCount() == 0, "%s: %d notes stuck after Stop", what, l.heldCount());
    CHECK (l.badOff == 0 && l.other == 0, "%s: bad events (badOff %d)", what, l.badOff);
    p.setPlayHead (nullptr);
}

static void testSampleRates()
{
    for (double sr : { 44100.0, 88200.0, 96000.0, 192000.0 })
    {
        auto p = makeProcessor (sr, 512);
        FakePlayHead ph;
        p->setPlayHead (&ph);
        p->loadScenario (tb::Scenario::StarPlanets, false);
        Listener l;
        run (*p, l, 3.0, 512);
        CHECK (l.noteOns > 0 && l.heldCount() > 0, "%.0f Hz: no notes", sr);
        CHECK (l.badOff == 0 && l.maxPerChannel() <= 1, "%.0f Hz: bad events", sr);
        // за 3 с тела пролетели столько же, сколько на 48 кГц (время симуляции не зависит от частоты)
        SceneSnapshot s;
        p->copySnapshot (s);
        std::printf ("  %6.0f Hz: note-ons %d, sim time %.2f\n", sr, l.noteOns, s.simTime);
        p->setPlayHead (nullptr);
        expectAllReleased (*p, l, 512, "sample rate");
    }

    // смена частоты на лету, как делает хост: releaseResources → prepareToPlay, ноты звучат
    for (double to : { 44100.0, 192000.0, 48000.0 })
    {
        auto p = makeProcessor (96000, 256);
        FakePlayHead ph;
        p->setPlayHead (&ph);
        p->loadScenario (tb::Scenario::StarPlanets, false);
        Listener l;
        juce::AudioBuffer<float> buf (2, 1024);
        for (int b = 0; b < 96000 / 256; ++b) block (*p, l, buf, 256);
        CHECK (l.heldCount() > 0, "rate change: notes before");
        p->releaseResources();
        p->setRateAndBufferSizeDetails (to, 1024);
        p->prepareToPlay (to, 1024);
        for (int b = 0; b < (int) to / 1024; ++b) block (*p, l, buf, 1024);
        CHECK (l.badOff == 0 && l.maxPerChannel() <= 1, "rate change → %.0f: stuck or bad notes", to);
        CHECK (l.heldCount() > 0, "rate change → %.0f: plays after", to);
        p->setPlayHead (nullptr);
        expectAllReleased (*p, l, 1024, "rate change");
    }
    std::printf ("sample rates ok\n");
}

// releaseResources без смены частоты (хост выключил аудио): после нового prepareToPlay ничего не висит
static void testReleaseResources()
{
    auto p = makeProcessor (48000, 256);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    setParam (*p, mid::sound, 1.0f);
    p->loadScenario (tb::Scenario::MusCanon, false);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.heldCount() > 0, "release: notes before");
    p->releaseResources();
    p->prepareToPlay (48000, 256);
    juce::AudioBuffer<float> buf (2, 256);
    Listener first;
    first.held = l.held;
    block (*p, first, buf, 256);
    CHECK (first.noteOffs > 0, "releaseResources: held notes are released in the first block after it");
#if THREEBODY_SOUND
    int voices = 0;
    for (int i = 0; i < tb::kMaxBodies; ++i)
        for (int f = 0; f < SoundBank::kFields; ++f) voices += p->soundBank().activeVoices (i, f);
    std::printf ("  release: %d synth voices right after the first block\n", voices);
#endif
    for (int b = 0; b < 48000 / 256; ++b) block (*p, first, buf, 256);
    CHECK (first.badOff == 0 && first.maxPerChannel() <= 1, "release: bad events");
    p->setPlayHead (nullptr);
    expectAllReleased (*p, first, 256, "release");
    std::printf ("release resources ok\n");
}

// Размер блока меняется от вызова к вызову (0…max), как в Bitwig / FL на автоматизации
static void testVariableBlocks()
{
    auto p = makeProcessor (48000, 2048);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    setParam (*p, mid::sound, 1.0f);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    juce::AudioBuffer<float> buf (2, 2048);
    juce::Random rnd (42);
    int samples = 0;
    float peak = 0;
    while (samples < 48000 * 4)
    {
        const int r = rnd.nextInt (10);
        const int n = r == 0 ? 0 : r == 1 ? 1 : r == 2 ? 2048 : rnd.nextInt ({ 1, 2048 });
        block (*p, l, buf, n, &peak);
        samples += n;
    }
    CHECK (l.noteOns > 0 && l.badOff == 0 && l.maxPerChannel() <= 1, "variable blocks: events");
    SceneSnapshot s;
    p->copySnapshot (s);
    std::printf ("  variable blocks: note-ons %d, sim time %.2f, peak %.2f\n", l.noteOns, s.simTime, (double) peak);
    p->setPlayHead (nullptr);
    expectAllReleased (*p, l, 512, "variable blocks");
    std::printf ("variable blocks ok\n");
}

// Хост без позиции (getPosition() пусто): играем, как без транспорта
static void testNoPosition()
{
    auto p = makeProcessor (48000, 256);
    NoPositionPlayHead ph;
    p->setPlayHead (&ph);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.heldCount() > 0 && l.badOff == 0, "no position: plays");
    p->setPlayHead (nullptr);
    std::printf ("no position ok\n");
}

// Хост без транспорта (pedalboard, простые VST3-хосты): пустой ProcessContext — JUCE отдаёт позицию
// «не играет» без темпа. Плагин играет по своей кнопке. Остановленная DAW (темп есть) — молчит.
struct EmptyContextPlayHead : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setTimeInSamples (0);
        p.setIsPlaying (false);
        return p;
    }
};

static void testNoTransport()
{
    {
        auto p = makeProcessor (48000, 256);
        EmptyContextPlayHead ph;
        p->setPlayHead (&ph);
        p->loadScenario (tb::Scenario::StarPlanets, false);
        Listener l;
        run (*p, l, 1.0, 256);
        CHECK (l.noteOns > 0 && l.badOff == 0, "no transport (empty VST3 context): plays");
        p->setPlayHead (nullptr);
    }
    {
        auto p = makeProcessor (48000, 256);
        FakePlayHead ph;
        ph.playing = false;
        p->setPlayHead (&ph);
        p->loadScenario (tb::Scenario::StarPlanets, false);
        Listener l;
        run (*p, l, 1.0, 256);
        CHECK (l.noteOns == 0, "stopped DAW (tempo given): silent, %d note-ons", l.noteOns);
        p->setPlayHead (nullptr);
    }
    std::printf ("no transport ok\n");
}

// Удалённые общие Root и Scale: в старом проекте их значения вшиваются в поля с Default — звучит как раньше.
// Gravity swarm — без своей гармонии: все поля играли от общих ручек.
static void testLegacyRootScale()
{
    auto a = makeProcessor (48000, 256);
    a->loadScenario (tb::Scenario::Swarm, false);
    juce::MemoryBlock mb;
    a->getStateInformation (mb);
    auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    for (auto [id, v] : { std::pair { "root", 51.0 }, std::pair { "scale", 0.0 } })
    {
        auto* e = xml->createNewChildElement ("PARAM");
        e->setAttribute ("id", id);
        e->setAttribute ("value", v);
    }
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);
    auto b = makeProcessor (48000, 256);
    b->setStateInformation (old.getData(), (int) old.getSize());
    const auto& sys = b->getBaseSystem();
    int baked = 0;
    for (int i = 0; i < sys.count; ++i)
    {
        CHECK (sys[i].notes.root == 51 && sys[i].scale == 0, "legacy: body %d root %d scale %d", i, sys[i].notes.root, sys[i].scale);
        baked += sys[i].notes.root == 51;
    }
    CHECK (sys.space.notes.root == 51 && sys.space.scale == 0, "legacy: Space root %d scale %d", sys.space.notes.root, sys.space.scale);
    CHECK (baked > 0, "legacy: nothing baked");

    // без старых значений (или с прежними по умолчанию) — ничего не вшивается
    auto c = makeProcessor (48000, 256);
    c->setStateInformation (mb.getData(), (int) mb.getSize());
    for (int i = 0; i < c->getBaseSystem().count; ++i)
        CHECK (! c->getConfig().edits[(size_t) i].hasNotes && ! c->getConfig().edits[(size_t) i].hasScale, "new state: body %d untouched", i);
    std::printf ("legacy root/scale ok\n");
}

// Проект загружают поверх играющего плагина: старые ноты отпускаются
static void testStateWhilePlaying()
{
    auto src = makeProcessor (48000, 256);
    src->loadScenario (tb::Scenario::DoubleBinary, false);
    juce::MemoryBlock mb;
    src->getStateInformation (mb);

    auto p = makeProcessor (48000, 256);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    setParam (*p, mid::sound, 1.0f);
    p->loadScenario (tb::Scenario::StarPlanets, false);
    Listener l;
    run (*p, l, 1.0, 256);
    CHECK (l.heldCount() > 0, "state while playing: notes before");
    p->setStateInformation (mb.getData(), (int) mb.getSize());
    run (*p, l, 1.0, 256);
    CHECK (l.badOff == 0 && l.maxPerChannel() <= 1, "state while playing: stuck notes");
    p->setPlayHead (nullptr);
    expectAllReleased (*p, l, 256, "state while playing");
    std::printf ("state while playing ok\n");
}

// Sound вкл/выкл на ходу, много раз: MIDI не ломается, звук без NaN
static void testSoundToggle()
{
    auto p = makeProcessor (48000, 256);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    p->loadScenario (tb::Scenario::MusCanon, false);
    Listener l;
    juce::AudioBuffer<float> buf (2, 256);
    for (int k = 0; k < 20; ++k)
    {
        setParam (*p, mid::sound, (k & 1) ? 0.0f : 1.0f);
        for (int b = 0; b < 1 + k * 7; ++b) block (*p, l, buf, 256);
    }
    CHECK (l.badOff == 0 && l.maxPerChannel() <= 1, "sound toggle: bad events");
    p->setPlayHead (nullptr);
    expectAllReleased (*p, l, 256, "sound toggle");
    std::printf ("sound toggle ok\n");
}

// Несколько экземпляров в одном процессе, каждый в своём аудиопотоке
static void testInstances()
{
    constexpr int kN = 4;
    std::unique_ptr<ThreeBodyMidiProcessor> ps[kN];
    const tb::Scenario sc[kN] { tb::Scenario::StarPlanets, tb::Scenario::MusCanon, tb::Scenario::Figure8, tb::Scenario::DoubleBinary };
    for (int i = 0; i < kN; ++i)
    {
        ps[i] = makeProcessor (48000, 256);
        setParam (*ps[i], mid::sound, 1.0f);
        ps[i]->loadScenario (sc[i], false);
    }
    std::atomic<int> bad { 0 }, silent { 0 };
    std::vector<std::thread> threads;
    for (int i = 0; i < kN; ++i)
        threads.emplace_back ([&, i]
        {
            auto& p = *ps[i];
            juce::AudioBuffer<float> buf (2, 256);
            juce::MidiBuffer midi;
            int ons = 0;
            for (int b = 0; b < 3 * 48000 / 256; ++b)
            {
                buf.clear(); midi.clear();
                p.processBlock (buf, midi);
                for (const auto m : midi) if (m.getMessage().isNoteOn()) ++ons;
                for (int c = 0; c < 2; ++c)
                    for (int k = 0; k < 256; ++k)
                        if (! std::isfinite (buf.getSample (c, k))) ++bad;
            }
            if (ons == 0) ++silent;
        });
    // UI-поток в это время меняет конфиг у всех
    for (int k = 0; k < 30; ++k)
    {
        for (int i = 0; i < kN; ++i) ps[i]->setBodyMute (1, (k & 1) != 0);
        juce::Thread::sleep (20);
    }
    for (auto& t : threads) t.join();
    CHECK (bad == 0, "instances: %d NaN samples", bad.load());
    CHECK (silent == 0, "instances: %d instances played nothing", silent.load());
    std::printf ("instances ok\n");
}

#if THREEBODY_SOUND
// Все инструменты браузера на 44.1 и 192 кГц: без NaN, без перегруза, после Stop затихают
static void testAllSynths()
{
    using SB = SoundBank;
    std::vector<std::pair<int, int>> all;
    {
        auto p = makeProcessor (48000, 256);
        auto& b = p->soundBank();
        for (int i = 0; i < b.numPresets (SB::Orbit); ++i) all.push_back ({ SB::Orbit, i });
        for (int i = 1; i < b.numPresets (SB::VA); ++i) all.push_back ({ SB::VA, i });
        for (int i = 1; i < b.numPresets (SB::Noise); ++i) all.push_back ({ SB::Noise, i });
    }
    std::printf ("  synths: %d instruments\n", (int) all.size());
    for (double sr : { 44100.0, 192000.0 })
        for (const auto& [type, index] : all)
        {
            auto p = makeProcessor (sr, 512);
            FakePlayHead ph;
            p->setPlayHead (&ph);
            setParam (*p, mid::sound, 1.0f);
            p->loadScenario (tb::Scenario::MusCanon, false); // Солнце + 3 кометы в его поле
            auto& b = p->soundBank();
            for (int body = 1; body <= 3; ++body)
            {
                b.setType (body, 0, type);
                b.applyPreset (body, 0, type, index);
            }
            Listener l;
            juce::AudioBuffer<float> buf (2, 512);
            float peak = 0;
            for (int k = 0; k < (int) (2.0 * sr / 512); ++k) block (*p, l, buf, 512, &peak);
            ph.playing = false;
            float tailPeak = 0;
            for (int k = 0; k < (int) (12.0 * sr / 512); ++k)
            {
                float pk = 0;
                block (*p, l, buf, 512, &pk);
                if (k >= (int) (10.0 * sr / 512)) tailPeak = std::max (tailPeak, pk); // последние 2 с
            }
            const auto name = b.presetName (type, index);
            if (tailPeak >= 1e-3f) // долгий хвост: должен затихнуть за минуту (иначе — завис)
            {
                std::printf ("  long tail: %s @ %.0f after Stop:", name.toRawUTF8(), sr);
                float last = 0;
                for (int sec = 12; sec < 60; sec += 6)
                {
                    last = 0;
                    for (int k = 0; k < (int) (6.0 * sr / 512); ++k) block (*p, l, buf, 512, &last);
                    std::printf (" %ds %.0f dB", sec + 6, 20 * std::log10 (last + 1e-9));
                }
                std::printf ("\n");
                CHECK (last < 1e-5f, "%s @ %.0f: still sounding a minute after Stop (%.5f)", name.toRawUTF8(), sr, (double) last);
            }
            CHECK (peak <= 2.0f, "%s @ %.0f: peak %.2f", name.toRawUTF8(), sr, (double) peak);
            if (peak < 1e-4f) std::printf ("  note: %s @ %.0f is silent (peak %.6f)\n", name.toRawUTF8(), sr, (double) peak);
            p->setPlayHead (nullptr);
        }
    std::printf ("all synths ok\n");
}
#endif

// ── Golden: эталонный MIDI-выход сцен (tests/golden/*.txt) ───────────────────────
// Ноты, CC — полностью; бенды — число, контрольная сумма и каждый 50-й. Перезаписать эталон после
// намеренной правки музыки: THREEBODY_UPDATE_GOLDEN=1 midi_processor_tests (и закоммитить диф).

struct GoldenEvent { std::int64_t sample; int ch, type, d1, d2; };  // type: 0 off, 1 on, 2 bend, 3 cc
bool operator== (const GoldenEvent& a, const GoldenEvent& b)
{ return a.sample == b.sample && a.ch == b.ch && a.type == b.type && a.d1 == b.d1 && a.d2 == b.d2; }

struct GoldenScene { const char* name; std::function<void (ThreeBodyMidiProcessor&)> setup; };

static std::vector<GoldenScene> goldenScenes()
{
    return {
        { "figure8",       [] (ThreeBodyMidiProcessor& p) { p.loadScenario (tb::Scenario::Figure8, false); } },
        { "star_planets",  [] (ThreeBodyMidiProcessor& p) { p.loadScenario (tb::Scenario::StarPlanets, false); } },
        { "canon_sound",   [] (ThreeBodyMidiProcessor& p) { setParam (p, mid::sound, 1.0f); p.loadScenario (tb::Scenario::MusCanon, false); } },
        { "chords",        [] (ThreeBodyMidiProcessor& p) { p.loadScenario (tb::Scenario::MusChords, false); } },
        { "binary_split",  [] (ThreeBodyMidiProcessor& p)
            {
                setParam (p, mid::outMode, 0.0f); // Channels
                p.loadScenario (tb::Scenario::StarPlanets, false);
                p.setBodySplit (1, true);
                p.setBodyMute (2, true);
            } },
        { "comet_space",   [] (ThreeBodyMidiProcessor& p)
            {
                p.loadScenario (tb::Scenario::MusComet, false);
                tb::FieldNotes n;
                n.octaves = 2; n.shift = -1; n.root = 50; n.inverted = true; n.customMask = 0x0091; n.curve[1] = 0.1f;
                p.setBodyNotes (0, n);
                p.setBodyScale (0, tb::kCustomScale);
                p.setSpaceMode (tb::SpaceMode::Sequence);
                p.setSpaceOver (true);
            } },
        { "star_mpe",      [] (ThreeBodyMidiProcessor& p) { setParam (p, mid::outMode, 1.0f); p.loadScenario (tb::Scenario::StarPlanets, false); } },
    };
}

static std::vector<GoldenEvent> recordGolden (const GoldenScene& g, int blockSize, double seconds = 10.0)
{
    auto p = makeProcessor (48000, blockSize);
    FakePlayHead ph;
    p->setPlayHead (&ph);
    g.setup (*p);
    std::vector<GoldenEvent> out;
    juce::AudioBuffer<float> buf (2, blockSize);
    juce::MidiBuffer midi;
    const auto total = (std::int64_t) (seconds * 48000);
    for (std::int64_t pos = 0; pos < total; pos += blockSize)
    {
        buf.clear(); midi.clear();
        p->processBlock (buf, midi);
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (pos + m.samplePosition >= total) continue; // ровно 10 с при любом размере блока
            GoldenEvent e { pos + m.samplePosition, msg.getChannel(), -1, 0, 0 };
            if (msg.isNoteOn())            { e.type = 1; e.d1 = msg.getNoteNumber(); e.d2 = msg.getVelocity(); }
            else if (msg.isNoteOff())      { e.type = 0; e.d1 = msg.getNoteNumber(); }
            else if (msg.isPitchWheel())   { e.type = 2; e.d1 = msg.getPitchWheelValue(); }
            else if (msg.isController())   { e.type = 3; e.d1 = msg.getControllerNumber(); e.d2 = msg.getControllerValue(); }
            else                           { e.type = 9; e.d1 = msg.getRawData()[0]; }
            out.push_back (e);
        }
    }
    p->setPlayHead (nullptr);
    return out;
}

static juce::String goldenText (const GoldenScene& g, const std::vector<GoldenEvent>& ev)
{
    juce::String t;
    t << "# ThreeBody MIDI golden: " << g.name << ", 48 kHz, 10 s; sample ch event value\n";
    std::uint64_t hash = 1469598103934665603ull; // FNV-1a по всем бендам
    int bends = 0;
    juce::StringArray lines;
    for (const auto& e : ev)
    {
        if (e.type == 2)
        {
            for (const std::int64_t v : { e.sample, (std::int64_t) e.ch, (std::int64_t) e.d1 })
                for (int k = 0; k < 8; ++k) { hash ^= (std::uint8_t) (v >> (8 * k)); hash *= 1099511628211ull; }
            if (bends++ % 50 != 0) continue;
        }
        juce::String l;
        l << juce::String (e.sample).paddedLeft (' ', 7) << " ch" << juce::String (e.ch).paddedLeft (' ', 2) << ' ';
        switch (e.type)
        {
            case 0: l << "off  " << juce::MidiMessage::getMidiNoteName (e.d1, true, true, 4) << " (" << e.d1 << ")"; break;
            case 1: l << "on   " << juce::MidiMessage::getMidiNoteName (e.d1, true, true, 4) << " (" << e.d1 << ") vel " << e.d2; break;
            case 2: l << "bend " << (e.d1 - 8192); break;
            case 3: l << "cc   " << e.d1 << " = " << e.d2; break;
            default: l << "raw  " << e.d1; break;
        }
        lines.add (l);
    }
    t << "# bends " << bends << ", hash " << juce::String::toHexString ((juce::int64) hash) << " (listed: every 50th)\n";
    t << lines.joinIntoString ("\n") << "\n";
    return t;
}

static void testGolden()
{
    const auto dir = juce::File (THREEBODY_GOLDEN_DIR);
    const bool update = juce::SystemStats::getEnvironmentVariable ("THREEBODY_UPDATE_GOLDEN", {}).isNotEmpty();
    if (update) dir.createDirectory();
    for (const auto& g : goldenScenes())
    {
        const auto ev = recordGolden (g, 256);
        const auto text = goldenText (g, ev);
        const auto file = dir.getChildFile (juce::String (g.name) + ".txt");
        int ons = 0;
        for (const auto& e : ev) ons += e.type == 1;
        CHECK (ons > 0, "golden %s: no notes in 10 s — pick a livelier scene", g.name);

        // детерминизм: тот же прогон ещё раз — те же события
        CHECK (recordGolden (g, 256) == ev, "golden %s: two runs differ (not deterministic)", g.name);
        // размер блока хоста не меняет событий (физика и голоса — кусками по 32 сэмпла)
        for (int bs : { 64, 1024 })
        {
            const auto other = recordGolden (g, bs);
            if (other != ev)
            {
                size_t i = 0;
                while (i < std::min (other.size(), ev.size()) && other[i] == ev[i]) ++i;
                CHECK (false, "golden %s: block %d differs from block 256 at event %d of %d/%d (sample %lld)", g.name, bs,
                       (int) i, (int) other.size(), (int) ev.size(), (long long) (i < ev.size() ? ev[i].sample : -1));
            }
        }

        if (update)
        {
            file.replaceWithText (text, false, false, "\n");
            std::printf ("  golden %s: written (%d events, %d note-ons)\n", g.name, (int) ev.size(), ons);
            continue;
        }
        CHECK (file.existsAsFile(), "golden %s: no %s (THREEBODY_UPDATE_GOLDEN=1 to write)", g.name, file.getFullPathName().toRawUTF8());
        if (! file.existsAsFile()) continue;
        // git на Windows (core.autocrlf) может отдать файл с CRLF — сравниваем без \r
        const auto want = file.loadFileAsString().removeCharacters ("\r");
        if (want != text)
        {
            juce::StringArray a, b;
            a.addLines (want); b.addLines (text);
            int i = 0;
            while (i < juce::jmin (a.size(), b.size()) && a[i] == b[i]) ++i;
            const auto actual = file.withFileExtension ("actual.txt");
            actual.replaceWithText (text, false, false, "\n");
            CHECK (false, "golden %s differs at line %d:\n    want: %s\n    got:  %s\n    full output: %s", g.name, i + 1,
                   a[i].toRawUTF8(), b[i].toRawUTF8(), actual.getFullPathName().toRawUTF8());
        }
        else std::printf ("  golden %s: ok (%d events, %d note-ons)\n", g.name, (int) ev.size(), ons);
    }
    std::printf ("golden ok\n");
}

int main()
{

    juce::ScopedJuceInitialiser_GUI init;
    testBlocksAndBalance();
    testMute();
    testTransport();
    testFixedValues();
    testMpe();
    testState();
    testHostParams();
    testHostNoWriteBack();
    testHostParamsLoad();
    testUiGesture();
    testRestartAndResetAll();
    testFieldSize();
    testOrbitState();
    testFieldNotes();
    testOldProjects();
    testSampleRates();
    testReleaseResources();
    testVariableBlocks();
    testNoPosition();
    testNoTransport();
    testLegacyRootScale();
    testStateWhilePlaying();
    testSoundToggle();
    testInstances();
    testGolden();
#if THREEBODY_SOUND
    testSound();
    testAllSynths();
#endif
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
