#pragma once

#include "Math.h"

#include <cmath>

namespace space::dsp
{

// Модальный резонатор: "звенит" на одной частоте с заданным временем затухания.
// Так моделируют колебательные моды реальных тел: колокол, лист металла,
// льдина — это сумма таких мод (modal synthesis).
//
// Удар (импульс) на входе -> затухающий синус на выходе с амплитудой ≈ 1:
//     y[n] = r^n * sin(n * w)
//
// Реализация — "связанная форма" (coupled form, Gold–Rader): состояние —
// вектор (re, im), который каждый сэмпл ПОВОРАЧИВАЕТСЯ на угол w и
// СЖИМАЕТСЯ в r раз. Поворот не меняет длину вектора, поэтому при любой
// перенастройке частоты "на ходу" энергия может только убывать.
//
// (Первая версия была в прямой форме: y = b0·x + a1·y1 − a2·y2. Она математически
// эквивалентна при постоянной частоте, но если перенастраивать её, пока она громко
// звенит — а облако частиц делает это тысячи раз в секунду, — смена коэффициентов
// закачивает энергию и фильтр "взрывается" до inf/NaN. Тест на экстремальную
// плотность в test_noise это поймал.)
class ModalResonator
{
public:
    void setSampleRate(double sr) noexcept { sampleRate = sr; }

    // decaySeconds — время затухания на 60 dB (T60).
    void set(double hz, double decaySeconds) noexcept
    {
        const double w = 2.0 * kPi * std::fmin(hz, sampleRate * 0.45) / sampleRate;
        const double r = std::exp(-6.907755 / (std::fmax(decaySeconds, 0.0005) * sampleRate));
        c = static_cast<float>(r * std::cos(w));
        s = static_cast<float>(r * std::sin(w));
    }

    void reset() noexcept { re = im = 0.0f; }

    float process(float x) noexcept
    {
        const float nre = c * re - s * im + x;
        const float nim = s * re + c * im;
        re = nre;
        im = nim;
        return im;
    }

    // Почти затих — можно пропускать обработку.
    bool isSilent() const noexcept { return std::fabs(re) + std::fabs(im) < 1.0e-6f; }

private:
    double sampleRate = 48000.0;
    float c = 0.0f, s = 0.0f;
    float re = 0.0f, im = 0.0f;
};

} // namespace space::dsp
