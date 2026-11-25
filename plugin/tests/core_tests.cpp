// Тесты ядра без JUCE.
//   core_tests dump   — печатает JSON в формате js_reference.mjs (сверка: compare.py)
//   core_tests        — проверки DSP и музыки, код возврата ≠ 0 при провале

#include "../src/core/Scenarios.h"
#include "../src/core/Simulation.h"
#include "../src/core/Music.h"
#include "../src/core/PadEngine.h"
#include "../src/core/ModuleChain.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace tb;

static const char* kNames[] { "figure8", "binaryPulsar", "doubleBinary", "starPlanets", "solarSystem", "swarm" };

static void dumpBodies (const BodySystem& s)
{
    std::printf ("[");
    for (int i = 0; i < s.count; ++i)
    {
        const Body& b = s[i];
        std::printf ("%s{\"m\":%.17g,\"p\":[%.17g,%.17g,%.17g],\"v\":[%.17g,%.17g,%.17g]}", i ? "," : "",
                     b.mass, b.position.x, b.position.y, b.position.z, b.velocity.x, b.velocity.y, b.velocity.z);
    }
    std::printf ("]");
}

static int dump()
{
    std::uint32_t seed = 1;
    std::printf ("[");
    bool first = true;
    for (int sc = 0; sc < kNumScenarios; ++sc)
        for (int r = 0; r < 2; ++r)
        {
            const bool randomize = r == 1;
            Simulation sim;
            sim.setSystem (buildScenario ((Scenario) sc, randomize, randomize ? seed++ : 1));
            std::printf ("%s{\"name\":\"%s\",\"randomize\":%s,\"initial\":", first ? "" : ",", kNames[sc], randomize ? "true" : "false");
            first = false;
            dumpBodies (sim.system());
            const double e0 = sim.totalEnergy();
            for (int i = 0; i < 1000; ++i) sim.step (SimConstants::dt);
            std::printf (",\"e0\":%.17g,\"after\":", e0);
            dumpBodies (sim.system());
            std::printf (",\"e1\":%.17g}", sim.totalEnergy());
        }
    std::printf ("]\n");
    return 0;
}

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

static void testMusic()
{
    // Minor Pentatonic от C3: кольца 0..5 → C3 D#3 F3 G3 A#3 C4
    const int expect[] { 48, 51, 53, 55, 58, 60 };
    for (int k = 0; k < 6; ++k)
        CHECK (ringToMidi (k, 48, 4) == expect[k], "ringToMidi(%d) = %d", k, ringToMidi (k, 48, 4));
    CHECK (ringToMidi (-1, 48, 4) == 46, "negative ring");
    CHECK (scaleIndexByName ("Minor Pentatonic") == 4, "scale index");

    // диапазон: C3 + Minor Pentatonic → кольца 0..25 (C3…C8), 26-е было бы снова C8
    CHECK (maxRingIndex (48, 4) == 25, "maxRingIndex = %d", maxRingIndex (48, 4));
    CHECK (ringToMidi (25, 48, 4) == 108, "last ring = C8");
    CHECK (maxRingIndex (48, 0) == 60, "chromatic maxRing = %d", maxRingIndex (48, 0));

    // извлекатель за последним кольцом (но внутри fieldRadius) играет пустоту
    {
        BodySystem s;
        s.count = 2;
        s[0].mass = 1; s[0].role = Role::Carrier;      // w = 0.5 → поле нот до 13
        s[1].mass = 1; s[1].role = Role::Extractor;
        s[1].position = { 20, 0, 0 };
        MusicParams mp;
        MusicFrame fr;
        computeMusic (s, mp, fr);
        CHECK (fr.numTargets == 1 && fr.targets[0].note == mp.voidNote, "beyond last ring → void (note %d)", fr.targets[0].note);
        s[1].position = { 12.9, 0, 0 };
        computeMusic (s, mp, fr);
        CHECK (fr.numTargets == 1 && fr.targets[0].note == 108, "last ring → C8 (note %d)", fr.targets[0].note);
    }

    // Figure-8: два извлекателя в поле одного носителя → два голоса
    MusicFrame f;
    MusicParams p;
    computeMusic (buildScenario (Scenario::Figure8), p, f);
    CHECK (f.numTargets == 2, "figure8 targets = %d", f.numTargets);

    // поле радиусом почти 0 → все извлекатели в пустоте
    p.fieldRadius = 0.01;
    computeMusic (buildScenario (Scenario::Figure8), p, f);
    CHECK (f.numTargets == 2 && f.targets[0].note == p.voidNote, "void voices");
}

struct RunResult { double peak = 0, rms = 0; bool finite = true; int voices = 0; };

static RunResult runEngine (NoteMode mode, bool silentInput, double seconds)
{
    const double sr = 48000;
    const int chunk = 32;
    PadEngine eng;
    PadParams pp;
    pp.mode = mode;
    eng.prepare (sr);
    eng.setParams (pp);

    Simulation sim;
    sim.setSystem (buildScenario (Scenario::SolarSystem));
    MusicParams mp;
    mp.mode = mode;
    MusicFrame frame;

    std::mt19937 rng (42);
    std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
    std::vector<float> in (chunk), l (chunk), r (chunk);

    RunResult res;
    double sum2 = 0;
    long count = 0;
    double stepAcc = 0;
    const int chunks = (int) (seconds * sr / chunk);
    for (int c = 0; c < chunks; ++c)
    {
        stepAcc += chunk / sr * SimConstants::stepsPerSecond * 4.0; // ×4 скорость — больше смен нот
        while (stepAcc >= 1) { sim.step (SimConstants::dt); stepAcc -= 1; }
        computeMusic (sim.system(), mp, frame);
        eng.update (frame);
        for (int i = 0; i < chunk; ++i) { in[(size_t) i] = silentInput ? 0.f : dist (rng); l[(size_t) i] = r[(size_t) i] = 0; }
        eng.process (in.data(), l.data(), r.data(), chunk);
        for (int i = 0; i < chunk; ++i)
        {
            for (float s : { l[(size_t) i], r[(size_t) i] })
            {
                if (! std::isfinite (s)) res.finite = false;
                res.peak = std::max (res.peak, (double) std::abs (s));
                sum2 += (double) s * s;
                ++count;
            }
        }
    }
    res.rms = std::sqrt (sum2 / (double) count);
    res.voices = eng.activeVoices();
    return res;
}

static void testEngine()
{
    for (NoteMode m : { NoteMode::Quantized, NoteMode::Glide, NoteMode::Wave })
    {
        const auto silent = runEngine (m, true, 2.0);
        CHECK (silent.finite && silent.peak == 0.0, "mode %d: silence in → silence out (peak %g)", (int) m, silent.peak);

        const auto noise = runEngine (m, false, 4.0);
        CHECK (noise.finite, "mode %d: non-finite output", (int) m);
        CHECK (noise.rms > 1e-3, "mode %d: too quiet (rms %g)", (int) m, noise.rms);
        CHECK (noise.peak < 20.0, "mode %d: too loud (peak %g)", (int) m, noise.peak);
        CHECK (noise.voices == 6, "mode %d: voices %d", (int) m, noise.voices);
        std::printf ("mode %d: noise rms %.3f peak %.3f voices %d\n", (int) m, noise.rms, noise.peak, noise.voices);
    }
}

// Цепочка: два извлекателя Figure-8. A (Beta) слушает вход, B (Gamma) — выход A.
static double runChain (ModuleChain& chain, const BodySystem& sys, bool silent, double seconds)
{
    MusicParams mp;
    MusicFrame fr;
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
    float inL[32], inR[32], wl[32], wr[32];
    double sum2 = 0; long n = 0;
    for (int c = 0; c < (int) (seconds * 48000 / 32); ++c)
    {
        computeMusic (sys, mp, fr);
        for (int i = 0; i < 32; ++i) inL[i] = inR[i] = silent ? 0.f : dist (rng);
        chain.process (sys, fr, mp, 12, inL, inR, wl, wr, 32);
        for (int i = 0; i < 32; ++i) { CHECK (std::isfinite (wl[i]) && std::isfinite (wr[i]), "chain non-finite"); sum2 += wl[i] * wl[i]; ++n; }
    }
    return std::sqrt (sum2 / (double) n);
}

static void testChain()
{
    const BodySystem sys = buildScenario (Scenario::Figure8); // 0 carrier, 1 и 2 extractors
    ModuleChain chain;
    chain.prepare (48000);

    CHECK (runChain (chain, sys, true, 1.0) == 0.0, "chain: silence → silence");
    const double both = runChain (chain, sys, false, 2.0);
    CHECK (both > 1e-3, "chain: both to output rms %g", both);

    // B берёт выход A; A только подаёт сигнал дальше
    ModuleSettings a, b;
    a.toOutput = false;
    b.source = 1;
    chain.setSettings (1, a);
    chain.setSettings (2, b);
    CHECK (chain.resolvedSource (sys, 2) == 1, "B source = A");
    chain.reset();
    const double serial = runChain (chain, sys, false, 2.0);
    CHECK (serial > 1e-5, "chain: serial rms %g", serial);

    // источник ниже по цепочке → вход дорожки (петель не бывает)
    chain.setOrder (2, -1); // B теперь первым
    CHECK (chain.resolvedSource (sys, 2) == kSourceInput, "source below in chain falls back to Input");
    // источник не извлекатель → вход
    b.source = 0;
    chain.setSettings (2, b);
    CHECK (chain.resolvedSource (sys, 2) == kSourceInput, "carrier as source falls back to Input");

    // A выключен из выхода, B на Input — звучит только B
    std::printf ("chain: both %.4f serial %.4f\n", both, serial);
}

int main (int argc, char** argv)
{
    if (argc > 1 && std::strcmp (argv[1], "dump") == 0)
        return dump();

    testMusic();
    testEngine();
    testChain();
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
