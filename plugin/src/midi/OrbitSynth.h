#pragma once

// 3Body MIDI, встроенный звук: «Orbit» — один движок, на котором собрана библиотека инструментов (OrbitPresets.h).
//
// Идея — переходность. У инструмента два состояния, А и Б (структура Patch), и ручка Morph между ними. Положение
// на переходе, как и любую другую ручку, можно привязать к полёту тела: скорость, близость к носителю, повороты,
// положение слева-справа, фаза орбиты. Бас у носителя дробится в ритмическую фигуру, пэд рассыпается в зёрна —
// это одно и то же: Morph едет от А к Б.
//
// Источники звука голоса (уровни — в Patch, смешиваются свободно):
//   osc   — три расстроенных генератора (пила → прямоугольник → треугольник → синус) и второй, со сдвигом;
//   sub   — синус октавой ниже, с фазовой модуляцией (fm);
//   noise — белый шум;
//   grain — гранулы из готовой таблицы (хор, стекло, струнные, дыхание), высота следует ноте;
//   pluck — струна Карплуса — Стронга;
//   bell  — четыре затухающих синуса, от гармонических к колокольным;
//   drum  — удар: синус с падающей высотой и шумовой щелчок.
// Дальше — фильтр, огибающая, перегруз; на весь синт — хорус, задержка, реверберация, ширина.
// Ритм: 16 шагов; на каждом шаге звук открывается (gate) и, если надо, перезапускаются щипок / колокол / удар и
// сдвигается высота (seq). Шаги идут по своим часам или, с тумблером Sync, по углу тела на орбите — 16 шагов на виток.
//
// Потоки: prepare / setPreset — message thread; всё остальное — аудиопоток, без аллокаций и локов.
// Без JUCE: параметры приходят снаружи готовыми числами (см. SoundBank).

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace orbit
{
constexpr int kKnobs = 10;   // Reverb, Delay, Rhythm, Morph, Drive, Chorus, Attack, Release, Cutoff, Width
constexpr int kSources = 5;  // скорость, близость, повороты, слева-справа, фаза орбиты
constexpr int kVoices = 6;
constexpr int kGrains = 8;
constexpr int kSteps = 16;
constexpr int kTableBits = 17, kTableSize = 1 << kTableBits; // таблица гранул, ~2.7 с на 48 кГц
constexpr int kTables = 4;
constexpr float kTableNote = 48.0f; // высота записи в таблицах — C3

enum Knob { kReverb = 0, kDelay, kRhythm, kMorph, kDrive, kChorus, kAttack, kRelease, kCutoff, kWidth };
enum Family { Pad = 0, Bass, Rhythm, Keys, Seq, Fx, kFamilies };

// Одно состояние инструмента. Только float: переход А→Б — покомпонентная смесь.
struct Patch
{
    float osc = 0, sub = 0, noise = 0, grain = 0, pluck = 0, bell = 0, drum = 0; // уровни источников
    float wave = 0;        // 0 пила, 1 прямоугольник, 2 треугольник, 3 синус (между — смесь)
    float detune = 0.1f;   // расстройка трёх генераторов, полутона
    float osc2 = 0, osc2Semi = 12; // второй генератор: уровень и сдвиг в полутонах
    float pw = 0.5f;       // скважность прямоугольника
    float fm = 0, fmRatio = 2; // sub: глубина и кратность фазовой модуляции
    float gSize = 0.14f, gDens = 14, gPos = 0.3f, gJit = 0.25f, gSpread = 0.05f; // гранулы: длина с, штук/с, место, разброс места, разброс высоты (полутона)
    float damp = 0.4f;     // щипок: глухость струны; колокол: скорость затухания верхов
    float inharm = 0;      // колокол: 0 — гармоники, 1 — колокольные обертоны
    float bDecay = 1.2f;   // колокол / щипок: длина, с
    float dTune = 0, dSweep = 3, dDecay = 0.18f, dNoise = 0.2f, dTone = 0.5f; // удар: сдвиг полутонов, глубина падения высоты, длина, доля шума, яркость шума
    float cutoff = 0.7f, reso = 0.15f, fEnv = 0.2f, fType = 0, keyTrack = 0.4f; // фильтр: 0..1, резонанс, глубина огибающей, 0 НЧ / 1 полоса / 2 ВЧ
    float atk = 0.01f, dec = 0.3f, sus = 0.8f, rel = 0.4f; // огибающая громкости, с
    float fDec = 0.4f;     // спад огибающей фильтра, с
    float lfoRate = 0.3f, lfoPitch = 0, lfoCut = 0, lfoAmp = 0; // медленная волна: Гц, вибрато (полутона), фильтр, громкость
    float gate = 0;        // ритм: насколько звук дробится шагами (0 — тянется)
    float rate = 6;        // шагов в секунду
    float gateLen = 0.5f;  // доля шага, пока звук открыт
    float retrig = 0;      // > 0.5: каждый шаг заново ударяет щипок / колокол / удар и огибающую фильтра
    float seqAmt = 0;      // > 0.5: высота шагов идёт по рисунку seq
    float level = 0.5f, drive = 0, chorus = 0, delay = 0, delayTime = 0.33f, reverb = 0.2f, revSize = 0.6f, width = 0.6f;
    float oct = 0;         // сдвиг октав
};

struct Preset
{
    const char* name = "";
    int family = Pad;
    Patch a, b;
    std::uint16_t patA = 0xffff, patB = 0xffff; // рисунок шагов (бит 0 — первый шаг)
    std::array<std::int8_t, kSteps> seq {};     // сдвиги высоты по шагам, полутона
    int tableA = 0, tableB = 0;                 // таблица гранул в состояниях А и Б
    float morph = 0;                            // стартовое положение ручки Morph
    std::array<std::uint8_t, kKnobs> links {};  // стартовые привязки ручек (биты — источники)
    bool mono = false, glide = false, sync = false;
    float trim = 1.0f;                          // выравнивание громкости (подобрано замером)
};

// что синт получает от плагина раз в блок
struct Controls
{
    std::array<float, kKnobs> knob {};          // 0..1; у выключенных эффектов уже 0
    std::array<std::uint8_t, kKnobs> links {};
    bool mono = false, glide = false, sync = false;
    float gainDb = 0;
};

// движение тела относительно своего поля, раз в блок
struct Motion
{
    double pos[3] {}, vel[3] {}, acc[3] {}; // тело
    double centre[3] {};                    // носитель (или центр сцены для Space)
    double sceneX = 0;                      // x тела в сцене — «слева-справа»
    bool paused = false;
    double blockSeconds = 0;
};

namespace detail
{
inline float fastTanh (float x) noexcept { x = x < -3.0f ? -3.0f : x > 3.0f ? 3.0f : x; const float x2 = x * x; return x * (27.0f + x2) / (27.0f + 9.0f * x2); } // на ±3 ровно ±1
inline float mix (float a, float b, float t) noexcept { return a + (b - a) * t; }
inline float clamp01 (float v) noexcept { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline float noteHz (float n) noexcept { return 440.0f * std::pow (2.0f, (n - 69.0f) / 12.0f); }

struct Rng
{
    std::uint32_t s = 0x9e3779b9u;
    float next() noexcept { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float) (s >> 8) * (1.0f / 16777216.0f); } // 0..1
    float bi() noexcept { return next() * 2.0f - 1.0f; }
};

// таблицы гранул: считаются один раз на процесс
struct Tables
{
    std::array<std::vector<float>, kTables> t;
    Tables()
    {
        const double sr = 48000.0, f0 = 130.8128; // C3
        const double pi2 = 6.283185307179586;
        Rng rng;
        for (auto& v : t) v.assign ((size_t) kTableSize, 0.0f);
        const double period = (double) kTableSize / sr; // таблица зациклена: все медленные движения кратны её длине
        for (int i = 0; i < kTableSize; ++i)
        {
            const double x = (double) i / sr, lp = x / period; // lp 0..1 по длине таблицы
            // 0 — «хор»: гармоники под двумя плавающими формантами
            {
                const double f1 = 520 + 260 * std::sin (pi2 * lp), f2 = 1250 + 600 * std::sin (pi2 * 2 * lp + 1.3);
                double s = 0;
                for (int h = 1; h <= 26; ++h)
                {
                    const double f = f0 * h;
                    const double a = std::exp (-std::pow ((f - f1) / 170.0, 2)) + 0.7 * std::exp (-std::pow ((f - f2) / 240.0, 2)) + 0.25 / h;
                    s += a * std::sin (pi2 * f * x + h * 0.7 + 0.25 * std::sin (pi2 * 3 * lp + h));
                }
                t[0][(size_t) i] = (float) (s * 0.16);
            }
            // 1 — «стекло»: негармонический пучок с мерцанием
            {
                static const double r[] { 1.0, 2.76, 4.07, 5.43, 6.8, 8.21, 10.4, 12.9 };
                double s = 0;
                for (int h = 0; h < 8; ++h)
                    s += (0.5 + 0.5 * std::sin (pi2 * (h + 1) * lp + h * 1.9)) / (1.0 + h * 0.6) * std::sin (pi2 * f0 * r[h] * x + h);
                t[1][(size_t) i] = (float) (s * 0.3);
            }
            // 2 — «струнные»: семь расстроенных пил, верх приглушён
            {
                static const double det[] { -0.11, -0.07, -0.03, 0.0, 0.04, 0.08, 0.12 };
                double s = 0;
                for (int d = 0; d < 7; ++d)
                {
                    const double f = f0 * std::pow (2.0, det[d] / 12.0);
                    for (int h = 1; h <= 14; ++h) s += std::sin (pi2 * f * h * x + d * 1.1 + h * 0.3) / (h * (1.0 + h * 0.08));
                }
                t[2][(size_t) i] = (float) (s * 0.09);
            }
        }
        // 3 — «дыхание»: шум через гребёнку на высоте ноты и плавный фильтр
        {
            const int comb = (int) std::lround (sr / f0);
            std::vector<float> line ((size_t) comb, 0.0f);
            float lpState = 0;
            for (int pass = 0; pass < 2; ++pass) // второй проход — уже разогретая гребёнка: стык цикла без щелчка
                for (int i = 0; i < kTableSize; ++i)
                {
                    const float in = rng.bi();
                    float& d = line[(size_t) (i % comb)];
                    const float y = in * 0.22f + d * 0.93f;
                    lpState += 0.35f * (y - lpState);
                    d = lpState;
                    if (pass == 1) t[3][(size_t) i] = lpState * 0.55f;
                }
        }
    }
    static const Tables& get() { static const Tables tb; return tb; }
};

// фильтр с переменным состоянием (TPT): НЧ / полоса / ВЧ из одного ядра
struct Svf
{
    float ic1 = 0, ic2 = 0;
    void reset() noexcept { ic1 = ic2 = 0; }
    // g = tan(pi f / sr), k = 1/Q
    inline void tick (float x, float g, float k, float& lp, float& bp, float& hp) noexcept
    {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

// Место чтения в кольцевом буфере: на delay сэмплов раньше записи, всегда в [0, len). Крошечный минус (−0.001) после
// += len округляется во float ровно до len — это уже за концом буфера: оттуда в эхо и реверберацию попадал мусор из
// чужой памяти (шум или NaN — тишина навсегда).
inline float ringPos (int write, float delay, int len) noexcept
{
    float p = (float) write - delay;
    if (p < 0) p += (float) len;
    return p >= 0 && p < (float) len ? p : 0.0f;
}

inline float polyBlep (float t, float dt) noexcept
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
} // namespace detail

class Synth
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        tables = &detail::Tables::get();
        const int dl = (int) (sr * 1.6f) + 8;
        delayL.assign ((size_t) dl, 0.0f); delayR.assign ((size_t) dl, 0.0f);
        const int cl = (int) (sr * 0.05f) + 8;
        chorL.assign ((size_t) cl, 0.0f); chorR.assign ((size_t) cl, 0.0f);
        static const float rv[] { 0.0297f, 0.0371f, 0.0411f, 0.0437f, 0.0513f, 0.0571f, 0.0617f, 0.0683f };
        for (int i = 0; i < 8; ++i) { comb[i].assign ((size_t) (rv[i] * sr * 1.4f) + 8, 0.0f); combLen[i] = (int) (rv[i] * sr); combPos[i] = 0; combLp[i] = 0; }
        static const float av[] { 0.0051f, 0.0077f, 0.0101f, 0.0127f };
        for (int i = 0; i < 4; ++i) { ap[i].assign ((size_t) (av[i] * sr) + 8, 0.0f); apLen[i] = (int) (av[i] * sr); apPos[i] = 0; }
        for (auto& v : voices) { v.string.assign ((size_t) (sr / 18.0f) + 8, 0.0f); v.active = false; }
        resetAll();
    }

    // message thread: инструмент. Аудиопоток подхватит в начале блока.
    void setPreset (const Preset* p) noexcept { pendingPreset.store (p, std::memory_order_release); }

    void resetAll() noexcept
    {
        for (auto& v : voices) { v.active = false; v.env = 0; v.stage = 4; }
        std::fill (delayL.begin(), delayL.end(), 0.0f); std::fill (delayR.begin(), delayR.end(), 0.0f);
        std::fill (chorL.begin(), chorL.end(), 0.0f); std::fill (chorR.begin(), chorR.end(), 0.0f);
        for (auto& c : comb) std::fill (c.begin(), c.end(), 0.0f);
        for (auto& a : ap) std::fill (a.begin(), a.end(), 0.0f);
        for (auto& v : voices) { std::fill (v.string.begin(), v.string.end(), 0.0f); v.strLp = 0; v.flt.reset(); }
        for (float& c : combLp) c = 0;
        for (auto& s : src) s = 0.5f;
        dcL = dcR = 0; revTail = 0;
        haveRange = false; stepClock = 0; step = -1; turnsPerSec = 0; haveAngle = false;
        outGain = 0;
    }

    // раз в блок: ручки и движение тела
    void beginBlock (const Controls& c, const Motion& m) noexcept
    {
        if (const auto* p = pendingPreset.exchange (nullptr, std::memory_order_acq_rel)) preset = p;
        ctl = c;
        bend = ctl.glide ? bendIn : 0.0f;
        updateSources (m);
        // ручки с привязками: значение + (источник − 0.5) по каждой включённой привязке
        for (int k = 0; k < kKnobs; ++k)
        {
            float v = c.knob[(size_t) k];
            const unsigned l = c.links[(size_t) k];
            if (l != 0)
            {
                float sum = 0; int n = 0;
                for (int s = 0; s < kSources; ++s) if ((l >> s) & 1u) { sum += src[s] - 0.5f; ++n; }
                v += sum / (float) n * (k == kMorph ? 1.0f : 0.6f); // размах привязки: переход — весь ход ручки, остальные — ±0.3
            }
            eff[(size_t) k] = detail::clamp01 (v);
            shown[(size_t) k].store (eff[(size_t) k], std::memory_order_relaxed);
        }
        if (preset != nullptr) buildCurrent();
        gainTarget = std::pow (10.0f, c.gainDb / 20.0f);
    }

    void noteOn (int note, float velocity) noexcept
    {
        if (preset == nullptr) return;
        // Клавишные: тело летит через кольца быстро — нот много в секунду, и каждая с полным ударом звучит как
        // тремоло на струнах. Нота сразу за предыдущей берётся мягче (связная линия), одиночная — в полную силу.
        strikeGain = 1.0f;
        if (preset->family == Keys && sr > 0)
        {
            const float gap = (float) sinceNoteOn / (0.12f * sr);
            if (gap < 1.0f) { strikeGain = 0.75f + 0.25f * gap; velocity *= 0.88f + 0.12f * gap; } // чуть мягче, но нота остаётся отчётливой
        }
        sinceNoteOn = 0;
        Voice* v = nullptr;
        if (ctl.mono)
        {
            v = &voices[0];
            for (int i = 1; i < kVoices; ++i) if (voices[(size_t) i].active) voices[(size_t) i].stage = 3;
            const bool legato = v->active && v->stage < 3;
            v->target = (float) note;
            v->note = note; v->held = true; v->vel = velocity;
            if (legato) { if (! ctl.glide) v->pitch = (float) note; return; }
            startVoice (*v, note, velocity, v->active ? v->pitch : (float) note);
            return;
        }
        for (auto& c : voices) if (c.active && c.note == note) { v = &c; break; }           // та же нота — тот же голос
        if (v == nullptr) for (auto& c : voices) if (! c.active) { v = &c; break; }
        if (v == nullptr) { float best = 2; for (auto& c : voices) if (c.stage == 3 && c.env < best) { best = c.env; v = &c; } }
        if (v == nullptr) { std::uint32_t old = ~0u; for (auto& c : voices) if (c.age < old) { old = c.age; v = &c; } }
        startVoice (*v, note, velocity, ctl.glide && lastNote >= 0 ? (float) lastNote : (float) note);
    }

    void noteOff (int note) noexcept
    {
        for (auto& v : voices)
            if (v.active && v.note == note && v.held) { v.held = false; v.stage = 3; }
    }

    // Подтяжка: движок нот плавно ведёт высоту от ноты кольца к соседней, пока тело летит через кольцо (до полутона
    // и больше). С выключенным GLIDE синт её не слушает — каждая нота звучит ровно на своей высоте.
    void setPitchBend (float semis) noexcept { bendIn = semis; bend = ctl.glide ? semis : 0.0f; }
    void allNotesOff() noexcept { for (auto& v : voices) if (v.active) { v.held = false; v.stage = 3; } }
    int activeVoices() const noexcept { int n = 0; for (const auto& v : voices) n += v.active ? 1 : 0; return n; }
    double tailSeconds() const noexcept { return 1.0 + (double) cur.rel * 1.5 + (double) eff[kDelay] * 4.0 + (double) eff[kReverb] * 6.0; }
    float shownKnob (int k) const noexcept { return shown[(size_t) k].load (std::memory_order_relaxed); } // для окна: ручка с учётом привязок
    float source (int s) const noexcept { return src[s]; }

    void render (float* l, float* r, int n) noexcept
    {
        if (preset == nullptr || sr <= 0) { std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f); return; }
        advanceSteps (n);
        sinceNoteOn = std::min (sinceNoteOn + n, 1 << 28);
        std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f);
        for (auto& v : voices) if (v.active) renderVoice (v, l, r, n);
        if (! effects (l, r, n)) // в эффекты попало невозможное число (NaN, бесконечность) — само оно оттуда не уйдёт
        {
            resetAll();
            std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f);
        }
    }

private:
    struct Grain { float pos = 0, inc = 1, ph = 1, dph = 0, pan = 0; int table = 0; };
    struct Voice
    {
        bool active = false, held = false;
        int note = 60; float vel = 1, pitch = 60, target = 60;
        std::uint32_t age = 0;
        int stage = 4; float env = 0, fenv = 0;        // 0 атака, 1 спад, 2 держится, 3 отпущена, 4 молчит
        float ph[3] {}, ph2 = 0, phSub = 0, phMod = 0, lfo = 0;
        detail::Svf flt;
        std::array<Grain, kGrains> grains; float grainClock = 0;
        std::vector<float> string; int strPos = 0; float strLp = 0; float strBurst = 0;
        float bellPh[4] {}, bellAmp[4] {};
        float drumPh = 0, drumT = 1e3f, drumNoise = 0, drumHp = 0;
        float gateEnv = 1, gateAccent = 1; int gateLeft = 0; float seqOff = 0, seqCur = 0;
        float pan = 0;
        detail::Rng rng;
    };

    void startVoice (Voice& v, int note, float velocity, float fromPitch) noexcept
    {
        const bool fresh = ! v.active;
        v.active = true; v.held = true; v.note = note; v.vel = velocity; v.target = (float) note; v.pitch = fromPitch;
        v.age = ++ageCounter; v.stage = 0; v.fenv = 1.0f;
        if (fresh)
        {
            v.env = 0; v.flt.reset(); v.grainClock = 0;
            for (auto& g : v.grains) g.ph = 1.0f;
            v.rng.s = 0x1234567u + (std::uint32_t) note * 7919u + ageCounter * 104729u;
            for (float& p : v.ph) p = v.rng.next();
            v.ph2 = v.rng.next(); v.phSub = 0; v.phMod = 0; v.lfo = v.rng.next();
            v.gateEnv = 1; v.gateLeft = 0; v.seqOff = v.seqCur = 0;
        }
        v.pan = ((float) ((note * 5) % 12) / 11.0f - 0.5f) * 1.2f;
        lastNote = note;
        strike (v);
    }

    // удар: щипок, колокол, барабан
    void strike (Voice& v) noexcept
    {
        v.strBurst = strikeGain;
        for (int i = 0; i < 4; ++i) v.bellAmp[i] = strikeGain;
        v.drumT = 0; v.drumPh = 0; v.drumNoise = 1.0f;
        v.fenv = strikeGain;
    }

    void updateSources (const Motion& m) noexcept
    {
        if (m.paused) return;
        const double rx = m.pos[0] - m.centre[0], ry = m.pos[1] - m.centre[1], rz = m.pos[2] - m.centre[2];
        const float dist = (float) std::sqrt (rx * rx + ry * ry + rz * rz);
        const float speed = (float) std::sqrt (m.vel[0] * m.vel[0] + m.vel[1] * m.vel[1] + m.vel[2] * m.vel[2]);
        const float accel = (float) std::sqrt (m.acc[0] * m.acc[0] + m.acc[1] * m.acc[1] + m.acc[2] * m.acc[2]);
        const float x = (float) m.sceneX;
        const float raw[4] { speed, dist, accel, x };
        if (! std::isfinite (speed + dist + accel + x)) return; // сломанная физика в звук не идёт: держим прежние значения
        if (! haveRange) { for (int i = 0; i < 4; ++i) { lo[i] = raw[i]; hi[i] = raw[i]; } haveRange = true; }
        // «обычный» размах величины копится сам: границы раздвигаются сразу и медленно (десятки секунд) сходятся обратно
        const float leak = (float) std::min (1.0, m.blockSeconds / 40.0);
        float nrm[4];
        for (int i = 0; i < 4; ++i)
        {
            lo[i] = std::min (lo[i], raw[i]); hi[i] = std::max (hi[i], raw[i]);
            const float mid = 0.5f * (lo[i] + hi[i]);
            lo[i] += (mid - lo[i]) * leak; hi[i] += (mid - hi[i]) * leak;
            const float span = hi[i] - lo[i];
            nrm[i] = span > 1e-6f * (1.0f + std::abs (hi[i])) ? detail::clamp01 ((raw[i] - lo[i]) / span) : 0.5f;
        }
        const float angle = std::atan2 ((float) rz, (float) rx);
        const float target[kSources] { nrm[0], 1.0f - nrm[1], nrm[2], nrm[3], 0.5f - 0.5f * std::cos (angle) };
        const float k = (float) std::min (1.0, m.blockSeconds / 0.06); // сгладить: ~60 мс
        for (int s = 0; s < kSources; ++s) src[s] += (target[s] - src[s]) * k;
        // угол на орбите — для ритма «по витку»
        if (haveAngle)
        {
            float d = angle - lastAngle;
            if (d > 3.14159265f) d -= 6.2831853f; else if (d < -3.14159265f) d += 6.2831853f;
            const float tps = m.blockSeconds > 1e-6 ? std::abs (d) / 6.2831853f / (float) m.blockSeconds : 0.0f; // витков в секунду
            turnsPerSec += (std::min (tps, 20.0f) - turnsPerSec) * (float) std::min (1.0, m.blockSeconds / 0.1);
        }
        lastAngle = angle; haveAngle = true;
    }

    // состояние «сейчас»: смесь А и Б по Morph, поверх — ручки
    void buildCurrent() noexcept
    {
        const float m = eff[kMorph];
        morphNow = m;
        const Patch& a = preset->a; const Patch& b = preset->b;
        const float* pa = &a.osc; const float* pb = &b.osc; float* pc = &cur.osc;
        const int count = (int) (sizeof (Patch) / sizeof (float));
        for (int i = 0; i < count; ++i) pc[i] = pa[i] + (pb[i] - pa[i]) * m;
        // длительности и частоты смешиваются по отношению, а не по разности — иначе середина перехода «проскакивает»
        auto geo = [m] (float x, float y) { return x * std::pow (std::max (1e-4f, y) / std::max (1e-4f, x), m); };
        cur.atk = geo (a.atk, b.atk); cur.dec = geo (a.dec, b.dec); cur.rel = geo (a.rel, b.rel); cur.fDec = geo (a.fDec, b.fDec);
        cur.rate = geo (a.rate, b.rate); cur.gSize = geo (a.gSize, b.gSize); cur.gDens = geo (a.gDens, b.gDens);
        cur.dDecay = geo (a.dDecay, b.dDecay); cur.bDecay = geo (a.bDecay, b.bDecay); cur.lfoRate = geo (a.lfoRate, b.lfoRate);
        cur.delayTime = geo (a.delayTime, b.delayTime);
        cur.oct = m < 0.5f ? a.oct : b.oct; cur.osc2Semi = m < 0.5f ? a.osc2Semi : b.osc2Semi; cur.fmRatio = m < 0.5f ? a.fmRatio : b.fmRatio;
        cur.retrig = m < 0.5f ? a.retrig : b.retrig; cur.seqAmt = m < 0.5f ? a.seqAmt : b.seqAmt;
        // ручки: стартовые значения ручек — состояние А, так что ручка — «значение в А», а переход добавляет разницу Б − А
        cur.reverb = detail::clamp01 (eff[kReverb] + (b.reverb - a.reverb) * m);
        cur.delay = detail::clamp01 (eff[kDelay] + (b.delay - a.delay) * m);
        cur.gate = detail::clamp01 (eff[kRhythm] + (b.gate - a.gate) * m);
        cur.drive = detail::clamp01 (eff[kDrive] + (b.drive - a.drive) * m);
        cur.chorus = detail::clamp01 (eff[kChorus] + (b.chorus - a.chorus) * m);
        cur.width = detail::clamp01 (eff[kWidth] + (b.width - a.width) * m);
        cur.cutoff = detail::clamp01 (eff[kCutoff] + (b.cutoff - a.cutoff) * m);
        cur.atk = knobTime (eff[kAttack], 0.001f, 4.0f) * (cur.atk / std::max (1e-4f, a.atk));
        cur.rel = knobTime (eff[kRelease], 0.02f, 8.0f) * (cur.rel / std::max (1e-4f, a.rel));
        tableNow = m < 0.5f ? preset->tableA : preset->tableB;
        tableMix = preset->tableA == preset->tableB ? 0.0f : m; // доля гранул из таблицы Б
    }

public:
    // ручки времени: 0..1 ↔ секунды по логарифму
    static float knobTime (float k, float lo, float hi) noexcept { return lo * std::pow (hi / lo, k); }
    static float timeKnob (float t, float lo, float hi) noexcept { return detail::clamp01 (std::log (std::max (lo, t) / lo) / std::log (hi / lo)); }

private:
    // шаги ритма: свои часы или угол на орбите; на границе шага — открыть звук, ударить, сдвинуть высоту
    void advanceSteps (int n) noexcept
    {
        float stepsPerSample;
        if (ctl.sync)
        {
            const float mult = cur.rate < 3.0f ? 1.0f : cur.rate < 7.0f ? 2.0f : 4.0f; // 16, 32 или 64 шага на виток
            stepsPerSample = turnsPerSec * 16.0f * mult / sr;
        }
        else stepsPerSample = cur.rate / sr;
        stepClock += (double) stepsPerSample * (double) n;
        if (stepClock > 1.6e7) stepClock -= 1.6e7; // кратно 16: рисунок не сбивается
        const int now = (int) std::floor (stepClock);
        if (now == step) return;
        step = now;
        const int idx = ((step % kSteps) + kSteps) % kSteps;
        // шаг звучит, если он есть в рисунке А или Б; чем ближе к Б, тем больше шагов Б и меньше шагов А
        static const float thr[kSteps] { 0.05f, 0.62f, 0.34f, 0.78f, 0.18f, 0.55f, 0.42f, 0.86f, 0.10f, 0.70f, 0.30f, 0.82f, 0.22f, 0.50f, 0.46f, 0.92f };
        const bool inA = (preset->patA >> idx) & 1u, inB = (preset->patB >> idx) & 1u;
        const float m = morphNow;
        const bool on = (inA && inB) || (inA && (1.0f - m) > thr[idx] * 0.9f) || (inB && m > thr[idx] * 0.9f);
        if (! on) return;
        const float stepSamples = stepsPerSample > 1e-9f ? 1.0f / stepsPerSample : sr;
        const float accent = idx % 4 == 0 ? 1.0f : idx % 2 == 0 ? 0.82f : 0.68f;
        for (auto& v : voices)
        {
            if (! v.active || v.stage >= 3) continue;
            v.gateLeft = std::max (32, (int) (stepSamples * std::min (0.98f, cur.gateLen)));
            v.gateAccent = accent;
            if (cur.seqAmt > 0.5f) v.seqOff = (float) preset->seq[(size_t) idx];
            if (cur.retrig > 0.5f) strike (v);
        }
    }

    void renderVoice (Voice& v, float* outL, float* outR, int n) noexcept
    {
        using namespace detail;
        const Patch& p = cur;
        const float dt = 1.0f / sr;
        // высота: скольжение, подтяжка, сдвиг шага, октава
        if (ctl.glide) v.pitch += (v.target - v.pitch) * std::min (1.0f, (float) n / (0.07f * sr)); else v.pitch = v.target;
        v.seqCur += (v.seqOff - v.seqCur) * std::min (1.0f, (float) n / (0.004f * sr));
        v.lfo += p.lfoRate * (float) n * dt; if (v.lfo >= 1.0f) v.lfo -= std::floor (v.lfo);
        const float lfo = std::sin (6.2831853f * v.lfo);
        const float note = v.pitch + bend + v.seqCur + p.oct * 12.0f + p.lfoPitch * lfo;
        const float hz = std::min (noteHz (note), sr * 0.45f);
        const float inc = hz * dt;
        const float det = p.detune;
        if (det < 0.002f) v.ph[1] = v.ph[2] = v.ph[0]; // без расстройки три генератора — как один: чистый тон ровной громкости
        const float incU[3] { inc * std::pow (2.0f, -det / 12.0f), inc, inc * std::pow (2.0f, det / 12.0f) };
        const float inc2 = std::min (0.45f, inc * std::pow (2.0f, p.osc2Semi / 12.0f));
        const float incSub = inc * 0.5f, incMod = incSub * p.fmRatio;
        // форма волны: доли пилы / прямоугольника / треугольника / синуса
        const float w = std::min (3.0f, std::max (0.0f, p.wave));
        const float wSaw = std::max (0.0f, 1.0f - w), wSq = std::max (0.0f, 1.0f - std::abs (w - 1.0f)),
                    wTri = std::max (0.0f, 1.0f - std::abs (w - 2.0f)), wSin = std::max (0.0f, w - 2.0f);
        // фильтр
        const float key = (note - 60.0f) / 12.0f * p.keyTrack;
        const float fDecK = std::exp (-(float) n / (std::max (0.005f, p.fDec) * sr));
        const float cutN = clamp01 (p.cutoff + p.fEnv * v.fenv * 0.6f + p.lfoCut * lfo * 0.25f);
        const float cutHz = std::min (sr * 0.45f, 30.0f * std::pow (2.0f, cutN * 9.3f + key));
        const float g = std::tan (3.14159265f * cutHz / sr), kq = 2.0f - 1.9f * clamp01 (p.reso);
        const float ft = std::min (2.0f, std::max (0.0f, p.fType));
        const float mLp = std::max (0.0f, 1.0f - ft), mBp = std::max (0.0f, 1.0f - std::abs (ft - 1.0f)), mHp = std::max (0.0f, ft - 1.0f);
        // огибающая
        const float aK = 1.0f / (std::max (0.0005f, p.atk) * sr);
        const float dK = 1.0f - std::exp (-1.0f / (std::max (0.005f, p.dec) * sr));
        const float rK = 1.0f - std::exp (-1.0f / (std::max (0.005f, p.rel) * sr * 0.35f));
        // ритм
        const float gateDepth = clamp01 (p.gate);
        const float gUp = 1.0f - std::exp (-1.0f / (0.002f * sr)), gDown = 1.0f - std::exp (-1.0f / ((0.004f + 0.05f * (1.0f - p.gateLen)) * sr));
        // щипок
        const int strLen = (int) v.string.size();
        // длина струны — период ноты минус задержка фильтра в петле (иначе струна звучит ниже ноты, чем выше нота и
        // глуше струна — тем заметнее: до трети полутона)
        const float strLpK = 0.15f + 0.8f * (1.0f - clamp01 (p.damp));
        const float wStr = 6.2831853f * std::max (20.0f, hz) / sr, lpA = 1.0f - strLpK;
        const float lpDelay = std::atan2 (lpA * std::sin (wStr), 1.0f - lpA * std::cos (wStr)) / wStr;
        const float strDelay = std::min ((float) (strLen - 4), std::max (2.0f, sr / std::max (20.0f, hz) - lpDelay));
        const float strFb = std::exp (-6.9f / (std::max (0.05f, p.bDecay) * std::max (20.0f, hz))); // затухание за период
        // колокол
        static const float harm[4] { 1.0f, 2.0f, 3.0f, 4.0f }, bellR[4] { 1.0f, 2.76f, 5.40f, 8.93f };
        float bellInc[4], bellDec[4];
        for (int i = 0; i < 4; ++i)
        {
            bellInc[i] = std::min (0.45f, inc * mix (harm[i], bellR[i], clamp01 (p.inharm)));
            bellDec[i] = std::exp (-1.0f / (std::max (0.03f, p.bDecay) / (1.0f + (float) i * (0.6f + 2.5f * p.damp)) * sr));
        }
        // удар
        const float drumHz = noteHz (note + p.dTune);
        const float drumNoiseK = std::exp (-1.0f / (std::max (0.004f, p.dDecay * 0.45f) * sr));
        const float drumHpK = 0.02f + 0.9f * clamp01 (p.dTone);
        // гранулы
        const float grainRate = std::pow (2.0f, (note - kTableNote) / 12.0f) * (48000.0f / sr);
        const float grainEvery = sr / std::max (0.5f, p.gDens);
        const float grainLen = std::max (0.01f, p.gSize) * sr;
        const bool useGrain = p.grain > 0.001f && tables != nullptr;
        const float drive = 1.0f + 10.0f * p.drive * p.drive, driveNorm = 1.0f / fastTanh (drive * 0.7f) * 0.7f;
        const float panL = std::sqrt (0.5f * (1.0f - v.pan * p.width)), panR = std::sqrt (0.5f * (1.0f + v.pan * p.width));
        const float ampLfo = 1.0f - p.lfoAmp * (0.5f - 0.5f * lfo);
        const float lvl = p.level * (0.35f + 0.65f * v.vel) * preset->trim;

        for (int i = 0; i < n; ++i)
        {
            float s = 0;
            if (p.osc > 0.001f)
            {
                float o = 0;
                for (int u = 0; u < 3; ++u)
                {
                    float& ph = v.ph[u];
                    ph += incU[u]; if (ph >= 1.0f) ph -= 1.0f;
                    float x = 0;
                    if (wSaw > 0) x += wSaw * (2.0f * ph - 1.0f - polyBlep (ph, incU[u]));
                    if (wSq > 0)
                    {
                        float t2 = ph + (1.0f - p.pw); if (t2 >= 1.0f) t2 -= 1.0f;
                        x += wSq * ((ph < p.pw ? 1.0f : -1.0f) + polyBlep (ph, incU[u]) - polyBlep (t2, incU[u]) - (2.0f * p.pw - 1.0f)); // без постоянной составляющей
                    }
                    if (wTri > 0) x += wTri * (4.0f * std::abs (ph - 0.5f) - 1.0f);
                    if (wSin > 0) x += wSin * std::sin (6.2831853f * ph);
                    o += x;
                }
                s += o * 0.42f * p.osc;
                if (p.osc2 > 0.001f)
                {
                    v.ph2 += inc2; if (v.ph2 >= 1.0f) v.ph2 -= 1.0f;
                    s += p.osc * p.osc2 * 0.6f * ((1.0f - wSin) * (2.0f * v.ph2 - 1.0f - polyBlep (v.ph2, inc2)) + wSin * std::sin (6.2831853f * v.ph2));
                }
            }
            if (p.sub > 0.001f)
            {
                v.phSub += incSub; if (v.phSub >= 1.0f) v.phSub -= 1.0f;
                v.phMod += incMod; if (v.phMod >= 1.0f) v.phMod -= std::floor (v.phMod);
                s += p.sub * std::sin (6.2831853f * v.phSub + p.fm * 4.0f * (0.3f + 0.7f * v.fenv) * std::sin (6.2831853f * v.phMod));
            }
            if (p.noise > 0.001f) s += p.noise * v.rng.bi() * 0.7f;
            if (useGrain)
            {
                v.grainClock -= 1.0f;
                if (v.grainClock <= 0.0f)
                {
                    v.grainClock += grainEvery * (0.6f + 0.8f * v.rng.next());
                    for (auto& gr : v.grains)
                        if (gr.ph >= 1.0f)
                        {
                            gr.ph = 0; gr.dph = 1.0f / (grainLen * (0.7f + 0.6f * v.rng.next()));
                            gr.inc = grainRate * std::pow (2.0f, p.gSpread * v.rng.bi() / 12.0f);
                            float pos = p.gPos + p.gJit * v.rng.bi() * 0.5f; pos -= std::floor (pos);
                            gr.pos = pos * (float) kTableSize;
                            gr.table = v.rng.next() < tableMix ? preset->tableB : preset->tableA;
                            break;
                        }
                }
                float gs = 0;
                for (auto& gr : v.grains)
                {
                    if (gr.ph >= 1.0f) continue;
                    const int ip = (int) gr.pos; const float fr = gr.pos - (float) ip;
                    const auto& tb = tables->t[(size_t) gr.table];
                    const float a0 = tb[(size_t) (ip & (kTableSize - 1))], a1 = tb[(size_t) ((ip + 1) & (kTableSize - 1))];
                    const float win = 0.5f - 0.5f * std::cos (6.2831853f * gr.ph);
                    gs += (a0 + (a1 - a0) * fr) * win;
                    gr.pos += gr.inc; if (gr.pos >= (float) kTableSize) gr.pos -= (float) kTableSize;
                    gr.ph += gr.dph;
                }
                s += gs * p.grain * 1.1f;
            }
            if (p.pluck > 0.001f || v.strBurst > 0.001f)
            {
                const float rp = ringPos (v.strPos, strDelay, strLen);
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const float d0 = v.string[(size_t) i0], d1 = v.string[(size_t) ((i0 + 1) % strLen)];
                float y = d0 + (d1 - d0) * fr;
                float in = 0;
                if (v.strBurst > 0.001f) { in = v.rng.bi() * v.strBurst; v.strBurst -= inc * 1.0f; if (v.strBurst < 0) v.strBurst = 0; }
                v.strLp += strLpK * (y - v.strLp);
                v.string[(size_t) v.strPos] = in + v.strLp * strFb;
                if (++v.strPos >= strLen) v.strPos = 0;
                s += y * p.pluck * 0.9f;
            }
            if (p.bell > 0.001f)
            {
                float bsum = 0;
                for (int k = 0; k < 4; ++k)
                {
                    v.bellPh[k] += bellInc[k]; if (v.bellPh[k] >= 1.0f) v.bellPh[k] -= 1.0f;
                    bsum += std::sin (6.2831853f * v.bellPh[k]) * v.bellAmp[k] / (1.0f + (float) k * 0.7f);
                    v.bellAmp[k] *= bellDec[k];
                }
                s += bsum * p.bell * 0.5f;
            }
            if (p.drum > 0.001f && v.drumT < 20.0f)
            {
                const float e = std::exp (-v.drumT / std::max (0.01f, p.dDecay));
                const float f = drumHz * (1.0f + p.dSweep * std::exp (-v.drumT / std::max (0.004f, p.dDecay * 0.22f)));
                v.drumPh += std::min (0.45f, f * dt); if (v.drumPh >= 1.0f) v.drumPh -= 1.0f;
                const float nz = v.rng.bi() * v.drumNoise;
                v.drumHp += drumHpK * (nz - v.drumHp);
                const float nOut = mix (v.drumHp, nz - v.drumHp, clamp01 (p.dTone));
                s += p.drum * (std::sin (6.2831853f * v.drumPh) * e * (1.0f - p.dNoise) + nOut * p.dNoise * 1.4f);
                v.drumNoise *= drumNoiseK; v.drumT += dt;
            }
            // фильтр
            float lp, bp, hp;
            v.flt.tick (s, g, kq, lp, bp, hp);
            s = lp * mLp + bp * mBp + hp * mHp;
            // огибающая громкости
            switch (v.stage)
            {
                case 0: v.env += aK; if (v.env >= 1.0f) { v.env = 1.0f; v.stage = 1; } break;
                case 1: v.env += (p.sus - v.env) * dK; if (v.env - p.sus < 0.001f) v.stage = 2; break;
                case 2: v.env += (p.sus - v.env) * dK; break;
                case 3: v.env -= v.env * rK; if (v.env < 0.0005f) { v.env = 0; v.stage = 4; } break;
                default: break;
            }
            // ритм: звук открыт, пока идёт шаг
            if (v.gateLeft > 0) { --v.gateLeft; v.gateEnv += (v.gateAccent - v.gateEnv) * gUp; }
            else v.gateEnv -= v.gateEnv * gDown;
            const float gate = 1.0f - gateDepth + gateDepth * v.gateEnv;
            s *= v.env * gate * ampLfo * lvl;
            if (p.drive > 0.002f) s = fastTanh (s * drive) * driveNorm;
            outL[i] += s * panL; outR[i] += s * panR;
        }
        v.fenv *= fDecK;
        if (v.stage == 4) v.active = false;
    }

    // false — внутри невозможное значение: всё состояние надо очистить
    bool effects (float* l, float* r, int n) noexcept
    {
        using namespace detail;
        const Patch& p = cur;
        const int dlen = (int) delayL.size(), clen = (int) chorL.size();
        const float dTarget = std::min ((float) (dlen - 4), std::max (64.0f, p.delayTime * sr));
        const float dFb = 0.25f + 0.5f * p.delay, dMix = p.delay * 0.6f;
        const float chMix = p.chorus * 0.6f;
        const float rvMix = p.reverb * 0.55f, rvFb = 0.72f + 0.25f * clamp01 (p.revSize), rvDamp = 0.25f + 0.3f * (1.0f - clamp01 (p.revSize));
        const float gK = 1.0f - std::exp (-1.0f / (0.02f * sr));
        bool sane = true;
        for (int i = 0; i < n; ++i)
        {
            // постоянную составляющую — долой: реверберация и задержка её многократно усиливают
            dcL += 0.0026f * (l[i] - dcL); dcR += 0.0026f * (r[i] - dcR);
            float xl = l[i] - dcL, xr = r[i] - dcR;
            // хорус: две плавающие задержки
            chorL[(size_t) chorPos] = xl; chorR[(size_t) chorPos] = xr;
            if (chMix > 0.001f)
            {
                chorPh += 0.55f / sr; if (chorPh >= 1.0f) chorPh -= 1.0f;
                const float d1 = (0.011f + 0.004f * std::sin (6.2831853f * chorPh)) * sr, d2 = (0.014f + 0.005f * std::sin (6.2831853f * chorPh + 2.1f)) * sr;
                auto tap = [&] (const std::vector<float>& b, float d)
                {
                    const float rp = ringPos (chorPos, d, clen);
                    const int i0 = (int) rp; const float fr = rp - (float) i0;
                    return b[(size_t) i0] + (b[(size_t) ((i0 + 1) % clen)] - b[(size_t) i0]) * fr;
                };
                xl += chMix * (tap (chorL, d1) - xl * 0.3f); xr += chMix * (tap (chorR, d2) - xr * 0.3f);
            }
            if (++chorPos >= clen) chorPos = 0;
            // задержка: перекрёстная, время меняется плавно
            delaySmooth += (dTarget - delaySmooth) * 0.0006f;
            const float rp = ringPos (delayPos, delaySmooth, dlen);
            const int i0 = (int) rp; const float fr = rp - (float) i0; const int i1 = (i0 + 1) % dlen;
            const float dl = delayL[(size_t) i0] + (delayL[(size_t) i1] - delayL[(size_t) i0]) * fr;
            const float dr = delayR[(size_t) i0] + (delayR[(size_t) i1] - delayR[(size_t) i0]) * fr;
            delayL[(size_t) delayPos] = xl + dr * dFb; delayR[(size_t) delayPos] = xr + dl * dFb;
            if (++delayPos >= dlen) delayPos = 0;
            xl += dl * dMix; xr += dr * dMix;
            // реверберация: восемь гребёнок и четыре рассеивателя
            if (rvMix > 0.001f || revTail > 1e-5f)
            {
                const float in = (xl + xr) * 0.25f;
                float wl = 0, wr = 0;
                for (int c = 0; c < 8; ++c)
                {
                    auto& buf = comb[c]; int& pos = combPos[c];
                    const float y = buf[(size_t) pos];
                    combLp[c] += (1.0f - rvDamp) * (y - combLp[c]);
                    buf[(size_t) pos] = in + combLp[c] * rvFb;
                    if (++pos >= combLen[c]) pos = 0;
                    if (c & 1) wr += y; else wl += y;
                }
                for (int a = 0; a < 4; ++a)
                {
                    auto& buf = ap[a]; int& pos = apPos[a];
                    float& x = (a & 1) ? wr : wl;
                    const float bo = buf[(size_t) pos], y = bo - 0.5f * x;
                    buf[(size_t) pos] = x + 0.5f * y;
                    if (++pos >= apLen[a]) pos = 0;
                    x = y;
                }
                revTail = 0.999f * revTail + 0.001f * (std::abs (wl) + std::abs (wr));
                xl += wl * rvMix * 0.5f; xr += wr * rvMix * 0.5f;
            }
            // ширина и выход
            sane = sane && std::abs (xl) + std::abs (xr) < 1.0e4f; // с NaN сравнение ложно
            const float mid = 0.5f * (xl + xr), side = 0.5f * (xl - xr) * (0.4f + 1.4f * p.width);
            outGain += (gainTarget - outGain) * gK;
            l[i] = fastTanh ((mid + side) * outGain * 0.9f) * 1.1f;
            r[i] = fastTanh ((mid - side) * outGain * 0.9f) * 1.1f;
        }
        return sane;
    }

    float sr = 0;
    const detail::Tables* tables = nullptr;
    const Preset* preset = nullptr;
    std::atomic<const Preset*> pendingPreset { nullptr };
    Controls ctl;
    Patch cur;
    std::array<float, kKnobs> eff {};
    std::array<std::atomic<float>, kKnobs> shown {};
    float src[kSources] { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
    float lo[4] {}, hi[4] {};
    bool haveRange = false, haveAngle = false;
    float lastAngle = 0, turnsPerSec = 0;
    float morphNow = 0, tableMix = 0; int tableNow = 0;
    double stepClock = 0; int step = -1;
    float bend = 0, gainTarget = 1, outGain = 0;
    float bendIn = 0; // подтяжка, как её прислал движок нот (bend — та, что звучит)
    float strikeGain = 1; int sinceNoteOn = 1 << 28; // сила удара следующей ноты и сэмплов с прошлой ноты
    int lastNote = -1; std::uint32_t ageCounter = 0;
    std::array<Voice, kVoices> voices;
    std::vector<float> delayL, delayR, chorL, chorR;
    int delayPos = 0, chorPos = 0; float delaySmooth = 4000, chorPh = 0;
    std::array<std::vector<float>, 8> comb; int combLen[8] {}, combPos[8] {}; float combLp[8] {};
    std::array<std::vector<float>, 4> ap; int apLen[4] {}, apPos[4] {};
    float revTail = 0, dcL = 0, dcR = 0;
};
} // namespace orbit
