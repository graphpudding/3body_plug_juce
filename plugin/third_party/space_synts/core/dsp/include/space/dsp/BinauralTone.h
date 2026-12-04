#pragma once

#include "Math.h"
#include "Smoother.h"

#include <cmath>

namespace space::dsp
{

// Тон для бинауральных биений / изохронных пульсаций.
//
// Бинауральные биения: в левое ухо — carrier - beat/2, в правое — carrier + beat/2.
// Физически в воздухе биений нет: каждое ухо слышит ровный синус, "пульсация"
// с частотой beat возникает в слуховой системе при сведении сигналов двух ушей.
// Поэтому работает только в наушниках, и этот сигнал нельзя смешивать между
// каналами (реверб, стерео-расширители, моно-сумма убивают эффект).
//
// Изохронные тоны: один и тот же тон в оба уха, громкость пульсирует с частотой
// beat. Работает и через колонки. Форма пульса — сглаженный косинус в квадрате:
// чёткая пульсация, но без щелчков.
//
// Pure — просто ровный тон (например, для пресетов на 432/528 Гц).
//
// Смена режима и частот — плавная: режимы смешиваются через сглаженные
// коэффициенты, частоты "доезжают" за ~0.3 с.
class BinauralTone
{
public:
    enum class Mode
    {
        Binaural,
        Isochronic,
        Pure
    };

    void prepare(double sr) noexcept
    {
        sampleRate = sr;
        carrier.prepare(sr, 0.3);
        beat.prepare(sr, 0.3);
        split.prepare(sr, 0.5);
        iso.prepare(sr, 0.5);
        reset();
    }

    void reset() noexcept
    {
        phaseL = phaseR = phaseBeat = 0.0;
        carrier.snap(carrier.getTarget());
        beat.snap(beat.getTarget());
        split.snap(split.getTarget());
        iso.snap(iso.getTarget());
    }

    void set(double carrierHz, double beatHz, Mode m) noexcept
    {
        carrier.setTarget(carrierHz);
        beat.setTarget(beatHz);
        split.setTarget(m == Mode::Binaural ? 1.0 : 0.0);
        iso.setTarget(m == Mode::Isochronic ? 1.0 : 0.0);
    }

    // Сразу выставить цели без плавного перехода (при загрузке пресета).
    void snapToTargets() noexcept { reset(); }

    // Добавляет в l/r тон с амплитудой gain.
    void process(float* l, float* r, int n, float gain) noexcept
    {
        constexpr double twoPi = 2.0 * kPi;
        for (int i = 0; i < n; ++i)
        {
            const double c = carrier.next();
            const double b = beat.next();
            const double s = split.next();
            const double k = iso.next();

            const double fl = c - 0.5 * b * s;
            const double fr = c + 0.5 * b * s;
            phaseL += fl / sampleRate;
            phaseR += fr / sampleRate;
            phaseBeat += b / sampleRate;
            phaseL -= std::floor(phaseL);
            phaseR -= std::floor(phaseR);
            phaseBeat -= std::floor(phaseBeat);

            const double p = 0.5 - 0.5 * std::cos(twoPi * phaseBeat);
            // В изохронном режиме средняя громкость ниже (пульс p² в среднем 3/8),
            // чуть поднимаем, чтобы переключение режимов не "проваливало" уровень.
            const double amp = (1.0 - k) + k * p * p * 1.6;

            const auto g = static_cast<float>(amp) * gain;
            l[i] += g * static_cast<float>(std::sin(twoPi * phaseL));
            r[i] += g * static_cast<float>(std::sin(twoPi * phaseR));
        }
    }

private:
    double sampleRate = 48000.0;
    double phaseL = 0.0, phaseR = 0.0, phaseBeat = 0.0;
    Smoother carrier, beat, split, iso;
};

} // namespace space::dsp
