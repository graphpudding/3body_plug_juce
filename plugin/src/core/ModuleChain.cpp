#include "ModuleChain.h"

#include <algorithm>

namespace tb {

const char* moduleTypeName (ModuleType t)
{
    switch (t)
    {
        case ModuleType::Resonator:  return "Resonator";
        case ModuleType::Shift:      return "Shift";
        case ModuleType::Freeze:     return "Freeze";
        case ModuleType::Modulation: return "Modulation";
        case ModuleType::Bend:       return "Bend";
        default:                     return "?";
    }
}

bool moduleTypeImplemented (ModuleType t)
{
    return t == ModuleType::Resonator || t == ModuleType::Shift || t == ModuleType::Bend;
}

// ── Resonator ────────────────────────────────────────────────────────────────

void ResonatorModule::update (const ModuleSettings& s, const ModuleContext& ctx)
{
    PadParams p;
    p.decaySeconds = s.decay;
    p.brightness = s.brightness;
    p.focus = s.focus;
    p.attackSeconds = s.attack;
    p.releaseSeconds = s.release;
    p.glideRange = ctx.glideRange;
    p.mode = ctx.mode;
    engine.setParams (p);
    engine.update (ctx.targets, ctx.numTargets);
}

void ResonatorModule::prepare (double sr)
{
    sampleRate = sr;
    engine.prepare (sr);
    envCoef = std::exp (-1.0 / (0.3 * sr));  // окно измерения уровня ~300 мс
    gainCoef = std::exp (-1.0 / (0.5 * sr)); // усиление меняется плавно, ~500 мс
    reset();
}

void ResonatorModule::process (const float* inL, const float* inR, float* outL, float* outR, int n)
{
    float mono[ModuleChain::kMaxChunk];
    for (int i = 0; i < n; ++i)
    {
        mono[i] = 0.5f * (inL[i] + inR[i]);
        outL[i] = outR[i] = 0.0f;
    }
    engine.process (mono, outL, outR, n);

    // AGC: уровень резонатора сильно зависит от того, попадают ли обертоны входа
    // в ноты колец (от −36 до +25 дБ). Подтягиваем мокрый к уровню входа.
    // На тишине входа усиление замораживается — хвосты доигрывают как есть.
    constexpr double kMaxBoost = 7.943;   // +18 дБ
    constexpr double kMinGain = 0.0316;   // −30 дБ
    constexpr double kGate = 1e-4;        // ниже — вход считается тишиной
    for (int i = 0; i < n; ++i)
    {
        const double x2 = (double) mono[i] * mono[i];
        const double y2 = 0.5 * ((double) outL[i] * outL[i] + (double) outR[i] * outR[i]);
        inEnv = x2 + (inEnv - x2) * envCoef;
        outEnv = y2 + (outEnv - y2) * envCoef;
        if (inEnv > kGate * kGate && outEnv > 1e-14)
        {
            const double target = std::clamp (std::sqrt (inEnv / outEnv), kMinGain, kMaxBoost);
            agcGain = target + (agcGain - target) * gainCoef;
        }
        outL[i] = (float) (outL[i] * agcGain);
        outR[i] = (float) (outR[i] * agcGain);
    }
}

// ── цепочка ──────────────────────────────────────────────────────────────────

Module* ModuleChain::Slot::module (ModuleType t)
{
    switch (t)
    {
        case ModuleType::Resonator: return &resonator;
        case ModuleType::Shift:     return &shift;
        case ModuleType::Bend:      return &bend;
        default:                    return nullptr; // ещё не реализован — слот молчит
    }
}

void ModuleChain::prepare (double sampleRate)
{
    sr = sampleRate;
    for (auto& s : slots)
    {
        s.resonator.prepare (sr);
        s.shift.prepare (sr);
        s.bend.prepare (sr);
    }
}

void ModuleChain::reset()
{
    for (auto& s : slots)
    {
        s.resonator.reset();
        s.shift.reset();
        s.bend.reset();
    }
}

void ModuleChain::setSettings (int body, const ModuleSettings& s)
{
    if (body < 0 || body >= kMaxBodies) return;
    auto& slot = slots[body];
    if (s.type != settings[body].type)
    {
        // старый модуль отпускаем (хвост обрывается — смена типа редкая), новый — с нуля
        if (auto* m = slot.module (s.type)) m->reset();
        slot.activeType = s.type;
    }
    settings[body] = s;
}

void ModuleChain::releaseAll()
{
    for (auto& s : slots)
        if (auto* m = s.module (s.activeType))
            m->releaseAll();
}

void ModuleChain::buildOrder (const BodySystem& sys)
{
    orderCount = 0;
    for (int i = 0; i < sys.count; ++i)
        if (sys[i].role == Role::Extractor)
            order[orderCount++] = i;
    std::stable_sort (order, order + orderCount, [this] (int a, int b) { return orderKey[a] < orderKey[b]; });
}

int ModuleChain::resolvedSource (const BodySystem& sys, int body) const
{
    const int src = settings[body].source;
    if (src < 0 || src >= sys.count || src == body || sys[src].role != Role::Extractor)
        return kSourceInput;
    // источник должен стоять выше по цепочке
    const auto before = [&] (int a, int b) { return orderKey[a] < orderKey[b] || (orderKey[a] == orderKey[b] && a < b); };
    return before (src, body) ? src : kSourceInput;
}

void ModuleChain::process (const BodySystem& sys, const MusicFrame& frame, const MusicParams& mp, double glideRange,
                           const float* inL, const float* inR, float* wetL, float* wetR, int n)
{
    buildOrder (sys);
    anySolo = false;
    for (int k = 0; k < orderCount; ++k)
        anySolo = anySolo || settings[order[k]].solo;
    for (int i = 0; i < n; ++i) wetL[i] = wetR[i] = 0.0f;
    for (auto& s : slots) s.processed = false;

    for (int k = 0; k < orderCount; ++k)
    {
        const int body = order[k];
        auto& slot = slots[body];
        const auto& st = settings[body];
        Module* m = slot.module (st.type);

        // голоса этого извлекателя — непрерывный кусок кадра (computeMusic идёт по телам)
        int first = 0, count = 0;
        for (int t = 0; t < frame.numTargets; ++t)
            if ((int) (frame.targets[t].key / 32) == body) { if (count == 0) first = t; ++count; }

        ModuleContext ctx;
        ctx.targets = count > 0 ? frame.targets + first : nullptr;
        ctx.numTargets = count;
        ctx.mode = mp.mode;
        ctx.glideRange = glideRange;
        ctx.root = mp.root;
        ctx.position = sys[body].position;
        ctx.velocity = sys[body].velocity;
        ctx.fieldRadius = mp.fieldRadius;
        for (int c = 0; c < sys.count; ++c)
            if (c != body && sys[c].role == Role::Carrier)
                ctx.carrierDistance = std::min (ctx.carrierDistance, (sys[c].position - sys[body].position).length());

        if (m == nullptr)
        {
            for (int i = 0; i < n; ++i) slot.outL[i] = slot.outR[i] = 0.0f;
            slot.processed = true;
            continue;
        }

        const int src = resolvedSource (sys, body);
        const float* sl = inL;
        const float* sr2 = inR;
        if (src != kSourceInput && slots[src].processed)
        {
            sl = slots[src].outL;
            sr2 = slots[src].outR;
        }

        m->update (st, ctx);
        m->process (sl, sr2, slot.outL, slot.outR, n);
        const float vol = volumeGain (st.volumeDb);
        for (int i = 0; i < n; ++i) { slot.outL[i] *= vol; slot.outR[i] *= vol; }
        slot.processed = true;

        // Solo: слышны только соло-модули (даже если To output снят); иначе — To output без Mute
        const bool audible = anySolo ? st.solo : (st.toOutput && ! st.mute);
        if (audible)
            for (int i = 0; i < n; ++i) { wetL[i] += slot.outL[i]; wetR[i] += slot.outR[i]; }
    }

    // не-извлекатели: голоса их модулей (если тело сменило роль) отпускаются
    for (int i = 0; i < sys.count; ++i)
        if (sys[i].role != Role::Extractor)
            if (auto* m = slots[i].module (slots[i].activeType))
                if (m->isSounding())
                {
                    ModuleContext empty;
                    empty.mode = mp.mode;
                    empty.root = mp.root;
                    m->update (settings[i], empty);
                    float zl[kMaxChunk], zr[kMaxChunk], ol[kMaxChunk], orr[kMaxChunk];
                    for (int j = 0; j < n; ++j) zl[j] = zr[j] = 0.0f;
                    m->process (zl, zr, ol, orr, n); // хвост доигрывает, но вход уже не нужен
                    const float vol = anySolo ? 0.0f : volumeGain (settings[i].volumeDb);
                    for (int j = 0; j < n; ++j) { wetL[j] += ol[j] * vol; wetR[j] += orr[j] * vol; }
                }
}

int ModuleChain::activeVoices() const
{
    int v = 0;
    for (const auto& s : slots)
        if (const auto* m = s.module (s.activeType))
            v += m->activeVoices();
    return v;
}

double ModuleChain::tailSeconds() const
{
    double t = 0;
    for (int i = 0; i < kMaxBodies; ++i)
        if (const auto* m = slots[i].module (settings[i].type))
            t = std::max (t, m->tailSeconds (settings[i]));
    return t;
}

} // namespace tb
