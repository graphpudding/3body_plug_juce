#pragma once

// Bend: гитарный бенд твоего звука от близости к носителю. Ступени не нужны:
// на границе поля (и вне его) — исходная высота, у самого носителя — полный
// бенд (Amount). Струна тянется быстрее, чем отпускается (как пальцем), на
// натяжении — вибрато, тем сильнее, чем ближе тело.

#include "Module.h"
#include "DelayShifter.h"

namespace tb {

class BendModule : public Module
{
public:
    void prepare (double sampleRate) override;
    void reset() override;
    void update (const ModuleSettings& s, const ModuleContext& ctx) override;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) override;
    int activeVoices() const override { return 1; }
    bool isSounding() const override { return false; } // хвоста нет — звучит, пока есть вход
    double tailSeconds (const ModuleSettings& s) const override { return s.grainMs * 0.001; }

    // Натяжение 0…1 от расстояния до носителя (без инерции и вибрато).
    static double tension (double carrierDistance, double fieldRadius, double curve);

    double currentBend() const { return bend; } // полутона, для UI

private:
    DelayShifter shifter;
    double sr = 48000;
    ModuleSettings settings;
    double target = 0, bend = 0, depth = 0; // полутона; depth — текущая глубина вибрато
    double phase = 0, vibPhase = 0;
    double pan = 0, panTarget = 0;
};

} // namespace tb
