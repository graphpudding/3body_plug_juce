// Headless-тесты процессора плагина (через createPluginFilter, без хоста):
// звуковой путь processBlock, размеры блоков, раскладки, round-trip state.

#include <JuceHeader.h>
#include "../src/PluginProcessor.h"


static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

static std::unique_ptr<ThreeBodyPadProcessor> makeProcessor (int inCh, int outCh, double sr, int block)
{
    std::unique_ptr<ThreeBodyPadProcessor> p (dynamic_cast<ThreeBodyPadProcessor*> (createPluginFilter()));
    auto layout = p->getBusesLayout();
    layout.inputBuses.getReference (0) = inCh == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
    layout.outputBuses.getReference (0) = outCh == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
    const bool ok = p->setBusesLayout (layout);
    CHECK (ok, "layout %d->%d rejected", inCh, outCh);
    p->setRateAndBufferSizeDetails (sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

struct Stats { double peak = 0, rms = 0; bool finite = true; };

// Прогон seconds секунд блоками по block сэмплов. noise: вход — шум или тишина.
static Stats run (ThreeBodyPadProcessor& p, double seconds, int block, bool noise, float mix = -1)
{
    if (mix >= 0)
        if (auto* prm = p.getAPVTS().getParameter (pid::mix))
            prm->setValueNotifyingHost (mix);

    const int ch = juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
    juce::AudioBuffer<float> buf (ch, block);
    juce::MidiBuffer midi;
    juce::Random rng (7);
    Stats st;
    double sum2 = 0; long n = 0;
    const int blocks = (int) (seconds * p.getSampleRate() / block);
    for (int b = 0; b < blocks; ++b)
    {
        buf.clear();
        if (noise)
            for (int c = 0; c < p.getTotalNumInputChannels(); ++c)
                for (int i = 0; i < block; ++i)
                    buf.setSample (c, i, rng.nextFloat() - 0.5f);
        p.processBlock (buf, midi);
        for (int c = 0; c < p.getTotalNumOutputChannels(); ++c)
            for (int i = 0; i < block; ++i)
            {
                const float s = buf.getSample (c, i);
                if (! std::isfinite (s)) st.finite = false;
                st.peak = std::max (st.peak, (double) std::abs (s));
                sum2 += (double) s * s; ++n;
            }
    }
    st.rms = n ? std::sqrt (sum2 / (double) n) : 0;
    return st;
}

static void testAudioPath()
{
    for (int block : { 1, 37, 512, 4096 })
        for (auto [in, out] : { std::pair { 2, 2 }, std::pair { 1, 1 }, std::pair { 1, 2 } })
        {
            auto silent = makeProcessor (in, out, 48000, block);
            const auto s = run (*silent, 1.5, block, false);
            CHECK (s.finite && s.peak <= 0.0, "block %d %d->%d: silence → peak %g", block, in, out, s.peak);

            auto wet = makeProcessor (in, out, 48000, block);
            const auto w = run (*wet, 3.0, block, true, 1.0f); // только мокрый сигнал
            CHECK (w.finite, "block %d %d->%d: non-finite", block, in, out);
            CHECK (w.rms > 1e-3 && w.peak <= 1.0001, "block %d %d->%d: wet rms %g peak %g", block, in, out, w.rms, w.peak);
            if (block == 512 && in == 2)
                std::printf ("wet only (mix 100%%): rms %.3f peak %.3f\n", w.rms, w.peak);
        }
}

static juce::String snapshotString (ThreeBodyPadProcessor& p)
{
    SceneSnapshot s;
    p.copySnapshot (s);
    juce::String out;
    out << "gen-agnostic n=" << s.count << " t=" << s.simTime;
    for (int i = 0; i < s.count; ++i)
        out << " | " << s.bodies[i].x << "," << s.bodies[i].y << "," << s.bodies[i].z
            << " m=" << s.bodies[i].mass << " r=" << (int) s.bodies[i].role << " sc=" << s.bodies[i].scale;
    return out;
}

static void testStateRoundTrip()
{
    auto a = makeProcessor (2, 2, 48000, 512);
    a->loadScenario (tb::Scenario::Swarm, true);
    a->setBodyMass (3, 25.0);
    a->setBodyRole (2, tb::Role::Mute);
    a->setBodySpeed (4, 3.5);
    a->setBodyScale (0, 7);
    a->getAPVTS().getParameter (pid::bandWidth)->setValueNotifyingHost (0.8f);
    {
        // цепочка: тело 2 (mute) пропускаем; извлекатели свопаем и настраиваем
        const auto chain = a->getConfig().chainOrder (a->getBaseSystem());
        CHECK (chain.size() >= 2, "swarm extractors %d", (int) chain.size());
        tb::ModuleSettings m;
        m.type = tb::ModuleType::Resonator;
        m.decay = 7.5f; m.focus = 1.0f; m.volumeDb = -8.0f; m.mute = true; m.toOutput = false;
        a->setBodyModule (chain[0], m);
        m.source = chain[0]; m.toOutput = true;
        a->setBodyModule (chain[1], m);
        a->moveInChain (chain[1], +1);
    }
    a->getAPVTS().getParameter (pid::run)->setValueNotifyingHost (0.0f); // пауза: позиции не уйдут
    a->getViewState().setProperty ("trailLength", 420, nullptr);

    juce::MemoryBlock state;
    a->getStateInformation (state);

    auto b = makeProcessor (2, 2, 48000, 512);
    b->setStateInformation (state.getData(), (int) state.getSize());

    // один блок — команды применяются в аудиопотоке
    run (*a, 512.0 / 48000.0, 512, false);
    run (*b, 512.0 / 48000.0, 512, false);

    const auto sa = snapshotString (*a), sb = snapshotString (*b);
    CHECK (sa == sb, "snapshot differs after state restore:\n  A: %s\n  B: %s", sa.toRawUTF8(), sb.toRawUTF8());

    juce::MemoryBlock state2;
    b->getStateInformation (state2);
    CHECK (state == state2, "getState differs after round-trip (%d vs %d bytes)", (int) state.getSize(), (int) state2.getSize());

    CHECK ((int) b->getViewState().getProperty ("trailLength") == 420, "view state lost");
    CHECK (b->getConfig().scenario == tb::Scenario::Swarm && b->getConfig().randomize, "scenario lost");
    CHECK (std::abs (b->getAPVTS().getRawParameterValue (pid::bandWidth)->load()
                     - a->getAPVTS().getRawParameterValue (pid::bandWidth)->load()) < 1e-6f, "param lost");
    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        const auto& ma = a->getConfig().modules[(size_t) i];
        const auto& mb = b->getConfig().modules[(size_t) i];
        CHECK (ma.type == mb.type && ma.source == mb.source && std::abs (ma.decay - mb.decay) < 1e-6f
               && std::abs (ma.volumeDb - mb.volumeDb) < 1e-6f && ma.toOutput == mb.toOutput
               && ma.solo == mb.solo && ma.mute == mb.mute, "module %d lost", i);
        CHECK (a->getConfig().order[(size_t) i] == b->getConfig().order[(size_t) i], "order %d lost", i);
    }
    CHECK (b->getTailLengthSeconds() >= 7.5 + 2.5 - 1e-6, "tail %g", b->getTailLengthSeconds());
}

static void testCommandOverflow()
{
    // аудио не идёт: тысячи правок подряд, затем пересборка — она не должна потеряться
    auto p = makeProcessor (2, 2, 48000, 512);
    for (int i = 0; i < 5000; ++i)
        p->setBodyMass (0, 1.0 + (i % 100) * 0.01);
    p->loadScenario (tb::Scenario::SolarSystem, false);
    p->setBodyMass (1, 9.0);
    p->getAPVTS().getParameter (pid::run)->setValueNotifyingHost (0.0f);
    run (*p, 512.0 / 48000.0, 512, false);

    SceneSnapshot s;
    p->copySnapshot (s);
    CHECK (s.count == 7, "overflow: scenario lost (count %d)", s.count);
    CHECK (std::abs (s.bodies[1].mass - 9.0f) < 1e-4f, "overflow: last edit lost (mass %g)", (double) s.bodies[1].mass);
}

// Резонатор через весь процессор (setBodyModule → команда → цепочка): пила 220 Гц, mix 100%
static void testResonatorThroughPlugin()
{
    for (float focus : { 0.0f, 1.0f })
    {
        auto p = makeProcessor (2, 2, 48000, 512);
        p->getAPVTS().getParameter (pid::mix)->setValueNotifyingHost (1.0f);
        for (int i : p->getConfig().chainOrder (p->getBaseSystem()))
        {
            tb::ModuleSettings m;
            m.type = tb::ModuleType::Resonator;
            m.focus = focus;
            p->setBodyModule (i, m);
        }
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        double s2 = 0, i2 = 0; long idx = 0, n = 0;
        for (int b = 0; b < 48000 * 4 / 512; ++b)
        {
            for (int i = 0; i < 512; ++i, ++idx)
            {
                const float x = (float) (0.5 * (2.0 * std::fmod ((double) idx * 220.0 / 48000.0, 1.0) - 1.0));
                buf.setSample (0, i, x); buf.setSample (1, i, x);
                if (b > 90) i2 += x * x;
            }
            p->processBlock (buf, midi);
            if (b > 90)
                for (int i = 0; i < 512; ++i) { s2 += buf.getSample (0, i) * buf.getSample (0, i); ++n; }
        }
        const double db = 20 * std::log10 (std::sqrt (s2 / n) / std::sqrt (i2 / n) + 1e-12);
        std::printf ("plugin resonator focus %.0f, saw 220 Hz, mix 100%%: %.1f dB vs input\n", focus, db);
        CHECK (db > -20.0, "resonator inaudible through plugin (%.1f dB)", db);
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    testAudioPath();
    testResonatorThroughPlugin();
    testStateRoundTrip();
    testCommandOverflow();
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
