#pragma once

// Модуль обработки на одного извлекателя. У каждого извлекателя свой модуль
// (Resonator / Shift / Freeze / Modulation), свой источник звука (вход дорожки
// или выход модуля выше по цепочке) и свои настройки.

#include "Music.h"

namespace tb {

enum class ModuleType : int { Resonator = 0, Shift = 1, Freeze = 2, Modulation = 3, Bend = 4, NumTypes };
constexpr int kNumModuleTypes = (int) ModuleType::NumTypes;
constexpr int kSourceInput = -1; // источник — вход дорожки
constexpr float kVolumeMinDb = -60.0f; // низ ползунка громкости = полная тишина
constexpr float kVolumeMaxDb = 24.0f;

inline float volumeGain (float db) { return db <= kVolumeMinDb ? 0.0f : std::pow (10.0f, db / 20.0f); }

const char* moduleTypeName (ModuleType t);
bool moduleTypeImplemented (ModuleType t);

// Настройки модуля одного извлекателя (POD — передаётся в аудиопоток командой).
struct ModuleSettings
{
    ModuleType type = ModuleType::Shift;
    int   source = kSourceInput; // kSourceInput или индекс тела-извлекателя выше по цепочке
    float volumeDb = 0.0f;       // громкость выхода модуля, дБ; ≤ kVolumeMinDb — тишина
    bool  toOutput = true;       // звучит сам или только подаёт сигнал дальше
    bool  solo = false;          // слышно только соло-модули (мокрые, без сухого)
    bool  mute = false;          // не звучит на выходе (в цепочку сигнал подаёт)

    // огибающая голосов (Resonator, Shift)
    float attack = 0.5f;         // с
    float release = 2.5f;        // с

    // Resonator
    float decay = 4.0f;          // T60, с
    float brightness = 0.5f;     // 0…1
    float focus = 0.0f;          // 0 = Color (окрашивает вход), 1 = Ring (поёт своими нотами)

    // Shift
    float grainMs = 90.0f;       // длина зерна, мс (короче — чётче атаки, длиннее — глаже)
    float spread = 0.5f;         // стерео-ширина 0…1
    float rangeOct = 1.0f;       // диапазон смещений, октав (1…4): дальние кольца сворачиваются

    // Bend (Grain — общий с Shift)
    float bendAmount = 2.0f;     // полутона при полном натяжении (у носителя), −12…+12
    float bendCurve = 0.3f;      // 0 — линейно от границы поля, 1 — тянет только у носителя
    float bendResponse = 0.15f;  // инерция струны, с (отпускается в 1.6 раза медленнее)
    float vibDepth = 0.25f;      // глубина вибрато при полном натяжении, полутона
    float vibRate = 5.5f;        // частота вибрато, Гц
};

// Что модуль знает о своём извлекателе на этом control-тике.
struct ModuleContext
{
    const VoiceTarget* targets = nullptr; // голоса этого извлекателя
    int numTargets = 0;
    NoteMode mode = NoteMode::Quantized;
    double glideRange = 12;
    int root = 48;
    Vec3 position, velocity;
    double fieldRadius = 40;
    double carrierDistance = 1e9; // до ближайшего носителя
};

class Module
{
public:
    virtual ~Module() = default;
    virtual void prepare (double sampleRate) = 0;
    virtual void reset() = 0;
    // Раз в control-тик (32 сэмпла): настройки + положение тела.
    virtual void update (const ModuleSettings& s, const ModuleContext& ctx) = 0;
    // Стерео вход → стерео выход (выход перезаписывается).
    virtual void process (const float* inL, const float* inR, float* outL, float* outR, int n) = 0;
    // Все голоса в релиз (пересборка системы).
    virtual void releaseAll() {}
    virtual int activeVoices() const { return 0; }
    // Ещё что-то звучит (в том числе хвосты в релизе).
    virtual bool isSounding() const { return activeVoices() > 0; }
    // Сколько звук звучит после того, как вход стих.
    virtual double tailSeconds (const ModuleSettings&) const { return 0; }
};

} // namespace tb
