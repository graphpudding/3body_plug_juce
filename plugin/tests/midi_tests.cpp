// Тесты MIDI-голосов 3Body MIDI (ядро без JUCE).
// Поток событий проигрывается «виртуальным синтом» по каналам: держит ноты,
// бенд и RPN, — и по нему проверяется, что слышал бы синт.

#include "../src/core/MidiVoices.h"
#include "../src/core/Simulation.h"
#include "../src/core/Scenarios.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace tb;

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
    int noteOns = 0, noteOffs = 0, badBends = 0, polyOnChannel = 0;
    int mpeMembers = -1;

    void play (const MidiEventList& l)
    {
        for (int i = 0; i < l.count; ++i)
        {
            const auto& e = l.events[i];
            CHECK (e.channel >= 1 && e.channel <= 16, "channel %d out of range", e.channel);
            auto& c = ch[e.channel];
            switch (e.type)
            {
                case MidiEvent::NoteOn:
                    ++noteOns;
                    if (! c.held.empty()) ++polyOnChannel;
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

// Тело медленно уходит от носителя: высота синта = расчётная, без перезапусков при ±24.
static void testGlideOut (int range, bool restrike, int& noteOnsOut, double& worstErr)
{
    MidiVoices mv;
    mv.reset();
    MidiVoiceParams p;
    p.bendRange = range;
    p.restrike = restrike;
    p.snap = 0.5;
    p.glideSeconds = 0.0;
    VirtualSynth synth;
    MidiEventList ev;
    worstErr = 0;

    const double dt = 32.0 / 48000.0;
    for (int t = 0; t < 4000; ++t)
    {
        auto sys = twoBodies (1.0 + t * 0.002); // 1 → 9: восемь колец
        ev.clear();
        mv.update (sys, p, dt, ev);
        synth.play (ev);
        CHECK (synth.polyOnChannel == 0, "two notes on one channel");
        const double want = mv.info (1).pitch;
        const double heard = synth.pitch (2);
        CHECK (synth.ch[2].range == range, "RPN range %d not sent (got %d)", range, synth.ch[2].range);
        // без Restrike струна упирается в край диапазона
        const double reach = std::clamp (want, (double) synth.ch[2].held.front() - range, (double) synth.ch[2].held.front() + range);
        worstErr = std::max (worstErr, std::abs (heard - reach));
    }
    CHECK (synth.badBends == 0, "bend out of 14-bit");
    CHECK (mv.info (1).channel == 2, "channels mode: body 1 → ch 2");
    noteOnsOut = synth.noteOns;
}

static void testChannels()
{
    int ons = 0; double err = 0;
    testGlideOut (24, true, ons, err);
    std::printf ("glide out ±24: note-ons %d, worst pitch error %.4f st\n", ons, err);
    CHECK (ons == 1, "±24: one held note expected, got %d", ons);
    CHECK (err < 0.05, "±24: heard pitch off by %.4f", err); // бенд шлётся раз в 2 мс — отставание < 5 центов

    testGlideOut (2, true, ons, err);
    std::printf ("glide out ±2 restrike:  note-ons %d, worst pitch error %.4f st\n", ons, err);
    CHECK (ons > 3, "±2: notes should restart when the pitch leaves the bend range");
    CHECK (err < 0.05, "±2: heard pitch off by %.4f", err);

    testGlideOut (2, false, ons, err);
    std::printf ("glide out ±2 one strike: note-ons %d, worst error vs clamped %.4f st\n", ons, err);
    CHECK (ons == 1, "no restrike: one strike only (%d)", ons);
    CHECK (err < 0.05, "no restrike: bend clamps at the range edge (%.4f)", err);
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
            CHECK (synth.held() == 1 && std::abs (synth.pitch (2) - p.voidNote) < 0.01 && mv.info (1).isVoid,
                   "void note outside the field (%.2f)", synth.pitch (2));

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
        CHECK (std::abs (synth.pitch (2) - 55) < 0.01, "per-body space note (%.2f)", synth.pitch (2));
        sys[1].voidNote = -1;
        ev.clear();
        for (int k = 0; k < 10; ++k) mv.update (sys, p, 0.01, ev);
        synth.play (ev);
        CHECK (std::abs (synth.pitch (2) - p.voidNote) < 0.01, "default space note (%.2f)", synth.pitch (2));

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

// Два носителя с разными ладами: переезд между ними — без новой ноты и без скачка.
static void testCarrierSwitch()
{
    MidiVoices mv;
    mv.reset();
    MidiVoiceParams p;
    p.bendRange = 48;
    p.glideSeconds = 0.08;
    VirtualSynth synth;
    MidiEventList ev;

    double prev = -1, worstJump = 0;
    int switches = 0, lastCarrier = -1;
    const double dt = 32.0 / 48000.0;
    for (int t = 0; t < 6000; ++t)
    {
        BodySystem s;
        s.count = 3;
        s[0].mass = 8; s[0].role = Role::Carrier; s[0].scale = 1;           // Major
        s[1].mass = 8; s[1].role = Role::Carrier; s[1].scale = 4;           // Minor Pentatonic
        s[1].position = { 12, 0, 0 };
        s[2].mass = 0.01; s[2].role = Role::Extractor;
        s[2].position = { 2.0 + t * (8.0 / 6000.0), 0, 0.5 };               // от первого ко второму
        ev.clear();
        mv.update (s, p, dt, ev);
        synth.play (ev);
        const double heard = synth.pitch (3);
        if (prev >= 0) worstJump = std::max (worstJump, std::abs (heard - prev));
        prev = heard;
        if (mv.info (2).carrier != lastCarrier) { ++switches; lastCarrier = mv.info (2).carrier; }
    }
    std::printf ("carrier switch: note-ons %d, carrier changes %d, worst step %.3f st/tick\n",
                 synth.noteOns, switches, worstJump);
    CHECK (switches == 2, "expected one switch between carriers (got %d changes)", switches);
    CHECK (synth.noteOns == 1, "carrier switch must not restart the note (%d note-ons)", synth.noteOns);
    CHECK (worstJump < 0.25, "pitch jumped %.3f st", worstJump);
}

// MPE: конфиг-сообщение, ноты на каналах 2…16, тело в двух полях — две ноты.
static void testMpe()
{
    MidiVoices mv;
    mv.reset();
    MidiVoiceParams p;
    p.mode = MidiOutMode::Mpe;
    p.bendRange = 48;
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
    CHECK (synth.ch[2].range == 48 || synth.ch[3].range == 48, "member bend range");
    CHECK (mv.info (2).noteCount == 2, "label: body in two fields shows %d notes", mv.info (2).noteCount);

    // смена режима гасит всё
    p.mode = MidiOutMode::Channels;
    ev.clear();
    mv.update (s, p, 0.01, ev);
    synth.play (ev);
    CHECK (synth.held() == 1 && ! synth.ch[3].held.empty(), "channels mode after MPE: one note on ch 3");
    std::printf ("mpe ok\n");
}

// Настоящий сценарий: много тел, долго — ноты сбалансированы, бенды валидны.
static void testScenarioSoak()
{
    for (int sc = 0; sc < kNumScenarios; ++sc)
        for (int mode = 0; mode < 2; ++mode)
        {
            Simulation sim;
            sim.setSystem (buildScenario ((Scenario) sc, false, 1));
            MidiVoices mv;
            mv.reset();
            MidiVoiceParams p;
            p.mode = (MidiOutMode) mode;
            p.bendRange = 12;
            VirtualSynth synth;
            MidiEventList ev;
            int overflow = 0;
            for (int t = 0; t < 20000; ++t)
            {
                sim.step (SimConstants::dt);
                ev.clear();
                mv.update (sim.system(), p, 1.0 / 360.0, ev);
                if (ev.count >= MidiEventList::kMax) ++overflow;
                synth.play (ev);
            }
            CHECK (synth.polyOnChannel == 0, "scenario %d mode %d: two notes on a channel", sc, mode);
            CHECK (synth.badBends == 0 && overflow == 0, "scenario %d: bad bends / overflow", sc);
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
        sim.setSystem (buildScenario ((Scenario) sc, false, 1));
        fitOctaveFields (sim.system());
        MidiVoices mv;
        mv.reset();
        MidiVoiceParams p;
        p.octave = true;
        p.snap = 0;
        p.bendRange = 48;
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
        CHECK (lo >= p.root - 0.05 && hi <= p.root + 12.05, "scenario %d: pitch out of the octave", sc);
    }
    std::printf ("octave ok\n");
}

int main()
{
    testPitchMath();
    testChannels();
    testOutside();
    testCarrierSwitch();
    testMpe();
    testScenarioSoak();
    testOctave();
    std::printf (failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
