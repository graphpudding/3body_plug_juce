#pragma once

#include <cmath>
#include <cstdint>

namespace space::dsp
{

// То же значение, что std::numbers::pi, но без C++20: заголовки собираются
// и в C++17 (так их встраивает 3Body).
inline constexpr double kPi = 3.141592653589793238462643383279502884;

// Высота в полутонах (MIDI-шкала, 69 = A4 = 440 Гц) -> частота.
inline double pitchToHz(double semitones) noexcept
{
    return 440.0 * std::exp2((semitones - 69.0) / 12.0);
}

inline double hzToPitch(double hz) noexcept
{
    return 69.0 + 12.0 * std::log2(hz / 440.0);
}

inline double midiNoteToHz(int note) noexcept
{
    return pitchToHz(static_cast<double>(note));
}

// Быстрый tanh (рациональная аппроксимация Паде, точна до ~|x| < 3, дальше
// плавно упирается в ±1). Нужен в фильтре на каждом сэмпле: std::tanh в разы дороже.
inline float fastTanh(float x) noexcept
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// Мягкий ограничитель выхода: до threshold сигнал проходит без изменений,
// выше — плавно (tanh) "закругляется" и никогда не превышает 1.0 (0 dBFS).
// Страховка от жёсткого цифрового клиппинга на больших аккордах.
inline float softClip(float x, float threshold = 0.8f) noexcept
{
    const float a = std::fabs(x);
    if (a <= threshold)
        return x;
    const float range = 1.0f - threshold;
    const float y = threshold + range * fastTanh((a - threshold) / range);
    return x < 0.0f ? -y : y;
}

// Детерминированный генератор случайных чисел (LCG): без аллокаций и локов,
// годится для аудиопотока. Качество "музыкальное", не криптографическое.
class Random
{
public:
    explicit Random(std::uint32_t seed = 1) noexcept { setSeed(seed); }

    void setSeed(std::uint32_t seed) noexcept { state = seed * 2654435761u + 1u; }

    // [0, 1)
    float next01() noexcept
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
    }

    // [-1, 1)
    float nextBipolar() noexcept { return next01() * 2.0f - 1.0f; }

private:
    std::uint32_t state = 1;
};

} // namespace space::dsp
