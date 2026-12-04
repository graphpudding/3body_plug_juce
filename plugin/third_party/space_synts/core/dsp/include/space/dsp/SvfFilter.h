#pragma once

#include "Math.h"

#include <cmath>

namespace space::dsp
{

// State-variable filter 12 dB/окт (схема Andrew Simper / Cytomic, тоже ZDF).
// Одна структура сразу даёт low-, band- и high-pass. Звучит мягче и "прозрачнее"
// лестницы, резонанс более "свистящий" — хорош для пэдов и формантных звуков.
class SvfFilter
{
public:
    enum class Mode
    {
        LowPass,
        BandPass,
        HighPass
    };

    void setSampleRate(double sr) noexcept
    {
        sampleRate = sr;
        update();
    }

    void setMode(Mode m) noexcept { mode = m; }

    void setCutoff(double hz) noexcept
    {
        cutoff = hz;
        update();
    }

    // 0..1 -> добротность от 0.5 (без резонанса) до ~25 (почти самовозбуждение).
    void setResonance(float r) noexcept
    {
        damping = 2.0f * (1.0f - 0.98f * r);
        update();
    }

    void setDrive(float d) noexcept
    {
        pre = 0.5f * std::exp2(4.0f * d);
        post = std::sqrt(2.0f / pre);
    }

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    float process(float x) noexcept
    {
        x = fastTanh(x * pre);
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;

        float y = 0.0f;
        switch (mode)
        {
            case Mode::LowPass: y = v2; break;
            case Mode::BandPass: y = v1 * damping; break; // нормировка: пик ~0 dB
            case Mode::HighPass: y = x - damping * v1 - v2; break;
        }
        return y * post;
    }

private:
    void update() noexcept
    {
        const auto g = static_cast<float>(std::tan(kPi * std::fmin(cutoff, sampleRate * 0.45) / sampleRate));
        a1 = 1.0f / (1.0f + g * (g + damping));
        a2 = g * a1;
        a3 = g * a2;
    }

    double sampleRate = 48000.0;
    double cutoff = 1000.0;
    float damping = 2.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;
    float pre = 0.5f, post = 2.0f;
    Mode mode = Mode::LowPass;
};

} // namespace space::dsp
