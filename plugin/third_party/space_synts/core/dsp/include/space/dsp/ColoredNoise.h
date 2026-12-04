#pragma once

#include "Math.h"

#include <cstdint>

namespace space::dsp
{

// Шум с плавно меняющимся "цветом":
//   0.0 — белый:      энергия поровну на всех частотах, "шипение" (ш-ш-ш)
//   0.5 — розовый:    -3 dB/окт, поровну энергии на октаву — "водопад", "дождь"
//   1.0 — коричневый: -6 dB/окт (броуновский, "красный") — "гул", "рёв", "прибой"
// Между точками — плавная интерполяция. Уровни выровнены по RMS (~0.3),
// чтобы поворот ручки цвета менял тембр, а не громкость.
class ColoredNoise
{
public:
    void setSeed(std::uint32_t seed) noexcept { rng.setSeed(seed); }
    void setColor(float c) noexcept { color = c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c); }

    float process() noexcept
    {
        const float white = rng.nextBipolar();

        // Розовый — фильтр Пола Келлета ("economy"-версия): сумма трёх
        // однополюсных фильтров с разными частотами даёт наклон -3 dB/окт.
        p0 = 0.99765f * p0 + white * 0.0990460f;
        p1 = 0.96300f * p1 + white * 0.2965164f;
        p2 = 0.57000f * p2 + white * 1.0526913f;
        const float pink = (p0 + p1 + p2 + white * 0.1848f) * 0.11f;

        // Коричневый — "протекающий" интегратор белого шума.
        brown = (brown + 0.02f * white) * (1.0f / 1.02f);

        const float w = white * kWhiteGain;
        const float p = pink * kPinkGain;
        const float b = brown * kBrownGain;

        if (color < 0.5f)
        {
            const float t = color * 2.0f;
            return w + (p - w) * t;
        }
        const float t = (color - 0.5f) * 2.0f;
        return p + (b - p) * t;
    }

    // Коэффициенты выравнивания RMS (подобраны тестом test_noise).
    static constexpr float kWhiteGain = 0.52f;
    static constexpr float kPinkGain = 1.33f;
    static constexpr float kBrownGain = 4.3f;

private:
    Random rng;
    float color = 0.5f;
    float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f;
    float brown = 0.0f;
};

} // namespace space::dsp
