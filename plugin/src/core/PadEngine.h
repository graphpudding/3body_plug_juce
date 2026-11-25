#pragma once

// Движок пэда: голоса из MusicFrame → звук. Сейчас один движок — Resonator:
// на голос банк резонансных полосовых фильтров (TPT SVF, Simper) на основной
// тон и гармоники; вход их возбуждает. Без входа — тишина.
//
// Голоса живут по ключу (извлекатель × источник). Новый ключ → голос с атакой;
// пропавший ключ → релиз (хвост доигрывает). В quantized при смене ноты и в
// glide при уходе дальше glideRange старый голос уходит в релиз, новый
// вступает — кроссфейд вместо щелчка.

#include "Music.h"

namespace tb {

struct PadParams
{
    double decaySeconds = 4;   // T60 резонаторов
    double brightness = 0.5;   // 0 = почти только основной тон, 1 = ровные гармоники
    double attackSeconds = 0.5;
    double releaseSeconds = 2.5;
    double glideRange = 12;    // полутонов, для Glide
    // Focus: 0 = Color (низкая добротность — вход окрашивается аккордом, тембр
    // сохраняется), 1 = Ring (высокая добротность от Decay — резонатор поёт сам).
    double focus = 1.0;
    NoteMode mode = NoteMode::Quantized;
};

class PadEngine
{
public:
    static constexpr int kMaxVoices = 16; // на одного извлекателя: до ~5 полей + хвосты
    static constexpr int kPartials = 4;

    void prepare (double sampleRate);
    void reset();

    void setParams (const PadParams& p);

    // Обновить набор голосов (раз в control-тик).
    void update (const VoiceTarget* targets, int numTargets);
    void update (const MusicFrame& frame) { update (frame.targets, frame.numTargets); }

    // Обработать n сэмплов: моно-возбуждение (in) → стерео выход (добавляется в outL/outR).
    void process (const float* in, float* outL, float* outR, int n);

    // Все голоса — в релиз (пересборка системы): хвосты доигрывают, новые вступают.
    void releaseAll();

    int activeVoices() const;
    bool anyVoice() const; // включая доигрывающие хвосты

private:
    struct Partial
    {
        double ic1 = 0, ic2 = 0;   // состояние SVF
        double a1 = 0, a2 = 0, a3 = 0, k = 1;
        double gain = 0;           // вес гармоники × нормировка
        bool   on = false;
    };

    struct Voice
    {
        bool used = false;
        bool releasing = false;
        std::uint32_t key = 0;
        float startNote = 0;      // нота, с которой голос стартовал
        int   note = 0;           // текущая целая нота (quantized)
        double pitchTarget = 0, pitch = 0;
        double panTarget = 0, pan = 0;
        double env = 0;
        double age = 0;           // для выбора жертвы
        Partial partials[kPartials];
        int coefCountdown = 0;
        bool coefDirty = false;   // параметры decay/brightness поменялись
    };

    Voice* findVoice (std::uint32_t key);
    Voice* allocVoice();
    void startVoice (Voice& v, const VoiceTarget& t);
    void updateCoefficients (Voice& v);

    Voice voices[kMaxVoices];
    PadParams params;
    double sr = 48000;
    double attackCoef = 0, releaseCoef = 0, glideCoef16 = 0, panCoef = 0;
    double harmonicWeights[kPartials] {};
};

} // namespace tb
