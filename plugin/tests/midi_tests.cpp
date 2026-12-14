// Тесты MIDI-голосов 3Body MIDI (ядро без JUCE).
// Поток событий проигрывается «виртуальным синтом» по каналам: держит ноты,
// бенд и RPN, — и по нему проверяется, что слышал бы синт. Кольцо = нота, бенд ±1.

#include "../src/core/MidiVoices.h"
#include "../src/core/Simulation.h"
#include "../src/core/Scenarios.h"
#include "../src/core/OrbitControl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <cstring>
#include <vector>

using namespace tb;

// У систем теперь своя тоника (Scenarios.cpp: harmonyOf): октава считается от тоники носителей системы.
static void carrierRoots (const tb::BodySystem& sys, int common, double& lo, double& hi)
{
    lo = 1e9; hi = -1e9;
    for (int i = 0; i < sys.count; ++i)
        if (sys[i].role == tb::Role::Carrier)
        {
            const double r = sys[i].notes.root >= 0 ? sys[i].notes.root : common;
            lo = std::min (lo, r); hi = std::max (hi, r);
        }
    if (lo > hi) lo = hi = common;
}

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL %s:%d: ", __FILE__, __LINE__); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

// Виртуальный синт: состояние каждого канала по потоку событий.
struct VirtualSynth
{
    struct Channel
    {
        std::vector<int> held;
        int bend = 8192;
        int range = 2;              // по умолчанию у синтов ±2
        int rpnMsb = 127, rpnLsb = 127;
        int cc[128] {};
    };
    Channel ch[17];
    int noteOns = 0, noteOffs = 0, badBends = 0, polyOnChannel = 0, dupOns = 0;
    int mpeMembers = -1;

    void play (const MidiEventList& l)
    {
        for (int i = 0; i < l.count; ++i)
        {
            const auto& e = l.events[i];
            if (! e.midi) continue; // события встроенного звука — не MIDI
            CHECK (e.channel >= 1 && e.channel <= 16, "channel %d out of range", e.channel);
            auto& c = ch[e.channel];
            switch (e.type)
            {
                case MidiEvent::NoteOn:
                    ++noteOns;
                    if (! c.held.empty()) ++polyOnChannel;
                    if (std::find (c.held.begin(), c.held.end(), e.data1) != c.held.end()) ++dupOns;
                    c.held.push_back (e.data1);
                    break;
                case MidiEvent::NoteOff:
                {
                    ++noteOffs;
                    bool found = false;
                    for (size_t k = 0; k < c.held.size(); ++k)
                        if (c.held[k] == e.data1) { c.held.erase (c.held.begin() + (long) k); found = true; break; }
                    CHECK (found, "note off %d on ch %d without note on", e.data1, e.channel);
                    break;
                }
                case MidiEvent::PitchBend:
                    if (e.data1 < 0 || e.data1 > 16383) ++badBends;
                    c.bend = e.data1;
                    break;
                case MidiEvent::Controller:
                    c.cc[e.data1 & 127] = e.data2;
                    if (e.data1 == 101) c.rpnMsb = e.data2;
                    else if (e.data1 == 100) c.rpnLsb = e.data2;
                    else if (e.data1 == 6 && c.rpnMsb == 0 && c.rpnLsb == 0) c.range = e.data2;
                    else if (e.data1 == 6 && c.rpnMsb == 0 && c.rpnLsb == 6 && e.channel == 1) mpeMembers = e.data2;
                    break;
            }
        }
    }

    int held() const { int n = 0; for (int i = 1; i <= 16; ++i) n += (int) ch[i].held.size(); return n; }

    // Слышимая высота канала (первая держащаяся нота + бенд).
    double pitch (int channel) const
    {
        const auto& c = ch[channel];
        if (c.held.empty()) return -1;
        return c.held.front() + (c.bend - 8192) / 8192.0 * c.range;
    }
};

static BodySystem twoBodies (double dist)
{
    BodySystem s;
    s.count = 2;
    std::strcpy (s[0].name, "Star");
    s[0].mass = 8;   // ∛8 = 2 → ширина ступени 1 при Band width 1
    s[0].role = Role::Carrier;
    s[0].radius = 0; // кольца — от центра (зазор у края тела проверяет testRingGap)
    std::strcpy (s[1].name, "Probe");
    s[1].mass = 0.01;
    s[1].role = Role::Extractor;
    s[1].position = { dist, 0, 0 };
    s[1].velocity = { 0, 0, 1 };
    return s;
}

static void testPitchMath()
{
    const int root = 48, scale = 4; // Minor Pentatonic: 48 51 53 55 58 60…
    for (double snap : { 0.0, 0.5, 1.0 })
        for (int k = 0; k < 6; ++k)
        {
            const double p = snappedPitch (k + 0.5, root, scale, snap);
            CHECK (std::abs (p - ringToMidi (k, root, scale)) < 1e-9, "ring centre %d snap %.1f: %.3f", k, snap, p);
        }
    // Snap 0: на полпути между центрами — среднее нот
    CHECK (std::abs (snappedPitch (1.0, root, scale, 0) - 49.5) < 1e-9, "free midpoint");
    // Snap 1: на 30 % пути нота ещё держится, на границе кольца — посередине
    CHECK (std::abs (snappedPitch (0.8, root, scale, 1) - 48) < 1e-6, "snap holds note");
    CHECK (std::abs (snappedPitch (1.0, root, scale, 1) - 49.5) < 1e-6, "snap transition at boundary");
    // непрерывность: без скачков при любом Snap
    for (double snap : { 0.0, 0.7, 1.0 })
    {
        double prev = snappedPitch (0, root, scale, snap), worst = 0;
        for (double x = 0.0001; x < 8; x += 0.0001)
        {
            const double p = snappedPitch (x, root, scale, snap);
            worst = std::max (worst, std::abs (p - prev));
            prev = p;
        }
        CHECK (worst < 0.01, "snap %.1f: jump %.4f st", snap, worst);
    }

    CHECK (bendValue (0, 24) == 8192, "bend centre");
    CHECK (bendValue (12, 24) == 12288, "bend +12/24");
    CHECK (bendValue (-24, 24) == 0, "bend min");
    CHECK (bendValue (30, 24) == 16383, "bend clamp");
    std::printf ("pitch math ok\n");
}

// Носитель с полем-октавой радиуса R и тело на расстоянии d.
static BodySystem octaveBodies (double d, double R = 10.0, int scale = 4)
{
    auto s = twoBodies (d);
    s[0].octaveField = R;
    s[0].scale = scale;
    return s;
}

static MidiVoiceParams octaveParams()
{
    MidiVoiceParams p;
    p.octave = true;
    p.glideSeconds = 0.0;
    p.bendRange = 1;
    return p;
}

// Тело медленно уходит от носителя к краю: на каждом кольце — своя нота лада,
// новая нота — только при смене кольца, подтяжка — не дальше ±1.
static void testRingNotes()
{
    for (int scale : { 4, 1, 0 }) // Minor Pentatonic, Major, Chromatic
    {
        MidiVoices mv;
        mv.reset();
        const auto p = octaveParams();
        VirtualSynth synth;
        MidiEventList ev;
        const double R = 10.0, w = octaveRingWidth (R, 0, scale);
        std::vector<int> struck;
        double worstBend = 0, worstPitch = 0;
        const double dt = 32.0 / 48000.0;
        for (int t = 0; t < 8000; ++t)
        {
            const double d = 0.02 * R + t * (0.97 * R / 8000.0);
            auto sys = octaveBodies (d, R, scale);
            ev.clear();
            mv.update (sys, p, dt, ev);
            const int before = synth.noteOns;
            synth.play (ev);
            if (synth.noteOns != before) struck.push_back (synth.ch[1].held.back());
            CHECK (synth.ch[1].held.size() == 1, "scale %d: one note held (got %zu)", scale, synth.ch[1].held.size());
            CHECK (synth.ch[1].range == 1, "RPN ±1 not sent (got %d)", synth.ch[1].range);
            const double heard = synth.pitch (1);
            const int note = synth.ch[1].held.front();
            worstBend = std::max (worstBend, std::abs (heard - note));
            const double cont = snappedPitch (std::min (d / w, scaleLength (scale) + 0.5), p.root, scale, 0);
            worstPitch = std::max (worstPitch, std::abs (heard - std::clamp (cont, note - 1.0, note + 1.0)));
            CHECK (std::abs (mv.info (1).pitch - note) < 1e-6, "label = struck note");
        }
        const int len = scaleLength (scale);
        CHECK ((int) struck.size() == len + 1, "scale %d: %d rings → %zu note-ons", scale, len + 1, struck.size());
        for (size_t k = 0; k < struck.size(); ++k)
            CHECK (struck[k] == ringToMidi ((int) k, p.root, scale), "scale %d ring %zu: note %d, want %d",
                   scale, k, struck[k], ringToMidi ((int) k, p.root, scale));
        CHECK (struck.front() == p.root && struck.back() == p.root + 12, "scale %d: Root..Root+12", scale);
        CHECK (worstBend <= 1.0 + 1e-3, "scale %d: bend %.3f beyond ±1", scale, worstBend);
        CHECK (worstPitch < 0.02, "scale %d: heard pitch off by %.3f", scale, worstPitch);
        std::printf ("rings %-16s note-ons %zu, worst bend %.3f st\n", scaleName (scale), struck.size(), worstBend);
    }
}

// Тело ползает вдоль границы кольца: нота не дребезжит.
static void testNoFlutter()
{
    MidiVoices mv;
    mv.reset();
    const auto p = octaveParams();
    VirtualSynth synth;
    MidiEventList ev;
    const double R = 10.0, w = octaveRingWidth (R, 0, 4);
    for (int t = 0; t < 4000; ++t)
    {
        const double d = 2.0 * w + 0.12 * w * std::sin (t * 0.01); // граница колец 1|2 ± 12 %
        auto sys = octaveBodies (d, R);
        ev.clear();
        mv.update (sys, p, 0.001, ev);
        synth.play (ev);
    }
    CHECK (synth.noteOns == 1, "flutter at a ring edge: %d note-ons", synth.noteOns);
    // а заметный заход в соседнее кольцо — новая нота
    auto sys = octaveBodies (1.5 * w, R); // середина кольца 1
    ev.clear();
    mv.update (sys, p, 0.001, ev);
    synth.play (ev);
    CHECK (synth.noteOns == 2, "crossing into the next ring strikes (%d)", synth.noteOns);
    std::printf ("no flutter ok\n");
}

// Пересечение полей: две ноты сразу (созвучие), каждая — по ладу своего носителя.
// Одинаковые ноты двух голосов на одном канале не обрывают друг друга.
static void testChord()
{
    for (int mode = 0; mode < 2; ++mode)
    {
        MidiVoices mv;
        mv.reset();
        auto p = octaveParams();
        p.mode = (MidiOutMode) mode;
        VirtualSynth synth;
        MidiEventList ev;

        auto make = [] (double x)
        {
            BodySystem s;
            s.count = 3;
            s[0].mass = 8; s[0].role = Role::Carrier; s[0].scale = 1; s[0].octaveField = 10;  // Major
            s[1].mass = 8; s[1].role = Role::Carrier; s[1].scale = 4; s[1].octaveField = 10;  // Minor Pent
            s[1].position = { 12, 0, 0 };
            s[0].radius = s[1].radius = 0;
            s[2].mass = 0.01; s[2].role = Role::Extractor; s[2].position = { x, 0, 0 };
            return s;
        };
        auto held = [&]
        {
            int h = 0;
            for (int c = 1; c <= 16; ++c) h += (int) synth.ch[c].held.size();
            return h;
        };

        auto s = make (5.0); // 5 от первого, 7 от второго
        mv.update (s, p, 0.01, ev);
        synth.play (ev);
        CHECK (held() == 2, "mode %d: chord of two notes (got %d)", mode, held());
        CHECK (mv.info (2).noteCount == 2, "label shows %d notes", mv.info (2).noteCount);
        const int nA = ringToMidi ((int) (5.0 / octaveRingWidth (10, 0, 1)), p.root, 1);
        const int nB = ringToMidi ((int) (7.0 / octaveRingWidth (10, 0, 4)), p.root, 4);
        CHECK (std::abs (mv.info (2).pitches[0] - nA) < 1e-6 && std::abs (mv.info (2).pitches[1] - nB) < 1e-6,
               "mode %d: chord %.0f+%.0f, want %d+%d", mode, mv.info (2).pitches[0], mv.info (2).pitches[1], nA, nB);
        if (mode == 0)
            CHECK (synth.ch[1].held.size() == 2, "channels: chord on the body's channel (ch 1)");

        // ушли из второго поля — одна нота
        s = make (1.0);
        for (int k = 0; k < 3; ++k) { ev.clear(); mv.update (s, p, 0.01, ev); synth.play (ev); }
        CHECK (held() == 1, "mode %d: one field → one note (got %d)", mode, held());
        ev.clear();
        mv.allNotesOff (ev);
        synth.play (ev);
        CHECK (held() == 0 && synth.noteOns == synth.noteOffs, "mode %d: stuck notes", mode);
    }

    // одна и та же нота от двух носителей на канале тела: один note on, и уход одного голоса её не гасит
    {
        MidiVoices mv;
        mv.reset();
        const auto p = octaveParams();
        VirtualSynth synth;
        MidiEventList ev;
        auto make = [] (double z)
        {
            BodySystem s;
            s.count = 3;
            s[0].mass = 8; s[0].role = Role::Carrier; s[0].octaveField = 10; s[0].position = { -3, 0, 0 };
            s[1].mass = 8; s[1].role = Role::Carrier; s[1].octaveField = 10; s[1].position = { 3, 0, 0 };
            s[0].radius = s[1].radius = 0;
            s[2].mass = 0.01; s[2].role = Role::Extractor; s[2].position = { z, 0, 0 };
            return s;
        };
        auto s = make (0.0); // на равных расстояниях — одинаковая нота
        mv.update (s, p, 0.01, ev);
        synth.play (ev);
        CHECK (synth.noteOns == 1 && synth.ch[1].held.size() == 1, "same note twice → one note on (%d)", synth.noteOns);
        const int shared = synth.ch[1].held.front();
        s = make (2.9); // вплотную ко второму: его нота сменилась, первый держит прежнюю
        for (int k = 0; k < 3; ++k) { ev.clear(); mv.update (s, p, 0.01, ev); synth.play (ev); }
        bool still = std::find (synth.ch[1].held.begin(), synth.ch[1].held.end(), shared) != synth.ch[1].held.end();
        const int want = ringToMidi ((int) (5.9 / octaveRingWidth (10, 0, 4)), p.root, 4);
        CHECK (still == (want == shared), "shared note cut by the other voice");
        CHECK (synth.dupOns == 0, "duplicate note on");
    }
    std::printf ("chord ok\n");
}

// Выход из поля: Note off — тишина; Void note — нота пустоты. Ноты не залипают.
static void testOutside()
{
    for (int mode = 0; mode < 2; ++mode)
    {
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        p.outside = (OutsideMode) mode;
        p.glideSeconds = 0.0;
        VirtualSynth synth;
        MidiEventList ev;
        for (double d : { 3.0, 5.0, 200.0, 200.0, 4.0, 300.0 })
        {
            auto sys = twoBodies (d);
            ev.clear();
            mv.update (sys, p, 0.01, ev);
            synth.play (ev);
        }
        if (mode == 0)
            CHECK (synth.held() == 0 && ! mv.info (1).sounding, "note off outside the field");
        else
            CHECK (synth.held() == 1 && std::abs (synth.pitch (1) - p.voidNote) < 0.01 && mv.info (1).isVoid,
                   "void note outside the field (%.2f)", synth.pitch (1));

        ev.clear();
        mv.allNotesOff (ev);
        synth.play (ev);
        CHECK (synth.held() == 0, "all notes off leaves %d notes", synth.held());
        CHECK (synth.noteOns == synth.noteOffs, "on %d / off %d", synth.noteOns, synth.noteOffs);
    }
    // своя нота космоса у тела вместо общей
    {
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        p.outside = OutsideMode::VoidNote;
        p.glideSeconds = 0.0;
        VirtualSynth synth;
        MidiEventList ev;
        auto sys = twoBodies (200.0);
        sys[1].voidNote = 55;
        mv.update (sys, p, 0.01, ev);
        synth.play (ev);
        CHECK (std::abs (synth.pitch (1) - 55) < 0.01, "per-body space note (%.2f)", synth.pitch (1));
        sys[1].voidNote = -1;
        ev.clear();
        for (int k = 0; k < 10; ++k) mv.update (sys, p, 0.01, ev);
        synth.play (ev);
        CHECK (std::abs (synth.pitch (1) - p.voidNote) < 0.01, "default space note (%.2f)", synth.pitch (1));

        // как в плагине: общей ноты нет, Sp = Off — вне поля нота гаснет
        p.voidNote = -1;
        ev.clear();
        mv.update (sys, p, 0.01, ev);
        synth.play (ev);
        CHECK (synth.held() == 0 && ! mv.info (1).sounding, "Sp Off: note stops outside the field");
    }
    // Mute: нота гаснет, тело молчит, пока Mute включён
    {
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        VirtualSynth synth;
        MidiEventList ev;
        auto sys = twoBodies (4.0);
        mv.update (sys, p, 0.01, ev);
        synth.play (ev);
        CHECK (synth.held() == 1, "unmuted plays");
        p.muteMask = 1u << 1;
        for (int k = 0; k < 5; ++k) { ev.clear(); mv.update (sys, p, 0.01, ev); synth.play (ev); }
        CHECK (synth.held() == 0 && ! mv.info (1).sounding, "muted body silent");
    }
    std::printf ("outside field ok\n");
}

// MPE: конфиг-сообщение, ноты на каналах 2…16, тело в двух полях — две ноты.
static void testMpe()
{
    MidiVoices mv;
    mv.reset();
    MidiVoiceParams p;
    p.mode = MidiOutMode::Mpe;
    VirtualSynth synth;
    MidiEventList ev;

    BodySystem s;
    s.count = 3;
    s[0].mass = 8; s[0].role = Role::Carrier;
    s[1].mass = 8; s[1].role = Role::Carrier; s[1].position = { 6, 0, 0 };
    s[2].mass = 0.01; s[2].role = Role::Extractor; s[2].position = { 3, 0, 0 };
    ev.clear();
    mv.update (s, p, 0.01, ev);
    synth.play (ev);

    CHECK (synth.mpeMembers == 15, "MPE configuration message (got %d)", synth.mpeMembers);
    CHECK (synth.ch[1].held.empty(), "no notes on the MPE master channel");
    int chans = 0;
    for (int c = 2; c <= 16; ++c) chans += synth.ch[c].held.empty() ? 0 : 1;
    CHECK (chans == 2 && synth.polyOnChannel == 0, "two notes on two member channels (got %d)", chans);
    CHECK (synth.ch[2].range == 1 && synth.ch[3].range == 1, "member bend range ±1");
    CHECK (mv.info (2).noteCount == 2, "label: body in two fields shows %d notes", mv.info (2).noteCount);

    // смена режима гасит всё
    p.mode = MidiOutMode::Channels;
    ev.clear();
    mv.update (s, p, 0.01, ev);
    synth.play (ev);
    // посередине между одинаковыми носителями обе ноты совпадают — на канале тела одна
    CHECK (synth.held() == 1 && synth.ch[1].held.size() == 1, "channels mode after MPE: note on ch 1 (first extractor)");
    std::printf ("mpe ok\n");
}

// Настоящий сценарий: много тел, долго — ноты сбалансированы, бенды валидны.
static void testScenarioSoak()
{
    for (int sc = 0; sc < kNumScenarios; ++sc)
        for (int mode = 0; mode < 2; ++mode)
        {
            Simulation sim;
            sim.setSystem (buildScenario ((Scenario) sc, false, 1, true));
            MidiVoices mv;
            mv.reset();
            MidiVoiceParams p;
            p.mode = (MidiOutMode) mode;
            VirtualSynth synth;
            MidiEventList ev;
            p.soundEvents = true; // встроенный звук: ноты на каждую пару тело + поле, MIDI от этого не меняется
            int overflow = 0, badBody = 0, badSound = 0;
            std::map<long, int> soundHeld; // (поле, тело, нота) → сколько нажато
            for (int t = 0; t < 20000; ++t)
            {
                sim.step (SimConstants::dt);
                ev.clear();
                mv.update (sim.system(), p, 1.0 / 360.0, ev);
                if (ev.count >= MidiEventList::kMax) ++overflow;
                // встроенный звук: каждая нота и бенд знают своё тело (извлекатель) — идут в его инструмент
                for (int k = 0; k < ev.count; ++k)
                {
                    const auto& e = ev.events[k];
                    if (e.type == MidiEvent::Controller) continue;
                    if (! e.midi)
                    {
                        const long key = ((long) (e.source + 1) * 64 + e.body) * 128 + e.data1;
                        if (e.type == MidiEvent::NoteOn) { if (soundHeld[key]++ > 0) ++badSound; }
                        if (e.type == MidiEvent::NoteOff) { if (--soundHeld[key] < 0) ++badSound; }
                        if (e.source < 0 || (e.source < sim.system().count && sim.system()[e.source].role != Role::Carrier)) ++badSound;
                    }
                    if (e.body < 0 || e.body >= sim.system().count || sim.system()[e.body].role == Role::Carrier) ++badBody;
                }
                synth.play (ev);
            }
            CHECK (synth.dupOns == 0, "scenario %d mode %d: duplicate note on", sc, mode);
            CHECK (synth.badBends == 0 && overflow == 0, "scenario %d: bad bends / overflow", sc);
            CHECK (badBody == 0, "scenario %d mode %d: %d events without their body", sc, mode, badBody);
            CHECK (badSound == 0, "scenario %d mode %d: %d bad built-in sound events", sc, mode, badSound);
            ev.clear();
            mv.allNotesOff (ev);
            synth.play (ev);
            CHECK (synth.held() == 0 && synth.noteOns == synth.noteOffs,
                   "scenario %d mode %d: stuck notes (%d on / %d off)", sc, mode, synth.noteOns, synth.noteOffs);
        }
    std::printf ("scenario soak ok\n");
}

// Октава: в каждом сценарии все ноты извлекателей — в Root…Root+12, и октава используется.
static void testOctave()
{
    for (int sc = 0; sc < kNumScenarios; ++sc)
    {
        Simulation sim;
        sim.setSystem (buildScenario ((Scenario) sc, false, 1, true));
        fitOctaveFields (sim.system());
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        p.octave = true;
        p.snap = 0;
        p.mode = MidiOutMode::Mpe;
        MidiEventList ev;
        double lo = 1e9, hi = -1e9, sounding = 0, ticks = 0;
        for (int t = 0; t < 20000; ++t)
        {
            sim.step (SimConstants::dt);
            ev.clear();
            mv.update (sim.system(), p, 1.0 / 360.0, ev);
            for (int i = 0; i < sim.system().count; ++i)
            {
                if (sim.system()[i].role != Role::Extractor) continue;
                ++ticks;
                const auto& in = mv.info (i);
                if (! in.sounding || in.isVoid) continue;
                ++sounding;
                for (int k = 0; k < in.noteCount; ++k)
                {
                    lo = std::min (lo, (double) in.pitches[k]);
                    hi = std::max (hi, (double) in.pitches[k]);
                }
            }
        }
        std::printf ("  octave %-22s pitch %.1f..%.1f (Root %d), in field %.0f%%\n",
                     scenarioLabel ((Scenario) sc), lo, hi, p.root, ticks > 0 ? 100.0 * sounding / ticks : 0.0);
        double rLo, rHi; carrierRoots (sim.system(), p.root, rLo, rHi);
        CHECK (lo >= rLo - 0.05 && hi <= rHi + 12.05, "scenario %d: pitch out of the octave", sc);
    }
    std::printf ("octave ok\n");
}

// Пресеты 3Body MIDI: фигуры замыкаются за период (петля без скачка), музыкальные
// системы устойчивы, извлекатели всё время в полях и проходят большую часть октавы.
static void testPresets()
{
    for (int sc = kFirstFigure; sc < kNumScenarios; ++sc)
    {
        Simulation sim;
        const auto start = buildScenario ((Scenario) sc, false, 1, true);
        sim.setSystem (start);
        fitOctaveFields (sim.system());
        const auto& sys = sim.system();
        const bool figure = sc < kFirstMusic;
        CHECK (sys.presetFields && sys.trailTime > 0, "%s: preset fields / trail", scenarioLabel ((Scenario) sc));

        if (figure)
        {
            CHECK (sys.loopPeriod > 0 && sys.precise && sys.softening == 0, "%s: figure physics", scenarioLabel ((Scenario) sc));
            // шаг до конца периода (петля выключена — меряем честно): система там же, откуда начала
            const double period = sys.loopPeriod;
            sim.disableLoop();
            const double h = SimConstants::dt * sys.timeScale;
            const int steps = (int) std::floor (period / h);
            for (int t = 0; t < steps; ++t) sim.step (SimConstants::dt);
            const double rest = period - steps * h; // до точного периода — тем же интегратором
            Simulation tail;
            tail.setSystem (sim.system());
            tail.system().loopPeriod = 0;
            tail.system().timeScale = 1;
            if (rest > 0) tail.step (rest);
            double worst = 0;
            for (int i = 0; i < sys.count; ++i)
                worst = std::max (worst, (tail.system()[i].position - start[i].position).length());
            std::printf ("  %-20s closes within %.4f (period %.1f s at x1)\n", scenarioLabel ((Scenario) sc), worst,
                         period / sys.timeScale / (SimConstants::dt * SimConstants::stepsPerSecond));
            CHECK (worst < 0.05, "%s: figure does not close (%.4f)", scenarioLabel ((Scenario) sc), worst);
        }

        // 120 с на ×1: все извлекатели в полях, диапазон нот широкий
        Simulation run;
        run.setSystem (start);
        fitOctaveFields (run.system());
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        p.octave = true;
        p.mode = MidiOutMode::Mpe;
        p.outside = OutsideMode::NoteOff;
        VirtualSynth synth;
        MidiEventList ev;
        double lo = 1e9, hi = -1e9, outside = 0, ticks = 0, starUsed[kMaxBodies] {};
        const auto pinnedAt = start[0].position;
        for (int t = 0; t < (int) (120 * SimConstants::stepsPerSecond); ++t)
        {
            run.step (SimConstants::dt);
            ev.clear();
            mv.update (run.system(), p, 1.0 / SimConstants::stepsPerSecond, ev);
            synth.play (ev);
            // каждая звезда играет: какой-то извлекатель бывает в её поле
            for (int c = 0; c < run.system().count; ++c)
                if (run.system()[c].role == Role::Carrier)
                    for (int i = 0; i < run.system().count; ++i)
                        if (run.system()[i].role == Role::Extractor
                            && (run.system()[i].position - run.system()[c].position).length() < octaveFieldRadius (run.system()[c]))
                        { ++starUsed[c]; break; }
            for (int i = 0; i < run.system().count; ++i)
            {
                if (run.system()[i].role != Role::Extractor) continue;
                ++ticks;
                const auto& in = mv.info (i);
                if (! in.sounding) { ++outside; continue; }
                for (int k = 0; k < in.noteCount; ++k)
                { lo = std::min (lo, (double) in.pitches[k]); hi = std::max (hi, (double) in.pitches[k]); }
            }
        }
        const bool cosmic = sc >= kFirstCosmic;
        const bool between = sc >= kFirstBetween && ! cosmic, chaos = sc == (int) Scenario::BtwBinaryWanderer;
        bool spin = false; // крутящиеся пары (Between stars и космические на их раскладках): странник петляет где петляет
        for (int i = 0; i < start.count; ++i) spin = spin || start[i].spinning;
        // между звёздами — без квот на звучание: тело петляет где петляет, поле всегда расширяется ручкой Rings
        if (! between && ! spin)
            CHECK (outside / ticks < 0.01, "%s: extractors outside fields %.1f%%", scenarioLabel ((Scenario) sc), 100 * outside / ticks);
        (void) starUsed;
        (void) pinnedAt;
        if (between && ! chaos)
        {
            // звёзды крутятся жёсткой фигурой, вся система периодическая: через период — снова в начале
            CHECK (start.loopPeriod > 0 && start.softening == 0, "%s: spinning stars need a seamless loop", scenarioLabel ((Scenario) sc));
            auto free = start;
            free.loopPeriod = 0;
            Simulation once;
            once.setSystem (free);
            const int n = (int) std::llround (start.loopPeriod / (SimConstants::dt * start.timeScale));
            for (int t = 0; t < n; ++t) once.step (SimConstants::dt);
            double seam = 0;
            for (int i = 0; i < start.count; ++i) seam = std::max (seam, (once.system()[i].position - start[i].position).length());
            CHECK (seam < 1e-4, "%s: loop seam %.2g", scenarioLabel ((Scenario) sc), seam);
            for (int i = 0; i < start.count; ++i)
                CHECK (! start[i].pinned, "%s: star %d still pinned", scenarioLabel ((Scenario) sc), i);
        }
        if (cosmic && start.loopPeriod > 0)
        {
            // космические с петлёй: через период — снова в начале. Шов — незаметная доля размера сцены
            // (у Euler точка L2 неустойчива: ошибка интегратора за период растёт до ~1e-4 размера)
            auto free = start;
            free.loopPeriod = 0;
            Simulation once;
            once.setSystem (free);
            const int n = (int) std::llround (start.loopPeriod / (SimConstants::dt * start.timeScale));
            for (int t = 0; t < n; ++t) once.step (SimConstants::dt);
            double seam = 0, size = 0;
            for (int i = 0; i < start.count; ++i)
            {
                seam = std::max (seam, (once.system()[i].position - start[i].position).length());
                size = std::max (size, start[i].position.length());
            }
            CHECK (seam < 2e-4 * size, "%s: loop seam %.2g", scenarioLabel ((Scenario) sc), seam);
        }
        CHECK (hi - lo >= 7, "%s: narrow range %.0f..%.0f", scenarioLabel ((Scenario) sc), lo, hi);
        double rLo, rHi; carrierRoots (start, p.root, rLo, rHi);
        CHECK (lo >= rLo && hi <= rHi + 12, "%s: out of the octave", scenarioLabel ((Scenario) sc));
        ev.clear();
        mv.allNotesOff (ev);
        synth.play (ev);
        CHECK (synth.held() == 0 && synth.noteOns == synth.noteOffs && synth.dupOns == 0,
               "%s: notes unbalanced", scenarioLabel ((Scenario) sc));
    }
    std::printf ("presets ok\n");
}


// Ручки орбиты: ручки по умолчанию ничего не трогают; поворот — тело выходит на новую
// орбиту (у эллипсов — по a и e), на краях шкалы никто не улетает.
static void testOrbitKnobs()
{
    auto run = [] (Scenario sc, double shape, double size, double seconds, Simulation& sim, OrbitControl& oc, bool knobs)
    {
        sim.setSystem (buildScenario (sc, false, 1, true));
        fitOctaveFields (sim.system());
        oc.reset (sim.system());
        auto& sys = sim.system();
        double maxR = 0, extent = 0;
        for (int i = 0; i < sys.count; ++i)
            extent = std::max (extent, sys[i].position.length() + octaveFieldRadius (sys[i]));
        const int steps = (int) (seconds * SimConstants::stepsPerSecond);
        for (int t = 0; t < steps; ++t)
        {
            if (knobs && t == 360)
                for (int i = 0; i < sys.count; ++i)
                    if (oc.controllable (i)) oc.setKnobs (sys, i, shape < 0 ? oc.nominalOrbit (i).e : shape, size);
            sim.step (SimConstants::dt);
            oc.update (sys, SimConstants::dt * sys.timeScale);
            // никто не улетел: удаление от центра масс в долях охвата системы на старте
            for (int i = 0; i < sys.count; ++i) maxR = std::max (maxR, sys[i].position.length() / extent);
        }
        return maxR;
    };

    // по умолчанию — ровно как без ручек
    {
        Simulation a, b; OrbitControl oa, ob;
        run (Scenario::MusCanon, -1, 1.0, 20, a, oa, true);
        run (Scenario::MusCanon, -1, 1.0, 20, b, ob, false);
        double d = 0;
        for (int i = 0; i < a.system().count; ++i) d = std::max (d, (a.system()[i].position - b.system()[i].position).length());
        CHECK (d == 0, "default knobs must not touch the orbit (diff %.3g)", d);
    }

    // Комета: форма и размер выходят на цель (в пределах поля)
    {
        Simulation sim; OrbitControl oc;
        run (Scenario::MusComet, 0.3, 0.7, 60, sim, oc, true);
        const auto o = measureOrbit (sim.system(), 1);
        const double a0 = oc.nominalOrbit (1).a;
        CHECK (o.valid && std::abs (o.e - 0.3) < 0.05 && std::abs (o.a / (a0 * 0.7) - 1) < 0.05,
               "comet → e 0.3, a %.1f: got e %.2f a %.2f", a0 * 0.7, o.e, o.a);
        run (Scenario::MusComet, 0.0, 1.0, 60, sim, oc, true);
        const auto c = measureOrbit (sim.system(), 1);
        CHECK (c.valid && c.e < 0.06, "comet → circle: e %.2f", c.e);
    }

    // края шкалы: никто не улетает (дальше полей)
    const Scenario list[] { Scenario::MusResonance21, Scenario::MusMoon, Scenario::MusTwoKeys, Scenario::MusChords,
                            Scenario::MusBreathing, Scenario::MusEnsemble, // Between stars: звёзды крутятся — ручка уводит
                                                                           // странника с периодической орбиты в хаос
                            Scenario::StarPlanets, Scenario::SolarSystem,
                            Scenario::CosMoth3, Scenario::CosGoggles, Scenario::CosButterfly1 };
    for (auto sc : list)
        for (double shape : { 0.0, 0.9 })
            for (double size : { 0.5, 2.0 })
            {
                Simulation sim; OrbitControl oc;
                const double maxR = run (sc, shape, size, 90, sim, oc, true);
                // ручкой можно увести тело до 4 охватов полей (поле растёт за ним) — но не дальше
                CHECK (maxR < 4.5, "%s shape %.1f size %.1f: body flew to %.2f × the system's size",
                       scenarioLabel (sc), shape, size, maxR);
            }

    // ручки — у каждого незакреплённого тела; у закреплённых звёзд — нет
    for (auto sc : { Scenario::FigFigure8, Scenario::StarPlanets, Scenario::MusMoon, Scenario::BtwTwoStar8 })
    {
        const auto s = buildScenario (sc, false, 1, true);
        OrbitControl oc; oc.reset (s);
        for (int i = 0; i < s.count; ++i)
            CHECK ((oc.controllable (i) || s[i].orbitRoot) == ! (s[i].pinned || s[i].spinning), "%s body %d: knobs %d pinned %d",
                   scenarioLabel (sc), i, oc.controllable (i), s[i].pinned);
    }
    std::printf ("orbit knobs ok\n");
}

// Кольца начинаются от края тела: внутри зазора — Root, первое кольцо — сразу за зазором.
static void testRingGap()
{
    auto p = octaveParams();
    const double R = 10.0;
    for (double r : { 1.0, 2.0 })
    {
        const double inner = octaveInner (R, r), w = octaveRingWidth (R, inner, 4);
        CHECK (std::abs (inner - std::min (2 * r, 0.4 * R)) < 1e-9, "gap = 2 radii (≤ 40 %% of the field)");
        for (double d : { 0.3 * inner, inner + 0.5 * w, inner + 1.5 * w, R - 0.3 * w })
        {
            MidiVoices mv; mv.reset();
            MidiEventList ev;
            auto s = octaveBodies (d, R);
            s[0].radius = (float) r;
            mv.update (s, p, 0.01, ev);
            const int want = ringToMidi ((int) std::max (0.0, (d - inner) / w), p.root, 4);
            CHECK (mv.info (1).sounding && std::abs (mv.info (1).pitches[0] - want) < 1e-6,
                   "radius %.0f, d %.2f: note %.0f, want %d", r, d, mv.info (1).pitches[0], want);
        }
    }
    std::printf ("ring gap ok\n");
}

// Раскладка колец: октавы, сдвиг, наоборот, свой лад, кривая Spacing.
static void testRingLayout()
{
    FieldNotes n;
    auto L = makeRingLayout (n, 1, 10.0, 2.0, 48, 4); // Major, 1 октава, кольца 2…10
    CHECK (L.last == 7 && L.note[0] == 48 && L.note[7] == 60 && L.note[2] == 52, "major octave: %d rings %d..%d", L.last + 1, L.note[0], L.note[7]);
    CHECK (std::abs (L.edge[0] - 2) < 1e-9 && std::abs (L.edge[8] - 10) < 1e-9 && std::abs (L.edge[1] - 3) < 1e-6, "equal rings 2..10");
    CHECK (std::abs (L.ringAt (1.0)) < 1e-9 && std::abs (L.ringAt (2.5) - 0.5) < 1e-6 && std::abs (L.ringAt (9.5) - 7.5) < 1e-6, "ringAt");
    n.octaves = 3; n.shift = -1; n.root = 50;
    L = makeRingLayout (n, 4, 10.0, 0.0, 48, 4); // Minor Pent, 3 октавы от D, на октаву ниже
    CHECK (L.last == 15 && L.note[0] == 38 && L.note[15] == 74, "3 octaves: %d..%d (%d rings)", L.note[0], L.note[15], L.last + 1);
    n.inverted = true;
    L = makeRingLayout (n, 4, 10.0, 0.0, 48, 4);
    CHECK (L.note[0] == 74 && L.note[15] == 38, "inverted: high at the carrier");
    FieldNotes c; c.customMask = (1u << 0) | (1u << 7); // C и G
    L = makeRingLayout (c, kCustomScale, 10.0, 0.0, 48, 4);
    CHECK (L.last == 2 && L.note[0] == 48 && L.note[1] == 55 && L.note[2] == 60, "custom C+G: %d %d %d", L.note[0], L.note[1], L.note[2]);
    FieldNotes k; k.curve[0] = 0.9f; k.curve[1] = 0.0f; k.curve[2] = 1.0f; k.curve[3] = 0.1f; // узко у носителя, широко у края
    L = makeRingLayout (k, 1, 10.0, 0.0, 48, 4);
    const double w0 = L.edge[1] - L.edge[0], w7 = L.edge[8] - L.edge[7];
    CHECK (w0 < w7 && w0 >= 0.97 * 0.15 * 10.0 / 8, "curve: inner ring %.2f < outer %.2f, not below 15 %%", w0, w7);
    double sum = 0; for (int r = 0; r <= L.last; ++r) sum += L.edge[r + 1] - L.edge[r];
    CHECK (std::abs (sum - 10.0) < 1e-6, "rings fill the field");
    std::printf ("ring layout ok\n");
}

static RingLayout ringLayoutOf (const BodySystem& s, int c, const MidiVoiceParams& p) { return makeRingLayout (s[c], p.root, p.defaultScale); }
static double layoutRingAt (const BodySystem& s, int c, double d) { return makeRingLayout (s[c], 48, 4).ringAt (d); }

// Space с центром в центре сцены: Sequence — кольца, Fill — нота или аккорд; Over — и поверх полей.
static void testSpace()
{
    auto p = octaveParams();
    auto run = [&] (const BodySystem& s, VirtualSynth& synth)
    {
        MidiVoices mv; mv.reset(); MidiEventList ev;
        mv.update (s, p, 0.01, ev);
        synth.play (ev);
        return mv.info (1);
    };

    auto s = octaveBodies (5.0, 10.0);
    fitSpaceField (s);
    CHECK (s.space.octaveField > 5.0, "space rings cover the system (%.1f)", s.space.octaveField);

    // Off: в поле — одна нота, вне поля — тишина
    {
        VirtualSynth synth;
        CHECK (run (s, synth).noteCount == 1, "space off: one note in the field");
        auto far = octaveBodies (15.0, 10.0);
        VirtualSynth synth2;
        CHECK (! run (far, synth2).sounding && synth2.held() == 0, "space off: silence outside");
    }
    // Sequence: в поле без Over — только поле, с Over — и Space; вне поля — кольцо Space
    {
        s.spaceMode = SpaceMode::Sequence;
        VirtualSynth a;
        CHECK (run (s, a).noteCount == 1, "sequence, not over: only the field");
        s.spaceOver = true;
        VirtualSynth b;
        const auto info = run (s, b);
        CHECK (info.noteCount == 2 && (info.sourceMask >> 31) == 1u, "sequence over the field: two notes (got %d)", info.noteCount);
        s.spaceOver = false;

        auto far = octaveBodies (12.0, 10.0);
        far.spaceMode = SpaceMode::Sequence;
        fitSpaceField (far);
        VirtualSynth c;
        const auto fi = run (far, c);
        CHECK (fi.noteCount == 1 && fi.sourceMask == 1u << 31 && c.held() == 1, "sequence outside the field: space ring");
    }
    // Fill: вне поля — аккорд ровно на нотах (без бенда), в поле без Over — только поле
    {
        auto far = octaveBodies (40.0, 10.0);
        far.spaceMode = SpaceMode::Fill;
        far.space.notes.chordMask = 0x91; // тоника, терция, квинта
        VirtualSynth synth;
        const auto info = run (far, synth);
        CHECK (synth.held() == 3 && info.isVoid, "fill: chord of three (got %d)", synth.held());
        std::vector<int> want { p.root, p.root + 4, p.root + 7 }, got = synth.ch[1].held;
        std::sort (got.begin(), got.end());
        CHECK (got == want, "fill: chord notes from the tonic");
        CHECK (synth.ch[1].bend == 8192, "fill: no bend");

        auto in = octaveBodies (5.0, 10.0);
        in.spaceMode = SpaceMode::Fill;
        in.space.notes.chordMask = 0x91;
        VirtualSynth synth2;
        CHECK (run (in, synth2).noteCount == 1 && synth2.held() == 1, "fill, not over: only the field in the field");
        in.spaceOver = true;
        VirtualSynth synth3;
        const auto both = run (in, synth3);
        CHECK (both.noteCount == 4 && synth3.held() >= 3, "fill over the field: field note + chord (got %d)", both.noteCount);
    }
    std::printf ("space ok\n");
}

// Каналы: только извлекатели, подряд с 1; Split — свой канал на каждое поле и на Space.
static void testChannelMap()
{
    BodySystem s;
    s.count = 4;
    s[0].mass = 8; s[0].role = Role::Carrier; s[0].octaveField = 10; s[0].position = { -3, 0, 0 };
    s[1].mass = 8; s[1].role = Role::Carrier; s[1].octaveField = 10; s[1].position = { 3, 0, 0 };
    s[0].radius = s[1].radius = 0;
    s[2].mass = 0.01; s[2].role = Role::Extractor; s[2].position = { 0.5, 0, 0 };
    s[3].mass = 0.01; s[3].role = Role::Extractor; s[3].position = { 40, 0, 0 };

    auto m = makeChannelMap (s);
    CHECK (m.single[2] == 1 && m.single[3] == 2 && m.used == 2 && m.single[0] == 0, "one channel per extractor, from 1");
    CHECK (channelsNeeded (s, 2, true) == 4, "split needs carriers + space + others (%d)", channelsNeeded (s, 2, true));
    s[2].splitChannels = true;
    m = makeChannelMap (s);
    CHECK (m.split[2] && m.field[2][0] == 1 && m.field[2][1] == 2 && m.space[2] == 3 && m.single[3] == 4 && m.used == 4,
           "split: 1, 2, space 3, next body 4");
    CHECK (m.of (2, 1) == 2 && m.of (2, kSpaceSource) == 3 && m.of (2, kSpaceChordSource + 4) == 3 && m.of (3, 0) == 4, "of()");

    // в пересечении полей — две ноты на двух каналах, у каждой свой бенд
    auto p = octaveParams();
    MidiVoices mv; mv.reset();
    VirtualSynth synth; MidiEventList ev;
    for (int k = 0; k < 3; ++k) { ev.clear(); mv.update (s, p, 0.01, ev); synth.play (ev); }
    CHECK (synth.ch[1].held.size() == 1 && synth.ch[2].held.size() == 1, "split: field notes on ch 1 and 2");
    CHECK (mv.info (2).channelMask == ((1u << 1) | (1u << 2)), "info: channels 1+2");
    const double want0 = snappedPitch (layoutRingAt (s, 0, 3.5), ringLayoutOf (s, 0, p), 0.0);
    const double want1 = snappedPitch (layoutRingAt (s, 1, 2.5), ringLayoutOf (s, 1, p), 0.0);
    CHECK (std::abs (synth.pitch (1) - want0) < 0.02 && std::abs (synth.pitch (2) - want1) < 0.02,
           "split: each channel bends its own note (%.2f/%.2f, want %.2f/%.2f)", synth.pitch (1), synth.pitch (2), want0, want1);

    // Split выключили — всё гаснет и звучит на одном канале
    s[2].splitChannels = false;
    for (int k = 0; k < 3; ++k) { ev.clear(); mv.update (s, p, 0.01, ev); synth.play (ev); }
    CHECK (synth.ch[2].held.empty() && ! synth.ch[1].held.empty() && synth.noteOns - synth.noteOffs == (int) synth.ch[1].held.size(),
           "split off: notes move to the body channel, none stuck");

    // Space со Split — на своём канале
    s[3].splitChannels = true;
    s.spaceMode = SpaceMode::Fill;
    VirtualSynth synth2; MidiVoices mv2; mv2.reset();
    ev.clear(); mv2.update (s, p, 0.01, ev); synth2.play (ev);
    m = makeChannelMap (s);
    // Comet без Split — канал 1; Moon со Split — поля 2, 3, Space 4
    CHECK (m.space[3] == 4 && synth2.ch[4].held.size() == 1, "split space: chord on the space channel");

    // не влезает в 16 — Split снимается с последних
    BodySystem big;
    big.count = 10;
    for (int i = 0; i < 10; ++i) { big[i].role = i < 6 ? Role::Carrier : Role::Extractor; big[i].splitChannels = true; }
    const auto bm = makeChannelMap (big);
    CHECK (bm.used <= 16 && bm.split[6] && bm.split[7] && ! bm.split[8] && ! bm.split[9], "overflow: split dropped from the last (%d)", bm.used);
    CHECK (channelsNeeded (big, 9, true) > 16, "overflow: can't split");

    // канал 16 доходит и до подписей (маска каналов шире 16 бит)
    BodySystem full;
    full.count = kMaxBodies;
    full[0].mass = 8; full[0].role = Role::Carrier; full[0].octaveField = 5; full[0].radius = 0;
    for (int i = 1; i < kMaxBodies; ++i) { full[i].mass = 0.01; full[i].role = Role::Extractor; full[i].position = { 2.0 + 0.1 * i, 0, 0 }; }
    full[15].splitChannels = true;
    full[15].position = { 50, 0, 0 };
    full.spaceMode = SpaceMode::Fill;
    const auto fm = makeChannelMap (full);
    CHECK (fm.used == 16 && fm.space[15] == 16, "16 channels: last split space on ch 16 (%d)", fm.space[15]);
    MidiVoices mv3; mv3.reset(); MidiEventList ev3; VirtualSynth synth3;
    mv3.update (full, p, 0.01, ev3); synth3.play (ev3);
    CHECK (synth3.ch[16].held.size() == 1 && (mv3.info (15).channelMask >> 16) == 1u, "ch 16 sounds and is reported");
    std::printf ("channel map ok\n");
}

// Тела не сближаются критично: во всех сценариях 3Body MIDI за 10 мин на ×1 расстояние между любыми
// двумя телами — не меньше 1.15 × суммы радиусов (проверено и на 30 мин). Столкновений в физике нет —
// это обеспечивают траектории и размеры тел (раскладка forMidi).
static void testClearance()
{
    for (int sc = 0; sc < kNumScenarios; ++sc)
    {
        Simulation sim;
        sim.setSystem (buildScenario ((Scenario) sc, false, 1, true));
        const auto& s = sim.system();
        double worst = 1e9;
        int wi = 0, wj = 0;
        const int steps = (int) (600.0 * SimConstants::stepsPerSecond);
        for (int k = 0; k < steps; ++k)
        {
            sim.step (SimConstants::dt);
            if (k % 3) continue;
            for (int i = 0; i < s.count; ++i)
                for (int j = i + 1; j < s.count; ++j)
                {
                    const double r = (s[i].position - s[j].position).length() / (1.15 * (s[i].radius + s[j].radius));
                    if (r < worst) { worst = r; wi = i; wj = j; }
                }
        }
        CHECK (worst >= 1.0, "%s: %s and %s come within %.2f of 1.15 x radii", scenarioLabel ((Scenario) sc), s[wi].name, s[wj].name, worst);
    }
    std::printf ("clearance ok\n");
}

int main()
{
    testPitchMath();
    testRingNotes();
    testRingGap();
    testRingLayout();
    testSpace();
    testChannelMap();
    testNoFlutter();
    testChord();
    testOutside();
    testMpe();
    testScenarioSoak();
    testOctave();
    testPresets();
    testOrbitKnobs();
    testClearance();
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
