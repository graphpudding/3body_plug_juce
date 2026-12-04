#pragma once

#include "Lfo.h"
#include "Math.h"
#include "ModalResonator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace space::dsp
{

struct GrainCloudParams
{
    float density = 50.0f;      // частиц в секунду
    bool periodic = false;      // false — случайно (Пуассон: песок, Гейгер); true — строго периодично (пульсар)
    float flow = 0.0f;          // 0..1 — насколько плотность "гуляет" (струя песка, порывы)
    float flowRate = 0.5f;      // Гц — скорость этих колебаний
    float dynamics = 0.5f;      // 0..1 — разброс силы частиц (0: все одинаковые)
    float burstMs = 0.0f;       // длина возбуждения: 0 — щелчок в 1 сэмпл, больше — шумовой "шорох"
    float freqLow = 2000.0f;    // диапазон частот резонатора, Гц
    float freqHigh = 8000.0f;
    bool harmonic = false;      // частоты — только кратные baseHz (музыкальные "искорки")
    float decay = 0.02f;        // T60 звона резонатора, секунды
    float resonance = 1.0f;     // 0..1 — сухой щелчок vs звон резонатора
    float spread = 0.5f;        // 0..1 — разброс частиц по стерео
};

// Облако частиц — метод PhISEM (Physically Informed Stochastic Event Modeling,
// Perry Cook, 1997). Идея: шейкер, маракас, песок, дождь, гравий — это тысячи
// маленьких столкновений в случайные моменты времени, каждое возбуждает
// резонансы. Моделировать каждую песчинку не нужно — достаточно правильной
// статистики: средней плотности событий, разброса их силы и спектра.
//
// Реализация: события генерируются по распределению Пуассона (или строго
// периодично), каждое возбуждает один из kResonators резонаторов по кругу,
// перенастраивая его на случайную частоту из диапазона.
class GrainCloud
{
public:
    static constexpr std::size_t kResonators = 8;

    void prepare(double sr, std::uint32_t seed) noexcept
    {
        sampleRate = sr;
        rng.setSeed(seed);
        for (auto& r : res)
        {
            r.filter.setSampleRate(sr);
            r.filter.reset();
            r.burstLeft = 0;
        }
        flowLfo.setSampleRate(sr);
        flowLfo.setSeed(seed ^ 0x51ed27u);
        flowLfo.setShape(LfoShape::SmoothRandom);
        flowLfo.reset(rng.next01());
        countdown = 0.0;
        flowCountdown = 0;
        flowValue = 0.0f;
    }

    void reset() noexcept
    {
        for (auto& r : res)
        {
            r.filter.reset();
            r.burstLeft = 0;
        }
        countdown = 0.0;
    }

    // densityScale — множитель плотности (макро/огибающая), freqScale — сдвиг частот (keytrack).
    void process(const GrainCloudParams& p, float densityScale, float freqScale, double baseHz, float* outL,
                 float* outR, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            // Плотность "дышит" со скоростью flowRate (обновляем раз в 32 сэмпла).
            if (flowCountdown <= 0)
            {
                flowLfo.setRate(p.flowRate);
                flowValue = flowLfo.advance(32);
                flowCountdown = 32;
            }
            --flowCountdown;

            const double density = std::fmax(0.0, p.density * densityScale
                                                       * std::exp2(static_cast<double>(p.flow * flowValue) * 3.0));
            countdown -= 1.0;
            if (countdown <= 0.0 && density > 0.0)
            {
                trigger(p, freqScale, baseHz);
                countdown += p.periodic ? sampleRate / density
                                        : -std::log(1.0 - static_cast<double>(rng.next01()) * 0.9999) * sampleRate / density;
            }
            else if (density <= 0.0)
            {
                countdown = 1.0;
            }

            float l = 0.0f, r = 0.0f;
            for (auto& v : res)
            {
                float excite = 0.0f;
                const bool excited = v.burstLeft > 0;
                if (excited)
                {
                    excite = v.burstLength <= 1 ? v.amp : rng.nextBipolar() * v.amp * v.burstEnv;
                    v.burstEnv *= v.burstDecay;
                    --v.burstLeft;
                }
                else if (v.filter.isSilent())
                {
                    continue;
                }
                const float y = v.filter.process(excite) * p.resonance + excite * (1.0f - p.resonance);
                l += y * v.gainL;
                r += y * v.gainR;
            }
            outL[i] += l;
            outR[i] += r;
        }
    }

private:
    struct Slot
    {
        ModalResonator filter;
        int burstLeft = 0;
        int burstLength = 1;
        float amp = 0.0f;
        float burstEnv = 1.0f;
        float burstDecay = 1.0f;
        float gainL = 0.7f, gainR = 0.7f;
    };

    void trigger(const GrainCloudParams& p, float freqScale, double baseHz) noexcept
    {
        auto& v = res[next];
        next = (next + 1) % kResonators;

        // Частота: равномерно по логарифмической шкале (как слышит ухо).
        const double lo = std::fmax(20.0, p.freqLow * freqScale);
        const double hi = std::fmax(lo, p.freqHigh * freqScale);
        double hz = lo * std::pow(hi / lo, static_cast<double>(rng.next01()));
        if (p.harmonic && baseHz > 0.0)
            hz = baseHz * std::fmax(1.0, std::round(hz / baseHz));
        v.filter.set(hz, p.decay * (0.7 + 0.6 * rng.next01()));

        // Сила: экспоненциальный разброс — много тихих, редкие громкие (как в природе).
        v.amp = std::exp(-p.dynamics * 5.0f * rng.next01());
        v.burstLength = std::max(1, static_cast<int>(p.burstMs * 0.001f * static_cast<float>(sampleRate)));
        // Энергия шороха длиной L (шум ±1 с затуханием e^(-5k/L)) ≈ L/30, у щелчка — 1.
        // Выравниваем, чтобы Burst менял фактуру, а не громкость (пик при этом не выше 1).
        if (v.burstLength > 1)
            v.amp *= std::min(1.0f, std::sqrt(30.0f / static_cast<float>(v.burstLength)));
        v.burstLeft = v.burstLength;
        v.burstEnv = 1.0f;
        v.burstDecay = std::exp(-5.0f / static_cast<float>(v.burstLength));

        const float pan = p.spread * rng.nextBipolar();
        const float angle = (1.0f + pan) * 0.25f * static_cast<float>(kPi);
        v.gainL = std::cos(angle);
        v.gainR = std::sin(angle);
    }

    double sampleRate = 48000.0;
    Random rng;
    std::array<Slot, kResonators> res;
    std::size_t next = 0;
    double countdown = 0.0;
    Lfo flowLfo;
    int flowCountdown = 0;
    float flowValue = 0.0f;
};

} // namespace space::dsp
