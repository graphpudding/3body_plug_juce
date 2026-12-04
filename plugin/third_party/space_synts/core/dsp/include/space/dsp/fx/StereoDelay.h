#pragma once

#include "../DelayLine.h"
#include "../Math.h"
#include "DryWet.h"

#include <algorithm>
#include <cmath>

namespace space::dsp
{

// Стерео-дилей с обратной связью.
//  - В петле обратной связи стоят lowpass (damping — каждый повтор темнее,
//    как в ленточном/аналоговом дилее) и highpass ~100 Гц (низ не копится в "кашу").
//  - Мягкое насыщение в петле: на большом feedback повторы не взрываются,
//    а тепло "сжимаются".
//  - Ping-pong: повторы прыгают между левым и правым каналом.
//  - Время сглаживается: если крутить ручку, слышно плавное "плавание" высоты
//    (как у ленты), а не щелчки.
class StereoDelay
{
public:
    void prepare(double sr)
    {
        sampleRate = sr;
        const auto maxSamples = static_cast<std::size_t>(kMaxSeconds * sr) + 8;
        left.prepare(maxSamples);
        right.prepare(maxSamples);
        snapTime = true;
        lpL = lpR = hpL = hpR = 0.0f;
        timeSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (0.08 * sr)));
        setDamping(damping);
    }

    static constexpr double kMaxSeconds = 4.0;

    void setTimeSeconds(double s) noexcept
    {
        targetDelay = static_cast<float>(std::clamp(s, 0.001, kMaxSeconds) * sampleRate);
        if (snapTime) // первая установка после prepare — сразу, без "проплыва"
        {
            currentDelay = targetDelay;
            snapTime = false;
        }
    }

    void setFeedback(float fb) noexcept { feedback = std::clamp(fb, 0.0f, 0.98f); }

    // 0..1 -> срез lowpass в петле от 20 кГц до ~800 Гц
    void setDamping(float d) noexcept
    {
        damping = d;
        const double hz = 20000.0 * std::pow(0.04, static_cast<double>(d));
        lpCoef = static_cast<float>(1.0 - std::exp(-2.0 * kPi * hz / sampleRate));
        hpCoef = static_cast<float>(1.0 - std::exp(-2.0 * kPi * 100.0 / sampleRate));
    }

    void setPingPong(bool p) noexcept { pingPong = p; }
    void setMix(float m) noexcept { gains = DryWet::fromMix(m); active = m > 0.0f; }

    void reset() noexcept
    {
        left.clear();
        right.clear();
        lpL = lpR = hpL = hpR = 0.0f;
    }

    void process(float* l, float* r, int n) noexcept
    {
        if (!active)
        {
            // Без эффекта всё равно ведём время, чтобы при включении не было скачка.
            currentDelay = targetDelay;
            return;
        }

        for (int i = 0; i < n; ++i)
        {
            currentDelay += (targetDelay - currentDelay) * timeSmooth;
            const float d = std::max(1.0f, currentDelay);

            const float outL = left.readCubic(d);
            const float outR = right.readCubic(d);

            float fbL = filter(outL, lpL, hpL);
            float fbR = filter(outR, lpR, hpR);
            fbL = fastTanh(fbL * feedback);
            fbR = fastTanh(fbR * feedback);

            if (pingPong)
            {
                // Вход (моно-сумма) попадает только в левую линию, дальше повторы
                // перекидываются L -> R -> L ...
                left.push(0.5f * (l[i] + r[i]) + fbR);
                right.push(fbL);
            }
            else
            {
                left.push(l[i] + fbL);
                right.push(r[i] + fbR);
            }

            l[i] = l[i] * gains.dry + outL * gains.wet;
            r[i] = r[i] * gains.dry + outR * gains.wet;
        }
    }

private:
    float filter(float x, float& lp, float& hp) const noexcept
    {
        lp += (x - lp) * lpCoef;
        hp += (lp - hp) * hpCoef;
        return lp - hp;
    }

    double sampleRate = 48000.0;
    DelayLine left, right;
    float targetDelay = 12000.0f, currentDelay = 12000.0f, timeSmooth = 0.001f;
    float feedback = 0.4f, damping = 0.3f;
    float lpCoef = 1.0f, hpCoef = 0.0f;
    float lpL = 0.0f, lpR = 0.0f, hpL = 0.0f, hpR = 0.0f;
    bool pingPong = false;
    bool snapTime = true;
    DryWet gains;
    bool active = false;
};

} // namespace space::dsp
