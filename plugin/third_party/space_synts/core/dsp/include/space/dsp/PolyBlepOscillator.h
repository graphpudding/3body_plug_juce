#pragma once

#include "Math.h"

#include <cmath>

namespace space::dsp
{

enum class Waveform
{
    Sine,
    Triangle,
    Saw,
    Square
};

// Осциллятор с подавлением алиасинга (PolyBLEP / PolyBLAMP).
//
// Почему не "наивная" пила (2*phase - 1)?
// У идеальной пилы бесконечно много гармоник. В цифре всё, что выше частоты
// Найквиста (sampleRate / 2), не исчезает, а "отражается" обратно вниз в виде
// негармоничных призвуков — это алиасинг. На низких нотах почти не слышно,
// а на высоких пила звучит грязно и "свистит".
//
// PolyBLEP (polynomial band-limited step): в месте разрыва волны (скачок
// с +1 на -1) мы добавляем маленькую полиномиальную поправку длиной в 2 сэмпла,
// которая сглаживает ступеньку так, будто её пропустили через фильтр.
//
// У треугольника разрывов нет, зато есть изломы (резкая смена наклона) —
// для них та же идея, но поправка проинтегрирована: PolyBLAMP
// (band-limited ramp).
class PolyBlepOscillator
{
public:
    void setSampleRate(double newSampleRate) noexcept
    {
        sampleRate = newSampleRate;
        setFrequency(frequency);
    }

    void setFrequency(double hz) noexcept
    {
        frequency = hz;
        // Шаг фазы за сэмпл. Ограничиваем ниже Найквиста, иначе поправки ломаются.
        increment = std::fmin(std::fabs(hz) / sampleRate, 0.49);
    }

    void setWaveform(Waveform w) noexcept { waveform = w; }

    void reset(double startPhase = 0.0) noexcept { phase = startPhase - std::floor(startPhase); }

    double getPhase() const noexcept { return phase; }

    float process() noexcept
    {
        const double t = phase;
        const double dt = increment;
        double out = 0.0;

        switch (waveform)
        {
            case Waveform::Sine:
                out = std::sin(2.0 * kPi * t);
                break;

            case Waveform::Triangle:
                // -1 в t = 0, +1 в t = 0.5. Наклон ±4 за период = ±4*dt за сэмпл,
                // в изломах он меняется на ±8*dt.
                out = t < 0.5 ? 4.0 * t - 1.0 : 3.0 - 4.0 * t;
                out += 8.0 * dt * polyBlamp(t, dt);
                out -= 8.0 * dt * polyBlamp(wrap(t + 0.5), dt);
                break;

            case Waveform::Saw:
                // Разрыв в t = 0: скачок вниз, поэтому поправку вычитаем.
                out = 2.0 * t - 1.0;
                out -= polyBlep(t, dt);
                break;

            case Waveform::Square:
                // Два разрыва: вверх в t = 0 и вниз в t = 0.5.
                out = t < 0.5 ? 1.0 : -1.0;
                out += polyBlep(t, dt);
                out -= polyBlep(wrap(t + 0.5), dt);
                break;
        }

        phase += dt;
        if (phase >= 1.0)
            phase -= 1.0;

        return static_cast<float>(out);
    }

    // Поправка для скачка высотой 2 (с -1 на +1) в точке t = 0 (по модулю 1).
    // t — фаза [0, 1), dt — шаг фазы за сэмпл.
    static double polyBlep(double t, double dt) noexcept
    {
        if (t < dt) // сэмпл сразу после разрыва
        {
            t /= dt;
            return t + t - t * t - 1.0;
        }
        if (t > 1.0 - dt) // сэмпл непосредственно перед разрывом
        {
            t = (t - 1.0) / dt;
            return t * t + t + t + 1.0;
        }
        return 0.0;
    }

    // Интеграл от поправки PolyBLEP для единичной смены наклона (в единицах
    // "значение за сэмпл") в точке t = 0. x — расстояние до излома в сэмплах.
    static double polyBlamp(double t, double dt) noexcept
    {
        if (t < dt)
        {
            const double x = 1.0 - t / dt;
            return x * x * x / 6.0;
        }
        if (t > 1.0 - dt)
        {
            const double x = 1.0 + (t - 1.0) / dt;
            return x * x * x / 6.0;
        }
        return 0.0;
    }

private:
    static double wrap(double t) noexcept { return t >= 1.0 ? t - 1.0 : t; }

    double sampleRate = 48000.0;
    double frequency = 440.0;
    double increment = 0.0;
    double phase = 0.0;
    Waveform waveform = Waveform::Saw;
};

} // namespace space::dsp
