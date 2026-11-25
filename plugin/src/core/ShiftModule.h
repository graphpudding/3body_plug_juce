#pragma once

// Shift: гранулярный сдвиг высоты источника. Своих тонов не добавляет — звучит
// сам вход, сдвинутый на интервал. Кольцо задаёт смещение по ступеням лада от
// исходной высоты (внутреннее кольцо = 0, унисон), пустота — без сдвига.
//
// Каждый голос — классический pitch shifter на линии задержки: два отвода с
// пилообразно меняющейся задержкой (длина зерна) и окнами sin², сдвинутые на
// полпериода, — их сумма даёт непрерывный сдвинутый сигнал.

#include "Module.h"
#include <vector>

namespace tb {

class ShiftModule : public Module
{
public:
    static constexpr int kMaxVoices = 8;

    void prepare (double sampleRate) override;
    void reset() override;
    void update (const ModuleSettings& s, const ModuleContext& ctx) override;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) override;
    void releaseAll() override;
    int activeVoices() const override;
    bool isSounding() const override;
    double tailSeconds (const ModuleSettings& s) const override { return (double) s.release + s.grainMs * 0.001; }

    // Смещение (полутона) для цели: от ноты корня, октава свёрнута в [0, 12·range);
    // пустота — 0.
    static double offsetFor (const VoiceTarget& t, const ModuleContext& ctx, double rangeOct);

private:
    struct Voice
    {
        bool used = false, releasing = false;
        std::uint32_t key = 0;
        int note = 0;
        double startOffset = 0;
        double offsetTarget = 0, offset = 0;  // полутона
        double panTarget = 0, pan = 0;
        double env = 0;
        double phase = 0;                     // 0…1 — положение в зерне (отвод A; B = +0.5)
    };

    Voice* find (std::uint32_t key);
    Voice* alloc();
    void start (Voice& v, const VoiceTarget& t, double offset);
    float read (const std::vector<float>& buf, double pos) const;

    std::vector<float> bufL, bufR;
    int mask = 0, writePos = 0;
    double sr = 48000;

    Voice voices[kMaxVoices];
    ModuleSettings settings;
    NoteMode mode = NoteMode::Quantized;
    double glideRange = 12;
    double attackCoef = 0, releaseCoef = 0, offsetCoef = 0, panCoef = 0;
};

} // namespace tb
