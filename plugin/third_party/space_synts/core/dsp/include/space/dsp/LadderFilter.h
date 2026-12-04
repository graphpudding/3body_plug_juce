#pragma once

#include "Math.h"

#include <cmath>

namespace space::dsp
{

// Ladder-фильтр 24 dB/окт в духе Moog: четыре одинаковых однополюсных
// низкочастотных звена подряд, выход заведён обратно на вход (это резонанс).
//
// Каждое звено — "TPT"/ZDF (topology-preserving transform, zero-delay feedback,
// по книге Вадима Завалишина "The Art of VA Filter Design"). Отличие от
// классических цифровых фильтров: обратная связь решается без задержки на
// сэмпл, поэтому частота среза и резонанс ведут себя как в аналоге даже при
// быстрой модуляции и вблизи Найквиста, а фильтр не "взрывается".
//
// Нелинейность: перед лестницей стоит tanh. Она мягко ограничивает сигнал
// обратной связи — на большом резонансе фильтр самовозбуждается в чистый
// синус вместо того, чтобы улетать в бесконечность, а drive даёт тёплый
// перегруз.
class LadderFilter
{
public:
    void setSampleRate(double sr) noexcept
    {
        sampleRate = sr;
        setCutoff(cutoff);
    }

    void setCutoff(double hz) noexcept
    {
        cutoff = hz;
        const double g = std::tan(kPi * std::fmin(hz, sampleRate * 0.45) / sampleRate);
        G = static_cast<float>(g / (1.0 + g));
        beta = static_cast<float>(1.0 / (1.0 + g));
    }

    // 0..1; на ~0.95 и выше фильтр начинает самовозбуждаться.
    void setResonance(float r) noexcept { k = 4.2f * r; }

    // 0..1 -> входное усиление 0.5 .. 8 (-6 .. +18 dB).
    void setDrive(float d) noexcept
    {
        pre = 0.5f * std::exp2(4.0f * d);
        post = std::sqrt(2.0f / pre); // примерно выравнивает громкость
    }

    void reset() noexcept { s1 = s2 = s3 = s4 = 0.0f; }

    float process(float x) noexcept
    {
        // Решение ZDF-петли: выход лестницы как функция входа и состояний.
        const float G2 = G * G;
        const float G4 = G2 * G2;
        const float S = beta * (G2 * G * s1 + G2 * s2 + G * s3 + s4);

        // Частичная компенсация баса: в Moog-лестнице резонанс "съедает" низ.
        const float in = x * pre * (1.0f + 0.5f * k);
        const float y4estimate = (G4 * in + S) / (1.0f + k * G4);
        const float u = fastTanh(in - k * y4estimate);

        const float y1 = stage(u, s1);
        const float y2 = stage(y1, s2);
        const float y3 = stage(y2, s3);
        const float y4 = stage(y3, s4);
        return y4 * post;
    }

private:
    float stage(float x, float& s) const noexcept
    {
        const float v = (x - s) * G;
        const float y = v + s;
        s = y + v;
        return y;
    }

    double sampleRate = 48000.0;
    double cutoff = 1000.0;
    float G = 0.0f, beta = 1.0f, k = 0.0f;
    float pre = 0.5f, post = 2.0f;
    float s1 = 0.0f, s2 = 0.0f, s3 = 0.0f, s4 = 0.0f;
};

} // namespace space::dsp
