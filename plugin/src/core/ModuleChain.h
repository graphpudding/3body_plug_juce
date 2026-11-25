#pragma once

// Цепочка модулей: у каждого тела-извлекателя свой слот с модулем. Слоты
// обрабатываются в порядке цепочки; источник слота — вход дорожки или выход
// слота выше по цепочке (поэтому петель не бывает). Выходы слотов с toOutput
// суммируются в мокрый сигнал.

#include "Module.h"
#include "PadEngine.h"
#include "ShiftModule.h"
#include "BendModule.h"

namespace tb {

// Резонатор как модуль: вход (моно-сумма) возбуждает банк резонаторов на нотах колец.
class ResonatorModule : public Module
{
public:
    void prepare (double sr) override;
    void reset() override { engine.reset(); inEnv = outEnv = 0; agcGain = 1; }
    void update (const ModuleSettings& s, const ModuleContext& ctx) override;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) override;
    void releaseAll() override { engine.releaseAll(); }
    int activeVoices() const override { return engine.activeVoices(); }
    bool isSounding() const override { return engine.anyVoice(); }
    double tailSeconds (const ModuleSettings& s) const override { return (double) s.decay * s.focus + (double) s.release; }

private:
    PadEngine engine;
    // Автовыравнивание: мокрый подтягивается к уровню входа (подъём ≤ +18 дБ).
    double inEnv = 0, outEnv = 0, agcGain = 1, envCoef = 0, gainCoef = 0;
    double sampleRate = 48000;
};

class ModuleChain
{
public:
    static constexpr int kMaxChunk = 32;

    void prepare (double sampleRate);
    void reset();

    // Порядок цепочки: order[i] — ключ сортировки тела i (меньше — раньше).
    void setOrder (int body, int key) { if (body >= 0 && body < kMaxBodies) orderKey[body] = key; }
    void setSettings (int body, const ModuleSettings& s);
    const ModuleSettings& getSettings (int body) const { return settings[body]; }

    void releaseAll();

    // Один control-тик: голоса из frame, положения из sys, вход in → мокрый выход wet.
    // n ≤ kMaxChunk. wetL/wetR перезаписываются.
    void process (const BodySystem& sys, const MusicFrame& frame, const MusicParams& mp, double glideRange,
                  const float* inL, const float* inR, float* wetL, float* wetR, int n);

    int activeVoices() const;
    double tailSeconds() const;
    // Был ли на последнем тике хоть один соло-модуль (тогда на выход — только мокрый).
    bool soloActive() const { return anySolo; }

    // Фактический источник слота после проверки (для тестов и UI): kSourceInput,
    // если источник не извлекатель или не выше по цепочке.
    int resolvedSource (const BodySystem& sys, int body) const;

private:
    struct Slot
    {
        ResonatorModule resonator;
        ShiftModule shift;
        BendModule bend;
        ModuleType activeType = ModuleType::Shift;
        float outL[kMaxChunk] {}, outR[kMaxChunk] {};
        bool processed = false;

        Module* module (ModuleType t);
        const Module* module (ModuleType t) const { return const_cast<Slot*> (this)->module (t); }
    };

    void buildOrder (const BodySystem& sys);

    Slot slots[kMaxBodies];
    ModuleSettings settings[kMaxBodies];
    int orderKey[kMaxBodies] {};
    int order[kMaxBodies] {};
    int orderCount = 0;
    double sr = 48000;
    bool anySolo = false;

public:
    ModuleChain() { for (int i = 0; i < kMaxBodies; ++i) orderKey[i] = i; }
};

} // namespace tb
