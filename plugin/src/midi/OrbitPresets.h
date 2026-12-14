#pragma once

// 3Body MIDI: библиотека инструментов движка Orbit (OrbitSynth.h). У каждого — состояние А, состояние Б и то,
// к чему по умолчанию привязан переход (Morph) и другие ручки. Порядок в списке — порядок в меню; семейства идут
// подряд. Менять номера уже существующих инструментов нельзя: они сохраняются в проекте. Новые — в конец семейства
// нельзя, только в конец списка (см. order()).
//
// Привязки: биты источников — 1 скорость, 2 близость к носителю, 4 повороты, 8 слева-справа, 16 фаза орбиты.

#include "OrbitSynth.h"

#include <vector>

namespace orbit
{
namespace detail
{
// рисунок шагов строкой из 16 знаков: 'x' — шаг звучит
inline std::uint16_t pat (const char* s)
{
    std::uint16_t m = 0;
    for (int i = 0; i < kSteps && s[i] != 0; ++i) if (s[i] != '.' && s[i] != ' ') m = (std::uint16_t) (m | (1u << i));
    return m;
}

inline std::vector<Preset> makePresets()
{
    constexpr std::uint8_t SPEED = 1, NEAR_ = 2, TURNS = 4, SIDE = 8, PHASE = 16;
    std::vector<Preset> v;
    auto add = [&v] (const char* name, int family, Patch a, Patch b) -> Preset&
    {
        Preset p; p.name = name; p.family = family; p.a = a; p.b = b;
        p.mono = family == Bass;
        v.push_back (p);
        return v.back();
    };
    auto seq = [] (Preset& p, std::initializer_list<int> s) { int i = 0; for (int x : s) if (i < kSteps) p.seq[(size_t) i++] = (std::int8_t) x; };

    // ── основы семейств ──
    Patch pad;   pad.osc = 0.55f; pad.wave = 0; pad.detune = 0.13f; pad.osc2 = 0.35f; pad.osc2Semi = 12; pad.cutoff = 0.52f; pad.reso = 0.08f;
                 pad.fEnv = 0.1f; pad.atk = 0.9f; pad.dec = 1.6f; pad.sus = 0.85f; pad.rel = 2.4f; pad.fDec = 1.5f; pad.lfoRate = 0.13f; pad.lfoCut = 0.25f;
                 pad.chorus = 0.5f; pad.reverb = 0.55f; pad.revSize = 0.85f; pad.width = 0.8f; pad.level = 0.42f; pad.keyTrack = 0.3f;
    Patch bass;  bass.osc = 0.6f; bass.sub = 0.6f; bass.wave = 0; bass.detune = 0.05f; bass.cutoff = 0.36f; bass.reso = 0.2f; bass.fEnv = 0.35f;
                 bass.atk = 0.004f; bass.dec = 0.35f; bass.sus = 0.8f; bass.rel = 0.18f; bass.fDec = 0.3f; bass.oct = -1; bass.reverb = 0.06f;
                 bass.width = 0.25f; bass.level = 0.62f; bass.keyTrack = 0.5f;
    Patch perc;  perc.drum = 1.0f; perc.cutoff = 1.0f; perc.atk = 0.001f; perc.dec = 0.2f; perc.sus = 1.0f; perc.rel = 0.08f; perc.gate = 1.0f;
                 perc.retrig = 1; perc.gateLen = 0.9f; perc.rate = 6; perc.reverb = 0.12f; perc.width = 0.4f; perc.level = 0.7f; perc.keyTrack = 0;
    Patch key;   key.pluck = 0.9f; key.cutoff = 0.8f; key.atk = 0.002f; key.dec = 1.2f; key.sus = 0.7f; key.rel = 0.9f; key.bDecay = 1.6f; key.damp = 0.35f;
                 key.delay = 0.25f; key.delayTime = 0.36f; key.reverb = 0.35f; key.revSize = 0.7f; key.width = 0.7f; key.level = 0.6f; key.keyTrack = 0.6f;

    // ════ ПЭДЫ ════
    {   // 1. тёплый пильный пэд → раскрывается и получает хор гранул
        Patch a = pad, b = pad;
        b.cutoff = 0.82f; b.grain = 0.45f; b.osc = 0.4f; b.gSize = 0.22f; b.gDens = 16; b.lfoCut = 0.1f; b.reverb = 0.7f;
        auto& p = add ("Aurora Pad", Pad, a, b); p.tableA = p.tableB = 0; p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 2. хор гранул → стеклянная россыпь
        Patch a = pad, b = pad;
        a.osc = 0.0f; a.grain = 0.9f; a.gSize = 0.3f; a.gDens = 12; a.gPos = 0.25f; a.gJit = 0.3f; a.cutoff = 0.7f; a.atk = 1.2f;
        b = a; b.gSize = 0.07f; b.gDens = 34; b.gSpread = 0.2f; b.gJit = 0.9f; b.cutoff = 0.92f; b.delay = 0.3f; b.oct = 1;
        auto& p = add ("Glass Choir", Pad, a, b); p.tableA = 0; p.tableB = 1; p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 3. мягкая синусная волна → полосовой фильтр ходит, громкость дышит
        Patch a = pad, b = pad;
        a.wave = 2.6f; a.osc2 = 0.2f; a.sub = 0.35f; a.detune = 0.07f; a.cutoff = 0.6f; a.lfoCut = 0.1f;
        b = a; b.fType = 1; b.reso = 0.45f; b.cutoff = 0.62f; b.lfoCut = 0.9f; b.lfoRate = 0.32f; b.lfoAmp = 0.45f; b.wave = 0.6f;
        auto& p = add ("Slow Tide", Pad, a, b); p.morph = 0.5f; p.links[kMorph] = PHASE;
    }
    {   // 4. струнные гранулы с пилой → те же струнные пульсируют ритмом
        Patch a = pad, b = pad;
        a.grain = 0.7f; a.osc = 0.3f; a.gSize = 0.25f; a.gDens = 14; a.cutoff = 0.6f; a.atk = 0.6f;
        b = a; b.gate = 0.85f; b.rate = 4; b.gateLen = 0.6f; b.cutoff = 0.78f; b.delay = 0.3f; b.delayTime = 0.375f;
        auto& p = add ("Nebula Strings", Pad, a, b); p.tableA = p.tableB = 2; p.patA = p.patB = pat ("x.x.x.xxx.x.x.x."); p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 5. синус с тихим колоколом → колокольное мерцание
        Patch a = pad, b = pad;
        a.wave = 3; a.osc = 0.4f; a.osc2 = 0.25f; a.bell = 0.35f; a.inharm = 0.1f; a.bDecay = 3.0f; a.cutoff = 0.75f; a.atk = 0.5f; a.detune = 0.05f;
        b = a; b.bell = 0.8f; b.inharm = 0.85f; b.osc = 0.2f; b.gate = 0.5f; b.retrig = 1; b.rate = 2.5f; b.delay = 0.35f; b.cutoff = 0.9f;
        auto& p = add ("Halo", Pad, a, b); p.patA = p.patB = pat ("x..x..x...x..x.."); p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 6. «дыхание» и воздух → плотное облако мелких зёрен
        Patch a = pad, b = pad;
        a.osc = 0; a.grain = 0.8f; a.noise = 0.1f; a.gSize = 0.28f; a.gDens = 10; a.cutoff = 0.55f; a.atk = 1.5f; a.rel = 3.0f;
        b = a; b.gSize = 0.035f; b.gDens = 55; b.gJit = 1.0f; b.gSpread = 0.35f; b.fType = 1.6f; b.cutoff = 0.5f; b.reso = 0.2f; b.noise = 0.2f;
        auto& p = add ("Dust Cloud", Pad, a, b); p.tableA = p.tableB = 3; p.morph = 0.5f; p.links[kMorph] = TURNS;
    }
    {   // 7. узкий прямоугольник → широкая яркая суперпила
        Patch a = pad, b = pad;
        a.wave = 1; a.pw = 0.32f; a.detune = 0.08f; a.osc2 = 0.15f; a.cutoff = 0.42f; a.lfoCut = 0.2f;
        b = a; b.wave = 0; b.detune = 0.28f; b.osc2 = 0.5f; b.cutoff = 0.85f; b.chorus = 0.8f; b.width = 1.0f;
        auto& p = add ("Warm Drift", Pad, a, b); p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 8. низкий гул с хором → гул рычит
        Patch a = pad, b = pad;
        a.osc = 0.2f; a.sub = 0.75f; a.grain = 0.35f; a.oct = -1; a.cutoff = 0.4f; a.atk = 1.4f; a.rel = 3.2f; a.fm = 0.05f; a.fmRatio = 1;
        b = a; b.fm = 0.6f; b.fmRatio = 3; b.cutoff = 0.68f; b.drive = 0.35f; b.grain = 0.5f;
        auto& p = add ("Deep Field", Pad, a, b); p.tableA = p.tableB = 0; p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 9. шум через полосовой фильтр → резонанс уходит вверх
        Patch a = pad, b = pad;
        a.osc = 0.25f; a.noise = 0.55f; a.fType = 1; a.reso = 0.5f; a.cutoff = 0.45f; a.lfoCut = 0.5f; a.lfoRate = 0.2f; a.keyTrack = 1.0f; a.atk = 1.0f;
        b = a; b.cutoff = 0.8f; b.reso = 0.75f; b.noise = 0.7f; b.lfoRate = 0.6f; b.delay = 0.3f;
        auto& p = add ("Solar Wind", Pad, a, b); p.morph = 0.5f; p.links[kMorph] = SPEED; p.links[kWidth] = SIDE;
    }
    {   // 10. струна и стекло в длинном эхе → колокольчики идут по ступеням
        Patch a = pad, b = pad;
        a.osc = 0; a.pluck = 0.6f; a.grain = 0.5f; a.gSize = 0.16f; a.gDens = 10; a.bDecay = 2.5f; a.damp = 0.3f; a.atk = 0.02f; a.cutoff = 0.85f; a.reverb = 0.7f; a.oct = 1;
        b = a; b.bell = 0.6f; b.inharm = 0.5f; b.gate = 0.7f; b.retrig = 1; b.seqAmt = 1; b.rate = 5; b.delay = 0.4f; b.delayTime = 0.3f; b.pluck = 0.4f;
        auto& p = add ("Crystal Bloom", Pad, a, b); p.tableA = p.tableB = 1; p.patA = pat ("x...x...x...x..."); p.patB = pat ("x.x.x.x.x.x.x.x.");
        seq (p, { 0, 0, 7, 0, 12, 0, 7, 0, 3, 0, 7, 0, 12, 0, 15, 0 }); p.morph = 0.5f; p.links[kMorph] = PHASE;
    }

    // ════ БАСЫ ════
    {   // 11. чистый суб → рычащий суб
        Patch a = bass, b = bass;
        a.osc = 0; a.sub = 1.0f; a.oct = 0; a.fm = 0.04f; a.fmRatio = 2; a.cutoff = 0.5f; a.fEnv = 0.1f;
        b = a; b.fm = 0.8f; b.fmRatio = 3; b.cutoff = 0.75f; b.drive = 0.4f;
        auto& p = add ("Sub Orbit", Bass, a, b); p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 12. ровный прямоугольный бас → дробится шестнадцатыми
        Patch a = bass, b = bass;
        a.wave = 1; a.pw = 0.4f; a.cutoff = 0.34f;
        b = a; b.gate = 1.0f; b.retrig = 1; b.rate = 8; b.gateLen = 0.45f; b.cutoff = 0.55f; b.fEnv = 0.6f; b.fDec = 0.09f; b.reso = 0.35f;
        auto& p = add ("Pulse Core", Bass, a, b); p.patA = pat ("x...x...x...x..."); p.patB = pat ("x.xxx.x.x.xxx.xx"); p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 13. струнные гранулы внизу → мелкое грязное зерно
        Patch a = bass, b = bass;
        a.osc = 0.15f; a.grain = 0.9f; a.sub = 0.5f; a.gSize = 0.2f; a.gDens = 14; a.cutoff = 0.42f; a.atk = 0.03f; a.rel = 0.4f;
        b = a; b.gSize = 0.028f; b.gDens = 48; b.gJit = 0.8f; b.drive = 0.55f; b.cutoff = 0.6f; b.reso = 0.3f;
        auto& p = add ("Grain Bass", Bass, a, b); p.tableA = p.tableB = 2; p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 14. кислотная линия → резче, выше, больше шагов
        Patch a = bass, b = bass;
        a.sub = 0.2f; a.cutoff = 0.3f; a.reso = 0.6f; a.fEnv = 0.6f; a.fDec = 0.14f; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1; a.rate = 7; a.gateLen = 0.5f; a.drive = 0.25f;
        b = a; b.cutoff = 0.5f; b.reso = 0.82f; b.fEnv = 0.85f; b.drive = 0.5f; b.delay = 0.2f; b.delayTime = 0.214f;
        auto& p = add ("Acid Line", Bass, a, b); p.patA = pat ("x..x..x.x..x.x.."); p.patB = pat ("x.xx.xx.x.xx.xxx");
        seq (p, { 0, 0, 12, 0, 0, 3, 0, 12, 0, 7, 0, 0, 10, 0, 12, 3 }); p.morph = 0.4f; p.links[kMorph] = NEAR_; p.links[kCutoff] = SPEED; p.glide = true;
    }
    {   // 15. медленное качание фильтра → быстрое
        Patch a = bass, b = bass;
        a.cutoff = 0.3f; a.reso = 0.4f; a.lfoCut = 0.9f; a.lfoRate = 1.2f; a.fEnv = 0.05f; a.detune = 0.09f;
        b = a; b.lfoRate = 7.0f; b.cutoff = 0.4f; b.drive = 0.35f;
        auto& p = add ("Tidal Wobble", Bass, a, b); p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 16. басовая струна → та же струна ударами, с перегрузом
        Patch a = bass, b = bass;
        a.osc = 0; a.sub = 0.3f; a.pluck = 1.0f; a.bDecay = 2.2f; a.damp = 0.5f; a.cutoff = 0.6f; a.fEnv = 0.2f; a.rel = 0.5f;
        b = a; b.gate = 0.9f; b.retrig = 1; b.rate = 6; b.drive = 0.6f; b.damp = 0.25f; b.cutoff = 0.75f;
        auto& p = add ("Iron String", Bass, a, b); p.patA = pat ("x.......x......."); p.patB = pat ("x..x..x.x..x.x.."); p.morph = 0.5f; p.links[kMorph] = TURNS;
    }
    {   // 17. тёмный fm-бас → к нему добавляется удар бочки
        Patch a = bass, b = bass;
        a.osc = 0.2f; a.sub = 0.9f; a.fm = 0.35f; a.fmRatio = 1.5f; a.noise = 0.04f; a.cutoff = 0.38f;
        b = a; b.drum = 0.9f; b.dSweep = 4; b.dDecay = 0.22f; b.dNoise = 0.1f; b.gate = 0.8f; b.retrig = 1; b.rate = 4; b.gateLen = 0.7f; b.sub = 0.6f;
        auto& p = add ("Dark Matter", Bass, a, b); p.patA = pat ("x...x...x...x..."); p.patB = pat ("x..xx...x.x.x..x"); p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 18. густые расстроенные пилы → открываются и расходятся в стороны
        Patch a = bass, b = bass;
        a.detune = 0.32f; a.sub = 0.4f; a.cutoff = 0.26f; a.fEnv = 0.05f; a.rel = 0.3f;
        b = a; b.cutoff = 0.6f; b.chorus = 0.7f; b.width = 0.9f; b.osc2 = 0.3f; b.osc2Semi = 12;
        auto& p = add ("Reese Drift", Bass, a, b); p.morph = 0.5f; p.links[kMorph] = SPEED; p.links[kWidth] = SIDE;
    }
    {   // 19. «дыхание» с прямоугольником → рычит через полосовой фильтр
        Patch a = bass, b = bass;
        a.wave = 1; a.osc = 0.3f; a.grain = 0.8f; a.sub = 0.5f; a.gSize = 0.12f; a.gDens = 20; a.cutoff = 0.4f;
        b = a; b.fType = 1; b.reso = 0.55f; b.cutoff = 0.5f; b.lfoCut = 0.7f; b.lfoRate = 3.0f; b.drive = 0.65f; b.gDens = 40; b.gSize = 0.05f;
        auto& p = add ("Granular Growl", Bass, a, b); p.tableA = p.tableB = 3; p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 20. бас по ступеням, октавами → рисунок гуще
        Patch a = bass, b = bass;
        a.wave = 1; a.pw = 0.5f; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1; a.rate = 6; a.gateLen = 0.55f; a.cutoff = 0.4f; a.fEnv = 0.45f; a.fDec = 0.12f;
        b = a; b.cutoff = 0.55f; b.rate = 8; b.gateLen = 0.4f;
        auto& p = add ("Step Bass", Bass, a, b); p.patA = pat ("x...x.x.x...x.x."); p.patB = pat ("x.xxx.x.x.xxx.x.");
        seq (p, { 0, 0, 12, 0, 0, 0, 12, 0, 0, 0, 7, 0, 0, 0, 12, 10 }); p.morph = 0.3f; p.links[kMorph] = NEAR_; p.sync = true;
    }

    // ════ РИТМ ════
    {   // 21. бочка на каждую долю → вдвое чаще, с призвуком
        Patch a = perc, b = perc;
        a.dTune = -24; a.dSweep = 5; a.dDecay = 0.26f; a.dNoise = 0.06f; a.rate = 4; a.drive = 0.2f;
        b = a; b.dNoise = 0.22f; b.dDecay = 0.16f; b.rate = 8; b.drive = 0.4f;
        auto& p = add ("Orbit Kick", Rhythm, a, b); p.patA = pat ("x...x...x...x..."); p.patB = pat ("x..xx.x.x..xx.xx"); p.morph = 0.3f; p.links[kMorph] = NEAR_; p.sync = true;
    }
    {   // 22. хэты восьмыми → шестнадцатыми
        Patch a = perc, b = perc;
        a.dNoise = 1.0f; a.dTone = 0.95f; a.dDecay = 0.05f; a.dSweep = 0; a.level = 0.45f; a.rate = 8; a.width = 0.7f; a.fType = 2; a.cutoff = 0.75f;
        b = a; b.dDecay = 0.09f; b.delay = 0.2f; b.delayTime = 0.19f;
        auto& p = add ("Dust Hats", Rhythm, a, b); p.patA = pat ("..x...x...x...x."); p.patB = pat ("x.xxx.xxx.xxx.xx"); p.morph = 0.4f; p.links[kMorph] = SPEED;
    }
    {   // 23. томы по ступеням → выше и короче
        Patch a = perc, b = perc;
        a.dTune = -12; a.dSweep = 1.2f; a.dDecay = 0.3f; a.dNoise = 0.08f; a.seqAmt = 1; a.rate = 5; a.reverb = 0.3f;
        b = a; b.dTune = 0; b.dDecay = 0.14f; b.rate = 7; b.delay = 0.25f;
        auto& p = add ("Meteor Toms", Rhythm, a, b); p.patA = pat ("x..x..x...x.x..."); p.patB = pat ("x.xx.xx.x.xx.x.x");
        seq (p, { 0, 0, 5, 7, 0, -5, 0, 7, 0, 3, 0, 5, 0, -2, 7, 0 }); p.morph = 0.4f; p.links[kMorph] = TURNS;
    }
    {   // 24. аккорд пилой, нарезанный рисунком → рисунок гуще, фильтр открыт
        Patch a = pad, b = pad;
        a.atk = 0.005f; a.rel = 0.3f; a.gate = 1.0f; a.gateLen = 0.5f; a.rate = 8; a.cutoff = 0.5f; a.fEnv = 0.4f; a.fDec = 0.1f; a.retrig = 1; a.reverb = 0.3f; a.delay = 0.3f; a.delayTime = 0.28f; a.lfoCut = 0;
        b = a; b.cutoff = 0.8f; b.gateLen = 0.35f; b.detune = 0.22f;
        auto& p = add ("Pulse Gate", Rhythm, a, b); p.patA = pat ("x.x...x.x.x...x."); p.patB = pat ("x.xx.xx.x.xx.xxx"); p.morph = 0.4f; p.links[kMorph] = NEAR_; p.links[kCutoff] = SPEED;
    }
    {   // 25. стеклянные щелчки → плотный рой
        Patch a = perc, b = perc;
        a.drum = 0; a.grain = 1.0f; a.gSize = 0.02f; a.gDens = 30; a.gJit = 1.0f; a.gSpread = 0.5f; a.gateLen = 0.25f; a.rate = 8; a.oct = 1; a.width = 0.9f; a.delay = 0.25f; a.delayTime = 0.14f; a.level = 0.75f;
        b = a; b.gDens = 90; b.gSize = 0.012f; b.gateLen = 0.6f; b.rate = 12;
        auto& p = add ("Click Swarm", Rhythm, a, b); p.tableA = p.tableB = 1; p.patA = pat ("x..x.x..x..x.x.."); p.patB = pat ("xxxxxxxxxxxxxxxx"); p.morph = 0.4f; p.links[kMorph] = SPEED;
    }
    {   // 26. металлические капли → чаще, с эхом
        Patch a = perc, b = perc;
        a.drum = 0; a.bell = 1.0f; a.inharm = 0.9f; a.bDecay = 0.5f; a.damp = 0.5f; a.rate = 5; a.oct = 1; a.reverb = 0.35f; a.width = 0.8f;
        b = a; b.rate = 9; b.bDecay = 0.25f; b.delay = 0.4f; b.delayTime = 0.17f; b.inharm = 0.6f;
        auto& p = add ("Metal Rain", Rhythm, a, b); p.patA = pat ("x...x..x..x...x."); p.patB = pat ("x.xx.x.xx.x.xx.x"); p.morph = 0.4f; p.links[kMorph] = NEAR_;
    }
    {   // 27. малый барабан на слабые доли → дробь
        Patch a = perc, b = perc;
        a.dNoise = 0.7f; a.dTone = 0.55f; a.dTune = -5; a.dSweep = 0.6f; a.dDecay = 0.16f; a.rate = 4; a.reverb = 0.25f;
        b = a; b.rate = 8; b.dDecay = 0.09f;
        auto& p = add ("Snare Field", Rhythm, a, b); p.patA = pat ("....x.......x..."); p.patB = pat ("..x.x.xx..x.xxxx"); p.morph = 0.3f; p.links[kMorph] = TURNS;
    }
    {   // 28. короткие синусные сигналы → чаще, с эхом
        Patch a = perc, b = perc;
        a.drum = 0; a.osc = 0.7f; a.wave = 3; a.detune = 0; a.gateLen = 0.3f; a.rate = 8; a.oct = 1; a.level = 0.5f; a.reverb = 0.2f;
        b = a; b.delay = 0.45f; b.delayTime = 0.21f; b.gateLen = 0.18f; b.wave = 2;
        auto& p = add ("Morse", Rhythm, a, b); p.patA = pat ("x.x...xx....x..."); p.patB = pat ("x.xx.xxx.x.xx.xx"); p.morph = 0.4f; p.links[kMorph] = PHASE;
    }
    {   // 29. струна шестнадцатыми по ступеням → скачки на октаву
        Patch a = perc, b = perc;
        a.drum = 0; a.pluck = 1.0f; a.bDecay = 0.5f; a.damp = 0.35f; a.seqAmt = 1; a.rate = 8; a.gateLen = 0.8f; a.delay = 0.25f; a.delayTime = 0.25f; a.reverb = 0.25f;
        b = a; b.damp = 0.15f; b.bDecay = 0.3f; b.rate = 10; b.drive = 0.3f;
        auto& p = add ("Pluck Engine", Rhythm, a, b); p.patA = pat ("x.x.x.x.x.x.x.x."); p.patB = pat ("xxx.xxx.xxx.xxxx");
        seq (p, { 0, 12, 7, 12, 0, 12, 3, 12, 0, 12, 7, 12, 0, 15, 7, 12 }); p.morph = 0.3f; p.links[kMorph] = SPEED; p.sync = true;
    }
    {   // 30. мягкий шейкер → громче, с акцентом
        Patch a = perc, b = perc;
        a.drum = 0; a.noise = 0.9f; a.fType = 2; a.cutoff = 0.82f; a.reso = 0.1f; a.gateLen = 0.35f; a.rate = 8; a.level = 0.4f; a.width = 0.8f; a.retrig = 0;
        b = a; b.fType = 1; b.cutoff = 0.7f; b.reso = 0.4f; b.gateLen = 0.6f; b.level = 0.55f;
        auto& p = add ("Shaker Drift", Rhythm, a, b); p.patA = pat ("x.x.x.x.x.x.x.x."); p.patB = pat ("xxxxxxxxxxxxxxxx"); p.morph = 0.4f; p.links[kMorph] = SPEED; p.links[kWidth] = SIDE;
    }

    // ════ КЛАВИШНЫЕ И СЕКВЕНЦИИ ════
    {   // 31. чистый щипок с эхом → ярче, с колокольчиком
        Patch a = key, b = key;
        b.bell = 0.4f; b.inharm = 0.3f; b.damp = 0.15f; b.delay = 0.4f;
        auto& p = add ("Star Pluck", Keys, a, b); p.morph = 0.5f; p.links[kMorph] = SPEED;
    }
    {   // 32. длинные колокола → стройнее, с эхом
        Patch a = key, b = key;
        a.pluck = 0; a.bell = 1.0f; a.inharm = 0.9f; a.bDecay = 3.5f; a.damp = 0.35f; a.reverb = 0.6f; a.revSize = 0.9f; a.rel = 2.5f; a.dec = 3.0f; a.sus = 0.5f;
        b = a; b.inharm = 0.25f; b.delay = 0.45f; b.delayTime = 0.42f; b.bDecay = 2.0f;
        auto& p = add ("Comet Bells", Keys, a, b); p.morph = 0.5f; p.links[kMorph] = NEAR_;
    }
    {   // 33. электропиано → звонче
        Patch a = key, b = key;
        a.pluck = 0; a.sub = 0.9f; a.oct = 1; a.fm = 0.3f; a.fmRatio = 14; a.fDec = 0.25f; a.dec = 1.4f; a.sus = 0.35f; a.chorus = 0.35f; a.delay = 0.12f;
        b = a; b.fm = 0.75f; b.fmRatio = 7; b.bell = 0.25f; b.inharm = 0.1f; b.bDecay = 1.0f;
        auto& p = add ("Glass Keys", Keys, a, b); p.morph = 0.4f; p.links[kMorph] = SPEED;
    }
    {   // 34. арпеджио вверх → шире и гуще
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.6f; a.wave = 0.4f; a.detune = 0.08f; a.cutoff = 0.55f; a.fEnv = 0.5f; a.fDec = 0.12f; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1; a.rate = 7;
        a.gateLen = 0.6f; a.dec = 0.3f; a.sus = 0.6f; a.rel = 0.3f; a.delay = 0.35f; a.delayTime = 0.285f;
        b = a; b.cutoff = 0.78f; b.rate = 9; b.detune = 0.18f; b.reverb = 0.5f;
        auto& p = add ("Arp Constellation", Seq, a, b); p.patA = pat ("x.x.x.x.x.x.x.x."); p.patB = pat ("xxxxxxxxxxxxxxxx");
        seq (p, { 0, 3, 7, 12, 15, 12, 7, 3, 0, 7, 12, 19, 24, 19, 12, 7 }); p.morph = 0.3f; p.links[kMorph] = NEAR_; p.links[kCutoff] = SPEED; p.sync = true;
    }
    {   // 35. орган → с вращением и перегрузом
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.6f; a.wave = 3; a.detune = 0.02f; a.osc2 = 0.5f; a.osc2Semi = 12; a.sub = 0.4f; a.atk = 0.01f; a.dec = 0.2f; a.sus = 0.95f; a.rel = 0.15f;
        a.delay = 0; a.chorus = 0.3f; a.cutoff = 0.9f;
        b = a; b.lfoAmp = 0.5f; b.lfoRate = 5.5f; b.lfoPitch = 0.06f; b.drive = 0.45f; b.osc2Semi = 19; b.chorus = 0.7f;
        auto& p = add ("Lunar Organ", Keys, a, b); p.morph = 0.4f; p.links[kMorph] = SPEED;
    }

    // ════ ДОБАВЛЕНО ПОЗЖЕ (номера 36+; в меню стоят в своих разделах) ════
    // ── ясные инструменты: нота слышна сразу и целиком, фактура — внутри звука ──
    {   // 36. мягкие молоточки с тёплым телом → внутри проступает дыхание
        Patch a = key, b = key;
        a.pluck = 0.55f; a.damp = 0.6f; a.bDecay = 1.2f; a.osc = 0.35f; a.wave = 3; a.detune = 0; a.sub = 0.25f; a.cutoff = 0.5f; a.fEnv = 0.25f; a.fDec = 0.4f; a.atk = 0.004f; a.dec = 1.8f;
        a.sus = 0.3f; a.rel = 1.2f; a.delay = 0.08f; a.reverb = 0.4f; a.revSize = 0.8f; a.grain = 0.08f; a.gSize = 0.25f; a.gDens = 8;
        b = a; b.grain = 0.3f; b.cutoff = 0.62f; b.reverb = 0.55f;
        auto& p = add ("Felt Keys", Keys, a, b); p.tableA = p.tableB = 3; p.morph = 0.3f; p.links[kMorph] = SPEED;
    }
    {   // 37. деревянная маримба с низом → звенит дольше
        Patch a = key, b = key;
        a.pluck = 0.25f; a.damp = 0.7f; a.bell = 0.75f; a.inharm = 0.18f; a.bDecay = 0.7f; a.sub = 0.45f; a.dec = 0.6f; a.sus = 0.0f; a.rel = 0.5f; a.cutoff = 0.7f;
        a.delay = 0.1f; a.reverb = 0.3f; a.width = 0.5f;
        b = a; b.bDecay = 1.8f; b.inharm = 0.3f; b.delay = 0.3f; b.reverb = 0.45f;
        auto& p = add ("Deep Marimba", Keys, a, b); p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 38. чистый тянущийся тон с щипком в начале → под ним появляется хор
        Patch a = key, b = key;
        a.pluck = 0.3f; a.osc = 0.5f; a.wave = 2.7f; a.osc2 = 0.2f; a.osc2Semi = 12; a.detune = 0; a.cutoff = 0.7f; a.atk = 0.01f; a.dec = 1.5f; a.sus = 0.75f; a.rel = 1.0f;
        a.chorus = 0.25f; a.delay = 0.12f; a.reverb = 0.4f;
        b = a; b.grain = 0.4f; b.gSize = 0.28f; b.gDens = 12; b.reverb = 0.55f;
        auto& p = add ("Clear Tone", Keys, a, b); p.tableA = p.tableB = 0; p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 39. калимба → с россыпью эха
        Patch a = key, b = key;
        a.pluck = 0.8f; a.damp = 0.45f; a.bDecay = 0.9f; a.bell = 0.3f; a.inharm = 0.4f; a.oct = 1; a.dec = 0.8f; a.sus = 0.0f; a.rel = 0.6f; a.cutoff = 0.85f; a.delay = 0.2f;
        a.delayTime = 0.3f; a.reverb = 0.35f;
        b = a; b.delay = 0.45f; b.bell = 0.45f; b.reverb = 0.5f;
        auto& p = add ("Kalimba Sky", Keys, a, b); p.morph = 0.3f; p.links[kMorph] = SPEED;
    }
    {   // 40. длинная струна-арфа → в хвосте звенит стекло
        Patch a = key, b = key;
        a.pluck = 1.0f; a.damp = 0.2f; a.bDecay = 3.0f; a.dec = 3.0f; a.sus = 0.4f; a.rel = 2.0f; a.cutoff = 0.9f; a.delay = 0.15f; a.reverb = 0.5f; a.revSize = 0.9f;
        b = a; b.grain = 0.35f; b.gSize = 0.12f; b.gDens = 14; b.gJit = 0.6f; b.bell = 0.2f; b.inharm = 0.2f;
        auto& p = add ("Glass Harp", Keys, a, b); p.tableA = p.tableB = 1; p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 41. старое пианино с плёнки: щипок, лёгкая расстройка и плавание → под ним струнные
        Patch a = key, b = key;
        a.pluck = 0.7f; a.damp = 0.4f; a.bDecay = 2.0f; a.osc = 0.2f; a.wave = 2.5f; a.detune = 0.06f; a.lfoRate = 0.7f; a.lfoPitch = 0.012f; a.cutoff = 0.6f; a.dec = 2.2f;
        a.sus = 0.3f; a.rel = 1.2f; a.drive = 0.08f; a.delay = 0.1f; a.reverb = 0.35f; a.noise = 0.012f;
        b = a; b.grain = 0.35f; b.gSize = 0.25f; b.gDens = 12; b.cutoff = 0.7f;
        auto& p = add ("Tape Piano", Keys, a, b); p.tableA = p.tableB = 2; p.morph = 0.3f; p.links[kMorph] = SPEED;
    }
    {   // 42. удар колокольчика, за ним тянется хор
        Patch a = key, b = key;
        a.pluck = 0; a.bell = 0.6f; a.inharm = 0.25f; a.bDecay = 1.4f; a.grain = 0.45f; a.gSize = 0.3f; a.gDens = 12; a.atk = 0.005f; a.dec = 2.0f; a.sus = 0.7f; a.rel = 1.6f;
        a.cutoff = 0.8f; a.reverb = 0.5f; a.delay = 0.1f;
        b = a; b.grain = 0.7f; b.bell = 0.4f; b.oct = 1; b.reverb = 0.65f;
        auto& p = add ("Mallet Choir", Keys, a, b); p.tableA = p.tableB = 0; p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 43. чистый поющий синус → чуть ярче и с вибрато
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.6f; a.wave = 3; a.detune = 0; a.sub = 0.2f; a.cutoff = 0.85f; a.atk = 0.02f; a.dec = 0.6f; a.sus = 0.85f; a.rel = 0.5f; a.delay = 0.25f; a.reverb = 0.4f; a.fmRatio = 2;
        b = a; b.fm = 0.25f; b.lfoRate = 5.0f; b.lfoPitch = 0.02f; b.delay = 0.35f;
        auto& p = add ("Pure Voice", Keys, a, b); p.morph = 0.3f; p.links[kMorph] = SPEED; p.mono = true; p.glide = true;
    }
    // ── светлые пэды и хоры ──
    {   // 44. светлая пила на октаву выше, открытый фильтр → сверху мерцает стекло
        Patch a = pad, b = pad;
        a.oct = 1; a.cutoff = 0.82f; a.detune = 0.1f; a.osc2 = 0.3f; a.osc = 0.45f; a.lfoCut = 0.08f; a.sub = 0.0f; a.fType = 0; a.atk = 0.7f; a.reverb = 0.6f;
        b = a; b.grain = 0.4f; b.gSize = 0.09f; b.gDens = 22; b.gJit = 0.7f; b.gSpread = 0.12f; b.cutoff = 0.95f;
        auto& p = add ("Morning Light", Pad, a, b); p.tableA = p.tableB = 1; p.morph = 0.4f; p.links[kMorph] = SPEED;
    }
    {   // 45. шёлковый хор → шире, с октавой сверху
        Patch a = pad, b = pad;
        a.osc = 0.12f; a.wave = 3; a.grain = 0.85f; a.gSize = 0.32f; a.gDens = 14; a.gPos = 0.4f; a.gJit = 0.25f; a.cutoff = 0.85f; a.atk = 0.6f; a.rel = 2.6f; a.lfoCut = 0.05f;
        b = a; b.gSpread = 0.12f; b.osc2 = 0.2f; b.osc = 0.2f; b.width = 1.0f; b.reverb = 0.7f; b.chorus = 0.7f;
        auto& p = add ("Silk Choir", Pad, a, b); p.tableA = p.tableB = 0; p.morph = 0.4f; p.links[kMorph] = NEAR_;
    }
    {   // 46. высокий хор с воздухом → растворяется в дыхании
        Patch a = pad, b = pad;
        a.osc = 0; a.osc2 = 0; a.grain = 0.9f; a.oct = 1; a.gSize = 0.3f; a.gDens = 12; a.cutoff = 0.9f; a.atk = 0.9f; a.rel = 3.0f; a.noise = 0.03f; a.reverb = 0.7f; a.lfoCut = 0.05f;
        b = a; b.gJit = 0.8f; b.gDens = 20; b.noise = 0.08f; b.fType = 1.5f; b.cutoff = 0.7f; b.reso = 0.15f;
        auto& p = add ("Angel Air", Pad, a, b); p.tableA = 0; p.tableB = 3; p.morph = 0.4f; p.links[kMorph] = TURNS;
    }
    {   // 47. хор и чистый синус вместе → сверху редкие колокольчики
        Patch a = pad, b = pad;
        a.osc = 0.3f; a.wave = 3; a.osc2 = 0.15f; a.grain = 0.6f; a.gSize = 0.3f; a.gDens = 12; a.cutoff = 0.8f; a.atk = 0.5f; a.detune = 0.04f; a.lfoCut = 0.06f;
        b = a; b.bell = 0.5f; b.inharm = 0.3f; b.bDecay = 2.5f; b.gate = 0.3f; b.retrig = 1; b.rate = 2; b.delay = 0.3f;
        auto& p = add ("Sky Choir", Pad, a, b); p.tableA = p.tableB = 0; p.patA = p.patB = pat ("x.....x....x...."); p.morph = 0.4f; p.links[kMorph] = SPEED;
    }
    {   // 48. тёплый светлый пэд с квинтой → раскрывается
        Patch a = pad, b = pad;
        a.wave = 2.5f; a.osc = 0.5f; a.osc2 = 0.3f; a.osc2Semi = 7; a.detune = 0.08f; a.cutoff = 0.68f; a.sub = 0.15f; a.atk = 1.0f; a.lfoCut = 0.1f;
        b = a; b.wave = 0.8f; b.cutoff = 0.9f; b.osc2Semi = 12; b.chorus = 0.75f; b.width = 1.0f;
        auto& p = add ("Sunrise", Pad, a, b); p.morph = 0.4f; p.links[kMorph] = PHASE;
    }
    {   // 49. стеклянный светлый пэд → звенит выше
        Patch a = pad, b = pad;
        a.osc = 0.25f; a.wave = 3; a.osc2 = 0.3f; a.osc2Semi = 12; a.grain = 0.6f; a.gSize = 0.2f; a.gDens = 14; a.cutoff = 0.88f; a.atk = 0.4f; a.lfoCut = 0.05f; a.reverb = 0.65f;
        b = a; b.oct = 1; b.gSize = 0.1f; b.gDens = 24; b.gJit = 0.6f; b.delay = 0.25f;
        auto& p = add ("Bright Halo", Pad, a, b); p.tableA = p.tableB = 1; p.morph = 0.4f; p.links[kMorph] = NEAR_;
    }
    // ── секвенции ──
    {   // 50. светлое арпеджио щипком → гуще и с эхом
        Patch a = key, b = key;
        a.pluck = 0.9f; a.damp = 0.3f; a.bDecay = 0.8f; a.oct = 1; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1; a.rate = 6; a.gateLen = 0.7f; a.dec = 0.5f; a.sus = 0.4f; a.rel = 0.4f;
        a.delay = 0.3f; a.delayTime = 0.33f; a.reverb = 0.4f;
        b = a; b.rate = 8; b.bell = 0.3f; b.inharm = 0.3f; b.delay = 0.45f;
        auto& p = add ("Sky Arp", Seq, a, b); p.patA = pat ("x.x.x.x.x.x.x.x."); p.patB = pat ("x.xxx.xxx.xxx.xx");
        seq (p, { 0, 7, 12, 16, 19, 16, 12, 7, 0, 7, 12, 16, 24, 19, 16, 12 }); p.morph = 0.3f; p.links[kMorph] = NEAR_; p.sync = true;
    }
    {   // 51. ровная синтезаторная линия → открывается фильтр
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.6f; a.wave = 1; a.pw = 0.35f; a.sub = 0.3f; a.cutoff = 0.42f; a.reso = 0.3f; a.fEnv = 0.5f; a.fDec = 0.15f; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1;
        a.rate = 6; a.gateLen = 0.5f; a.dec = 0.25f; a.sus = 0.5f; a.rel = 0.2f; a.delay = 0.25f; a.delayTime = 0.25f;
        b = a; b.cutoff = 0.7f; b.reso = 0.45f; b.wave = 0.3f; b.detune = 0.12f;
        auto& p = add ("Pulse Sequence", Seq, a, b); p.patA = pat ("x.x.x.x.x.x.x.x."); p.patB = pat ("x.x.xxx.x.x.xxx.");
        seq (p, { 0, 0, 12, 0, 7, 0, 12, 0, 0, 0, 10, 0, 7, 0, 3, 0 }); p.morph = 0.3f; p.links[kMorph] = NEAR_; p.links[kCutoff] = SPEED; p.sync = true;
    }
    {   // 52. колокольчики по ступеням → длиннее и стройнее
        Patch a = key, b = key;
        a.pluck = 0.2f; a.bell = 0.8f; a.inharm = 0.4f; a.bDecay = 1.0f; a.oct = 1; a.gate = 1.0f; a.retrig = 1; a.seqAmt = 1; a.rate = 4; a.gateLen = 0.9f; a.dec = 0.9f; a.sus = 0.3f;
        a.rel = 0.8f; a.delay = 0.3f; a.delayTime = 0.375f; a.reverb = 0.5f;
        b = a; b.bDecay = 2.2f; b.inharm = 0.15f; b.rate = 6; b.reverb = 0.6f;
        auto& p = add ("Bell Pattern", Seq, a, b); p.patA = pat ("x..x..x.x..x..x."); p.patB = pat ("x.xx.xx.x.xx.xx.");
        seq (p, { 0, 0, 0, 7, 0, 0, 12, 0, 5, 0, 0, 7, 0, 0, 12, 0 }); p.morph = 0.3f; p.links[kMorph] = PHASE; p.sync = true;
    }
    // ── эффекты ──
    {   // 53. ветер-подъём: шум в полосе, переход ведёт его вверх
        Patch a = pad, b = pad;
        a.osc = 0; a.osc2 = 0; a.noise = 0.8f; a.fType = 1; a.reso = 0.55f; a.cutoff = 0.25f; a.keyTrack = 0.5f; a.atk = 0.8f; a.rel = 2.0f; a.lfoCut = 0.1f; a.delay = 0.2f;
        b = a; b.cutoff = 0.92f; b.reso = 0.7f; b.delay = 0.4f;
        auto& p = add ("Riser Wind", Fx, a, b); p.morph = 0.2f; p.links[kMorph] = SPEED; p.links[kWidth] = SIDE;
    }
    {   // 54. глубокий дрон → гудит и рычит
        Patch a = pad, b = pad;
        a.osc = 0.3f; a.sub = 0.8f; a.oct = -2; a.detune = 0.2f; a.cutoff = 0.35f; a.fm = 0.1f; a.fmRatio = 0.5f; a.atk = 2.0f; a.rel = 4.0f; a.lfoCut = 0.3f; a.lfoRate = 0.07f;
        b = a; b.fm = 0.7f; b.fmRatio = 1.5f; b.cutoff = 0.55f; b.drive = 0.4f; b.noise = 0.1f;
        auto& p = add ("Deep Drone", Fx, a, b); p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 55. удар с длинным эхом → эхо разрастается
        Patch a = perc, b = perc;
        a.gate = 0; a.retrig = 0; a.dTune = 0.3f; a.dSweep = 0.7f; a.dDecay = 0.5f; a.dNoise = 0.3f; a.dec = 0.6f; a.rel = 0.6f; a.delay = 0.5f; a.delayTime = 0.45f; a.reverb = 0.6f;
        a.revSize = 0.95f; a.width = 0.9f;
        b = a; b.delay = 0.8f; b.reverb = 0.8f; b.dNoise = 0.6f; b.drive = 0.3f;
        auto& p = add ("Impact Echo", Fx, a, b); p.morph = 0.3f; p.links[kMorph] = NEAR_;
    }
    {   // 56. радиопыль: шум вспышками → чаще и звонче
        Patch a = pad, b = pad;
        a.osc = 0; a.osc2 = 0; a.noise = 0.7f; a.fType = 1.2f; a.reso = 0.6f; a.cutoff = 0.6f; a.keyTrack = 1.0f; a.atk = 0.005f; a.rel = 0.3f; a.gate = 1.0f; a.rate = 9; a.gateLen = 0.3f;
        a.delay = 0.35f; a.delayTime = 0.2f; a.reverb = 0.3f;
        b = a; b.rate = 14; b.cutoff = 0.8f; b.reso = 0.8f; b.gateLen = 0.2f;
        auto& p = add ("Radio Dust", Fx, a, b); p.patA = pat ("x..x.x...x..x.x."); p.patB = pat ("xx.xxx.x.xx.xxx."); p.morph = 0.3f; p.links[kMorph] = SPEED;
    }
    {   // 57. мерцающее стекло, плывущее по высоте → осыпается вниз
        Patch a = pad, b = pad;
        a.osc = 0; a.osc2 = 0; a.grain = 0.9f; a.oct = 1; a.gSize = 0.08f; a.gDens = 26; a.gJit = 0.9f; a.gSpread = 0.25f; a.cutoff = 0.95f; a.atk = 0.3f; a.rel = 3.0f;
        a.lfoRate = 0.3f; a.lfoPitch = 0.03f; a.delay = 0.4f; a.reverb = 0.7f;
        b = a; b.oct = 0; b.gSpread = 0.6f; b.gSize = 0.14f; b.lfoPitch = 0.12f;
        auto& p = add ("Shimmer Fall", Fx, a, b); p.tableA = p.tableB = 1; p.morph = 0.3f; p.links[kMorph] = TURNS;
    }

    // ── чистые клавишные: нота берётся точно, без расстройки — на них хорошо слышно, какой интервал играет тело.
    //    Без струны (щипок звучит как гитара): тело ноты — синус, сверху стройные обертоны, которые гаснут тем
    //    быстрее, чем они выше, и короткая яркая атака молоточка — фильтром и FM ──
    {   // 58. космическое пианино: сухо и отчётливо — удар, быстрый спад, почти без зала (слышно каждый интервал)
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.42f; a.wave = 2.8f; a.detune = 0; a.bell = 0.6f; a.inharm = 0.0f; a.damp = 0.5f; a.bDecay = 1.6f; a.sub = 0.12f; a.fm = 0.12f; a.fmRatio = 4;
        a.cutoff = 0.6f; a.fEnv = 0.5f; a.fDec = 0.15f; a.keyTrack = 0.7f; a.atk = 0.003f; a.dec = 1.4f; a.sus = 0.12f; a.rel = 0.3f;
        a.delay = 0.0f; a.reverb = 0.16f; a.revSize = 0.6f; a.width = 0.4f; a.chorus = 0;
        b = a; b.cutoff = 0.72f; b.reverb = 0.3f;
        auto& p = add ("Space Piano", Keys, a, b); p.morph = 0.2f; p.links[kMorph] = 0;
    }
    {   // 59. большой рояль в зале: ниже, темнее, с длинным хвостом — но удар молоточка слышен → под нотой тихий хор
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.4f; a.wave = 2.6f; a.detune = 0; a.bell = 0.5f; a.inharm = 0.0f; a.damp = 0.6f; a.bDecay = 2.6f; a.sub = 0.4f; a.fm = 0.1f; a.fmRatio = 2;
        a.cutoff = 0.46f; a.fEnv = 0.6f; a.fDec = 0.2f; a.keyTrack = 0.7f; a.atk = 0.004f; a.dec = 2.4f; a.sus = 0.2f; a.rel = 0.6f;
        a.delay = 0.0f; a.reverb = 0.4f; a.revSize = 0.92f; a.width = 0.7f; a.chorus = 0;
        b = a; b.grain = 0.14f; b.gSize = 0.3f; b.gDens = 10; b.reverb = 0.5f;
        auto& p = add ("Ambient Grand", Keys, a, b); p.tableA = p.tableB = 0; p.morph = 0.2f; p.links[kMorph] = 0;
    }
    {   // 60. чистое электропиано с колокольчиком в атаке → звонче
        Patch a = key, b = key;
        a.pluck = 0; a.sub = 0.85f; a.oct = 1; a.fm = 0.16f; a.fmRatio = 14; a.fDec = 0.3f; a.cutoff = 0.85f; a.atk = 0.003f; a.dec = 2.2f; a.sus = 0.4f; a.rel = 0.9f;
        a.chorus = 0.12f; a.delay = 0.14f; a.reverb = 0.4f; a.width = 0.6f;
        b = a; b.fm = 0.36f; b.delay = 0.24f;
        auto& p = add ("Crystal EP", Keys, a, b); p.morph = 0.25f; p.links[kMorph] = SPEED;
    }
    {   // 61. мягкое тёплое электропиано: круглый тон, почти без атаки → чуть открывается
        Patch a = key, b = key;
        a.pluck = 0; a.sub = 0.8f; a.oct = 1; a.fm = 0.07f; a.fmRatio = 2; a.osc = 0.12f; a.wave = 3; a.detune = 0; a.cutoff = 0.5f; a.fEnv = 0.18f; a.fDec = 0.4f; a.keyTrack = 0.7f;
        a.atk = 0.012f; a.dec = 2.4f; a.sus = 0.55f; a.rel = 0.9f; a.chorus = 0.1f; a.delay = 0.08f; a.reverb = 0.38f; a.width = 0.5f;
        b = a; b.cutoff = 0.68f; b.fm = 0.16f;
        auto& p = add ("Soft Keys", Keys, a, b); p.morph = 0.25f; p.links[kMorph] = SPEED;
    }
    {   // 62. вибрафон: чистый тон пластины, в атаке — металлический призвук на две октавы выше; громкость качается
        Patch a = key, b = key;
        a.pluck = 0; a.sub = 0.85f; a.oct = 1; a.fm = 0.14f; a.fmRatio = 8; a.fDec = 0.12f; a.cutoff = 0.9f; a.fEnv = 0.1f; a.atk = 0.003f; a.dec = 3.0f; a.sus = 0.25f; a.rel = 1.6f;
        a.lfoRate = 4.5f; a.lfoAmp = 0.14f; a.delay = 0.1f; a.reverb = 0.45f; a.revSize = 0.85f;
        b = a; b.dec = 4.0f; b.lfoAmp = 0.24f; b.reverb = 0.58f;
        auto& p = add ("Star Vibes", Keys, a, b); p.morph = 0.25f; p.links[kMorph] = NEAR_;
    }
    {   // 63. стеклянное пианино: высоко и звонко, обертоны чуть «стеклянные» → больше эха
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.3f; a.wave = 3; a.detune = 0; a.bell = 0.7f; a.inharm = 0.05f; a.damp = 0.3f; a.bDecay = 2.6f; a.oct = 1; a.sub = 0.2f; a.fm = 0.12f; a.fmRatio = 6;
        a.cutoff = 0.8f; a.fEnv = 0.3f; a.fDec = 0.18f; a.atk = 0.004f; a.dec = 2.6f; a.sus = 0.28f; a.rel = 1.2f; a.delay = 0.18f; a.delayTime = 0.33f; a.reverb = 0.5f; a.revSize = 0.88f;
        b = a; b.delay = 0.34f; b.inharm = 0.12f;
        auto& p = add ("Glass Piano", Keys, a, b); p.morph = 0.25f; p.links[kMorph] = SPEED;
    }
    // ── самые простые синты: один чистый голос, сухо, коротко — интервал слышен сразу ──
    {   // 64. чистый синус
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.7f; a.wave = 3; a.detune = 0; a.cutoff = 0.9f; a.fEnv = 0; a.atk = 0.004f; a.dec = 0.5f; a.sus = 0.7f; a.rel = 0.15f;
        a.delay = 0; a.reverb = 0.1f; a.revSize = 0.5f; a.width = 0.3f; a.chorus = 0;
        b = a; b.osc2 = 0.2f; b.osc2Semi = 12;
        auto& p = add ("Pure Sine", Keys, a, b); p.morph = 0.0f; p.links[kMorph] = 0;
    }
    {   // 65. треугольные клавиши: мягкий удар и спад
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.7f; a.wave = 2; a.detune = 0; a.cutoff = 0.7f; a.fEnv = 0.2f; a.fDec = 0.2f; a.atk = 0.003f; a.dec = 0.8f; a.sus = 0.35f; a.rel = 0.2f;
        a.delay = 0; a.reverb = 0.12f; a.revSize = 0.5f; a.width = 0.3f; a.chorus = 0;
        b = a; b.cutoff = 0.85f;
        auto& p = add ("Triangle Keys", Keys, a, b); p.morph = 0.0f; p.links[kMorph] = 0;
    }
    {   // 66. классический прямоугольный лид: один голос, ровный тон
        Patch a = key, b = key;
        a.pluck = 0; a.osc = 0.6f; a.wave = 1; a.pw = 0.5f; a.detune = 0; a.cutoff = 0.52f; a.reso = 0.12f; a.fEnv = 0.3f; a.fDec = 0.2f; a.atk = 0.003f; a.dec = 0.3f; a.sus = 0.75f;
        a.rel = 0.12f; a.delay = 0; a.reverb = 0.1f; a.revSize = 0.5f; a.width = 0.2f; a.chorus = 0;
        b = a; b.cutoff = 0.7f;
        auto& p = add ("Square Lead", Keys, a, b); p.morph = 0.0f; p.links[kMorph] = 0; p.mono = true;
    }
    // выравнивание громкости состояний А и Б (замер tools: orbit render): множители к level
    static const float kTrim[][2] {
#include "OrbitTrims.inc"
    };
    for (size_t i = 0; i < v.size() && i < sizeof (kTrim) / sizeof (kTrim[0]); ++i) { v[i].a.level *= kTrim[i][0]; v[i].b.level *= kTrim[i][1]; }
    return v;
}
} // namespace detail

inline const std::vector<Preset>& presets()
{
    static std::vector<Preset> p = detail::makePresets();
    return p;
}

// стартовые ручки инструмента: ручка показывает значение в состоянии А (см. Synth::buildCurrent)
inline Controls defaultControls (const Preset& p)
{
    Controls c;
    c.knob[kReverb] = p.a.reverb; c.knob[kDelay] = p.a.delay; c.knob[kRhythm] = p.a.gate; c.knob[kMorph] = p.morph;
    c.knob[kDrive] = p.a.drive; c.knob[kChorus] = p.a.chorus;
    c.knob[kAttack] = Synth::timeKnob (p.a.atk, 0.001f, 4.0f); c.knob[kRelease] = Synth::timeKnob (p.a.rel, 0.02f, 8.0f);
    c.knob[kCutoff] = p.a.cutoff; c.knob[kWidth] = p.a.width;
    c.links = p.links; c.mono = p.mono; c.glide = p.glide; c.sync = p.sync;
    return c;
}

inline const char* familyName (int f)
{
    static const char* const n[] { "Pads", "Bass", "Rhythm", "Keys", "Seq", "FX" };
    return f >= 0 && f < kFamilies ? n[f] : "";
}
} // namespace orbit
