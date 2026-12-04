#pragma once

#include "Math.h"
#include "ModalResonator.h"
#include "Smoother.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace space::dsp
{

// Ударное тело из нескольких мод: колокольчик (chime) или поющая чаша (bowl).
//
// Модальный синтез: у любого твёрдого тела есть набор собственных частот (мод),
// и удар возбуждает их все сразу. Тембр задаётся соотношениями частот мод и их
// громкостью, а "металличность" — тем, что эти соотношения не целые
// (негармонические обертоны, в отличие от струны).
//
//  - Chime: свободный стержень/трубка — моды 1 : 2.76 : 5.40 : 8.93
//    (решение уравнения изгибных колебаний балки).
//  - Bowl: тибетская поющая чаша — моды ≈ 1 : 2.71 : 5.15 : 8.37. Чаша не идеально
//    круглая, поэтому каждая мода расщеплена на две близкие частоты (разница
//    около 1 Гц) — отсюда характерное "вау-вау" биение звона.
//
// Каждая мода — пара ModalResonator (вторая — для биения). Удар — "мягкая
// колотушка": полупериод синуса длиной несколько миллисекунд. Короткий пульс
// возбуждает и высокие моды, длинный — в основном нижние (так войлочная
// колотушка звучит мягче металлической).
class StruckBody
{
public:
    enum class Kind
    {
        Chime,
        Bowl
    };

    static constexpr std::size_t kModes = 4;

    void prepare(double sr) noexcept
    {
        sampleRate = sr;
        for (auto& m : modes)
        {
            m.a.setSampleRate(sr);
            m.b.setSampleRate(sr);
            m.a.reset();
            m.b.reset();
        }
        pulseLeft = 0;
        remaining = 0;
    }

    // hz — основная частота, decaySeconds — T60 нижней моды, pan -1..1.
    void strike(double hz, float velocity, Kind kind, double decaySeconds, float pan) noexcept
    {
        static constexpr std::array<double, kModes> chimeRatio { 1.0, 2.76, 5.40, 8.93 };
        static constexpr std::array<double, kModes> bowlRatio { 1.0, 2.71, 5.15, 8.37 };
        static constexpr std::array<float, kModes> chimeAmp { 1.0f, 0.45f, 0.25f, 0.12f };
        static constexpr std::array<float, kModes> bowlAmp { 1.0f, 0.4f, 0.18f, 0.08f };

        const bool bowl = kind == Kind::Bowl;
        for (std::size_t k = 0; k < kModes; ++k)
        {
            const double ratio = bowl ? bowlRatio[k] : chimeRatio[k];
            const double f = hz * ratio;
            auto& m = modes[k];
            // Выше 16 кГц моды не нужны (и не слышны в контексте релакса).
            m.gain = f < std::fmin(16000.0, sampleRate * 0.4) ? (bowl ? bowlAmp[k] : chimeAmp[k]) : 0.0f;
            // Высокие моды затухают быстрее — как у настоящего металла.
            const double t60 = decaySeconds / std::pow(ratio, 0.6);
            const double beatHz = bowl ? 0.6 + 0.35 * static_cast<double>(k) : 0.12;
            m.a.set(f, t60);
            m.b.set(f + beatHz, t60);
        }

        // Мягкая колотушка. Длина удара привязана к периоду основного тона:
        // пульс длиннее ~половины периода гасит саму основную частоту (первая версия
        // с фиксированными 5 мс делала чашу на C5 почти беззвучной). У чаши — 0.4
        // периода (тёплый удар: верхние моды приглушены), у колокольчика — 0.15
        // (звонче). Спектр полусинуса длиной T на частоте f: cos(πfT)/(1-(2fT)²),
        // для fT = 0.4 это -1.3 дБ на основной, а вторая мода (2.7f) уже -12 дБ.
        const double period = 1.0 / std::fmax(20.0, hz);
        pulseLength = std::max(1, static_cast<int>((bowl ? 0.4 : 0.15) * period * sampleRate));
        pulseLeft = pulseLength;
        // Сумма полусинуса длиной L ≈ 2L/π — делим, чтобы нижняя мода звенела с амплитудой ≈ velocity.
        pulseGain = velocity * static_cast<float>(kPi / (2.0 * pulseLength));
        remaining = static_cast<int>(decaySeconds * 1.2 * sampleRate) + pulseLength;
        equalPowerPan(pan, gainL, gainR);
    }

    bool isActive() const noexcept { return remaining > 0; }

    void render(float* l, float* r, int n) noexcept
    {
        if (remaining <= 0)
            return;
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            if (pulseLeft > 0)
            {
                const double t = static_cast<double>(pulseLength - pulseLeft) + 0.5;
                x = pulseGain * static_cast<float>(std::sin(kPi * t / pulseLength));
                --pulseLeft;
            }
            float y = 0.0f;
            for (auto& m : modes)
                if (m.gain > 0.0f)
                    y += m.gain * 0.625f * (m.a.process(x) + 0.6f * m.b.process(x)); // вторая половина пары тише — биение без полного гашения
            l[i] += y * gainL;
            r[i] += y * gainR;
        }
        remaining -= n;
        if (remaining <= 0)
            for (auto& m : modes)
            {
                m.a.reset();
                m.b.reset();
            }
    }

private:
    struct Mode
    {
        ModalResonator a, b;
        float gain = 0.0f;
    };

    double sampleRate = 48000.0;
    std::array<Mode, kModes> modes;
    int pulseLength = 1, pulseLeft = 0, remaining = 0;
    float pulseGain = 0.0f;
    float gainL = 0.7f, gainR = 0.7f;
};

} // namespace space::dsp
