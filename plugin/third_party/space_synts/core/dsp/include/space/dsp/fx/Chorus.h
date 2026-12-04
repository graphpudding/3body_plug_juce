#pragma once

#include "../DelayLine.h"
#include "../Math.h"
#include "DryWet.h"

#include <cmath>

namespace space::dsp
{

// Стерео-хорус в духе Juno-60: короткая задержка (~7 мс), длина которой
// медленно "качается" LFO. Качание задержки = лёгкое плавание высоты копии;
// смешанная с оригиналом копия даёт биения и ощущение "нескольких инструментов".
// В левом и правом канале LFO в противофазе — отсюда широкая стереокартина.
class Chorus
{
public:
    void prepare(double sr)
    {
        sampleRate = sr;
        const auto maxSamples = static_cast<std::size_t>(0.05 * sr);
        left.prepare(maxSamples);
        right.prepare(maxSamples);
        phase = 0.0;
    }

    void setRate(float hz) noexcept { rate = hz; }
    void setDepth(float d) noexcept { depth = d; }  // 0..1
    void setMix(float m) noexcept { gains = DryWet::fromMix(m); active = m > 0.0f; }

    void reset() noexcept
    {
        left.clear();
        right.clear();
    }

    void process(float* l, float* r, int n) noexcept
    {
        const float base = 0.007f * static_cast<float>(sampleRate);
        const float mod = depth * 0.004f * static_cast<float>(sampleRate);
        const double inc = rate / sampleRate;

        for (int i = 0; i < n; ++i)
        {
            left.push(l[i]);
            right.push(r[i]);
            if (!active)
                continue;

            const auto lfo = static_cast<float>(std::sin(2.0 * kPi * phase));
            phase += inc;
            if (phase >= 1.0)
                phase -= 1.0;

            const float wl = left.readCubic(base + mod * lfo);
            const float wr = right.readCubic(base - mod * lfo);
            l[i] = l[i] * gains.dry + wl * gains.wet;
            r[i] = r[i] * gains.dry + wr * gains.wet;
        }
    }

private:
    double sampleRate = 48000.0;
    DelayLine left, right;
    double phase = 0.0;
    float rate = 0.5f, depth = 0.5f;
    DryWet gains;
    bool active = false;
};

} // namespace space::dsp
