// Тесты ядра без JUCE.
//   core_tests dump   — печатает JSON в формате js_reference.mjs (сверка: compare.py)
//   core_tests        — проверки DSP и музыки, код возврата ≠ 0 при провале

#include "../src/core/Scenarios.h"
#include "../src/core/Simulation.h"
#include "../src/core/Music.h"
#include "../src/core/PadEngine.h"
#include "../src/core/ModuleChain.h"
#include "../src/core/ShiftModule.h"
#include "../src/core/BendModule.h"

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
    for (int sc = 0; sc < kNumPadScenarios; ++sc)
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

static RunResult runEngine (NoteMode mode, bool silentInput, double seconds, double focus = 1.0)
{
    const double sr = 48000;
    const int chunk = 32;
    PadEngine eng;
    PadParams pp;
    pp.mode = mode;
    pp.focus = focus;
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

static void testColor()
{
    // Color: широкие полосы — вход проходит почти с исходной громкостью, без «звона»
    const auto color = runEngine (NoteMode::Quantized, false, 3.0, 0.0);
    const auto half = runEngine (NoteMode::Quantized, false, 3.0, 0.5);
    CHECK (color.finite && half.finite, "color non-finite");
    CHECK (color.rms > 0.02 && color.peak < 20.0, "color rms %g peak %g", color.rms, color.peak);
    const auto silent = runEngine (NoteMode::Quantized, true, 1.0, 0.0);
    CHECK (silent.peak <= 0.0, "color: silence → silence");
    std::printf ("focus 0 (Color): rms %.3f peak %.3f | focus 0.5: rms %.3f peak %.3f\n", color.rms, color.peak, half.rms, half.peak);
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

    std::printf ("chain: both %.4f serial %.4f\n", both, serial);

    // Volume / Mute / Solo
    CHECK (volumeGain (kVolumeMinDb) == 0.0f && std::abs (volumeGain (0) - 1.0f) < 1e-6f
           && std::abs (volumeGain (24) - 15.85f) < 0.01f, "volumeGain");
    {
        ModuleChain c2;
        c2.prepare (48000);
        ModuleSettings s1, s2;
        s1.mute = true; s2.mute = true;
        c2.setSettings (1, s1); c2.setSettings (2, s2);
        CHECK (runChain (c2, sys, false, 1.0) == 0.0, "both muted → silence");
        s2.mute = false; s2.volumeDb = kVolumeMinDb;
        c2.setSettings (2, s2);
        CHECK (runChain (c2, sys, false, 1.0) == 0.0, "-inf volume → silence");
        // соло у замьюченного A: слышен только A, B (не соло) молчит
        s1.solo = true;
        s2.volumeDb = 0;
        c2.setSettings (1, s1); c2.setSettings (2, s2);
        const double soloA = runChain (c2, sys, false, 1.5);
        CHECK (c2.soloActive() && soloA > 1e-3, "solo overrides mute (rms %g)", soloA);
        s1.solo = false; s1.mute = true; s2.solo = false;
        c2.setSettings (1, s1); c2.setSettings (2, s2);
        const double onlyB = runChain (c2, sys, false, 1.5);
        CHECK (! c2.soloActive() && onlyB > 1e-3, "B alone audible (rms %g)", onlyB);
    }
}

// AGC резонатора: пила вне лада (−36 дБ в Ring без AGC) и в ладу (+25 дБ) → ближе к уровню входа
static double resonatorLevelDb (double focus, double freq)
{
    const BodySystem sys = buildScenario (Scenario::Figure8);
    ModuleChain ch;
    ch.prepare (48000);
    ModuleSettings m;
    m.type = ModuleType::Resonator;
    m.focus = (float) focus;
    ch.setSettings (1, m);
    ch.setSettings (2, m);
    MusicParams mp;
    MusicFrame fr;
    float l[32], r[32], wl[32], wr[32];
    double s2 = 0, i2 = 0;
    long idx = 0, n = 0;
    for (int c = 0; c < 48000 * 5 / 32; ++c)
    {
        computeMusic (sys, mp, fr);
        for (int i = 0; i < 32; ++i, ++idx)
            l[i] = r[i] = (float) (0.5 * (2.0 * std::fmod ((double) idx * freq / 48000.0, 1.0) - 1.0));
        ch.process (sys, fr, mp, 12, l, r, wl, wr, 32);
        if (c > 48000 * 2 / 32)
            for (int i = 0; i < 32; ++i) { s2 += wl[i] * wl[i]; i2 += l[i] * l[i]; ++n; }
    }
    return 20 * std::log10 (std::sqrt (s2 / n) / std::sqrt (i2 / n) + 1e-12);
}

static void testAgc()
{
    const double offScale = resonatorLevelDb (1.0, 220.0), inScale = resonatorLevelDb (1.0, 233.08);
    const double color = resonatorLevelDb (0.0, 220.0);
    std::printf ("AGC: ring off-scale %.1f dB, ring in-scale %.1f dB, color %.1f dB\n", offScale, inScale, color);
    CHECK (offScale > -24.0, "AGC lifts off-scale ring (%.1f dB)", offScale);
    CHECK (inScale < 6.0 && inScale > -10.0, "AGC tames in-scale ring (%.1f dB)", inScale);
    CHECK (color > -6.0 && color < 6.0, "color near input level (%.1f dB)", color);
}

// мощность сигнала на частоте f (Гёрцель)
static double goertzel (const std::vector<float>& x, double f, double sr)
{
    const double w = 2 * 3.14159265358979323846 * f / sr, c = 2 * std::cos (w);
    double s1 = 0, s2 = 0;
    for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}

static void testShift()
{
    const double sr = 48000;
    for (int offset : { 0, 7, 12, 19 })
    {
        ShiftModule m;
        m.prepare (sr);
        ModuleSettings st;
        st.attack = 0.005f;
        st.rangeOct = 2.0f;
        ModuleContext ctx;
        ctx.root = 48;
        VoiceTarget t;
        t.key = voiceKey (1, 0);
        t.note = 48 + offset;
        t.pitch = (float) t.note;
        ctx.targets = &t;
        ctx.numTargets = 1;

        std::vector<float> out;
        float inL[32], inR[32], ol[32], orr[32];
        long idx = 0;
        for (int c = 0; c < (int) (1.0 * sr / 32); ++c)
        {
            m.update (st, ctx);
            for (int i = 0; i < 32; ++i, ++idx) inL[i] = inR[i] = (float) std::sin (2 * 3.14159265358979323846 * 440.0 * (double) idx / sr) * 0.5f;
            m.process (inL, inR, ol, orr, 32);
            for (int i = 0; i < 32; ++i) { CHECK (std::isfinite (ol[i]), "shift non-finite"); if (c > 300) out.push_back (ol[i]); }
        }
        const double want = 440.0 * std::pow (2.0, offset / 12.0);
        const double pWant = goertzel (out, want, sr), pOrig = goertzel (out, 440.0, sr);
        if (offset == 0)
            CHECK (pWant > 1e3, "shift 0: passthrough power %g", pWant);
        else
            CHECK (pWant > 20 * pOrig, "shift %+d: power at %.1f Hz %.3g vs at 440 Hz %.3g", offset, want, pWant, pOrig);
        std::printf ("shift %+3d st: %.1f Hz / 440 Hz power ratio %.1f\n", offset, want, offset == 0 ? 1.0 : pWant / std::max (pOrig, 1e-12));
    }

    // пустота — без сдвига; смещение от корня
    ModuleContext ctx;
    ctx.root = 48;
    VoiceTarget v;
    v.key = voiceKey (2, kVoidSource);
    v.note = 36;
    CHECK (ShiftModule::offsetFor (v, ctx, 1) == 0.0, "void offset 0");
    v.key = voiceKey (2, 0);
    v.note = 55;
    CHECK (ShiftModule::offsetFor (v, ctx, 1) == 7.0, "ring offset");
    v.note = 48 + 29; // далёкое кольцо: +29 → свернуть в октаву = +5, в 2 октавы = +5, в 3 = +29
    CHECK (ShiftModule::offsetFor (v, ctx, 1) == 5.0, "fold 1 oct: %g", ShiftModule::offsetFor (v, ctx, 1));
    CHECK (ShiftModule::offsetFor (v, ctx, 2) == 5.0, "fold 2 oct: %g", ShiftModule::offsetFor (v, ctx, 2));
    CHECK (ShiftModule::offsetFor (v, ctx, 3) == 29.0, "fold 3 oct: %g", ShiftModule::offsetFor (v, ctx, 3));
}

static void testBend()
{
    // натяжение: граница поля — 0, носитель — 1, линейно при curve 0
    CHECK (BendModule::tension (40, 40, 0) == 0.0 && BendModule::tension (50, 40, 0) == 0.0, "tension edge/outside");
    CHECK (std::abs (BendModule::tension (0, 40, 0) - 1.0) < 1e-12, "tension at carrier");
    CHECK (std::abs (BendModule::tension (20, 40, 0) - 0.5) < 1e-12, "tension linear half");
    CHECK (BendModule::tension (20, 40, 1) < 0.05, "curve 1: almost nothing at half");

    const double sr = 48000;
    for (double dist : { 0.0, 20.0, 60.0 })
    {
        BendModule m;
        m.prepare (sr);
        ModuleSettings st;
        st.bendAmount = 2; st.bendCurve = 0; st.vibDepth = 0; st.bendResponse = 0.02f;
        ModuleContext ctx;
        ctx.fieldRadius = 40;
        ctx.carrierDistance = dist;
        std::vector<float> out;
        float inL[32], inR[32], ol[32], orr[32];
        long idx = 0;
        for (int c = 0; c < (int) (1.0 * sr / 32); ++c)
        {
            m.update (st, ctx);
            for (int i = 0; i < 32; ++i, ++idx) inL[i] = inR[i] = (float) std::sin (2 * 3.14159265358979323846 * 440.0 * (double) idx / sr) * 0.5f;
            m.process (inL, inR, ol, orr, 32);
            for (int i = 0; i < 32; ++i) { CHECK (std::isfinite (ol[i]), "bend non-finite"); if (c > 300) out.push_back (ol[i]); }
        }
        const double wantSt = dist >= 40 ? 0.0 : 2.0 * (1.0 - dist / 40.0);
        const double want = 440.0 * std::pow (2.0, wantSt / 12.0);
        const double pw = goertzel (out, want, sr);
        const double p440 = dist >= 40 ? 1.0 : goertzel (out, 440.0, sr);
        std::printf ("bend at distance %4.0f: expected %+.2f st (%.1f Hz), power ratio vs 440 Hz %.1f\n", dist, wantSt, want, dist >= 40 ? 1.0 : pw / std::max (p440, 1e-12));
        if (dist < 40) CHECK (pw > 10 * p440, "bend at %g: %.1f Hz not dominant", dist, want);
        else CHECK (pw > 1e3, "outside field: passthrough");
    }
}

int main (int argc, char** argv)
{
    if (argc > 1 && std::strcmp (argv[1], "dump") == 0)
        return dump();

    testMusic();
    testEngine();
    testChain();
    testShift();
    testColor();
    testAgc();
    testBend();
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
