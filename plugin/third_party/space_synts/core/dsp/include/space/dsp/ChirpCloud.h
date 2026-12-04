#pragma once

#include "Math.h"
#include "SvfFilter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace space::dsp
{

struct ChirpCloudParams
{
    float rate = 1.0f;         // событий в секунду (случайно, по Пуассону)
    bool noiseSource = false;  // false — тон (чирпы, вистлеры), true — шум через полосовой фильтр ("вжух")
    float startHz = 1500.0f;   // частота в начале события
    float endHz = 4000.0f;     // и в конце (выше — восходящий чирп, ниже — нисходящий свист)
    float spread = 0.3f;       // разброс частот между событиями, в октавах
    float duration = 0.3f;     // секунды
    float durationSpread = 0.3f; // 0..1
    float panSweep = 0.0f;     // 0..1 — событие "пролетает" по стерео
    float resonance = 0.7f;    // для шумового источника — узость полосы
};

// Облако звуковых событий со свипом частоты. Каждое событие — короткий звук,
// частота которого экспоненциально скользит от startHz к endHz:
//  - тон вверх, быстро и часто  -> "dawn chorus" (магнитосферный хор, щебет)
//  - тон вниз, медленно, редко  -> вистлер (свист от молний в VLF-радио)
//  - шум вниз + пролёт по стерео -> метеор
class ChirpCloud
{
public:
    static constexpr std::size_t kSlots = 6;

    void prepare(double sr, std::uint32_t seed) noexcept
    {
        sampleRate = sr;
        rng.setSeed(seed);
        for (auto& s : slots)
        {
            s.active = false;
            s.filter.setSampleRate(sr);
            s.filter.setMode(SvfFilter::Mode::BandPass);
            s.filter.setDrive(0.0f);
        }
        countdown = 0.0;
    }

    void reset() noexcept
    {
        for (auto& s : slots)
            s.active = false;
        countdown = 0.0;
    }

    void process(const ChirpCloudParams& p, float rateScale, float freqScale, float* outL, float* outR, int n) noexcept
    {
        const double rate = std::fmax(0.0, static_cast<double>(p.rate * rateScale));
        for (int i = 0; i < n; ++i)
        {
            countdown -= 1.0;
            if (countdown <= 0.0)
            {
                if (rate > 0.0)
                {
                    trigger(p, freqScale);
                    countdown += -std::log(1.0 - static_cast<double>(rng.next01()) * 0.9999) * sampleRate / rate;
                }
                else
                {
                    countdown = sampleRate * 0.05; // проверим снова через 50 мс
                }
            }

            float l = 0.0f, r = 0.0f;
            for (auto& s : slots)
            {
                if (!s.active)
                    continue;

                const float t = static_cast<float>(s.age) * s.invLength; // 0..1
                if ((s.age & 15) == 0)
                {
                    s.hz = s.startHz * std::pow(s.ratio, static_cast<double>(t));
                    s.increment = s.hz / sampleRate;
                    if (s.noise)
                        s.filter.setCutoff(s.hz);
                }

                // Окно Ханна: плавное появление и исчезновение, без щелчков.
                const float env = 0.5f - 0.5f * std::cos(2.0f * static_cast<float>(kPi) * t);
                float y;
                if (s.noise)
                {
                    y = s.filter.process(rng.nextBipolar()) * 2.0f;
                }
                else
                {
                    y = static_cast<float>(std::sin(2.0 * kPi * s.phase));
                    s.phase += s.increment;
                    if (s.phase >= 1.0)
                        s.phase -= 1.0;
                }
                y *= env * s.amp;

                const float pan = s.pan0 + (s.pan1 - s.pan0) * t;
                const float angle = (1.0f + pan) * 0.25f * static_cast<float>(kPi);
                l += y * std::cos(angle);
                r += y * std::sin(angle);

                if (++s.age >= s.length)
                    s.active = false;
            }
            outL[i] += l;
            outR[i] += r;
        }
    }

private:
    struct Slot
    {
        bool active = false;
        bool noise = false;
        int age = 0, length = 1;
        float invLength = 1.0f;
        double startHz = 1000.0, ratio = 1.0, hz = 1000.0;
        double phase = 0.0, increment = 0.0;
        float amp = 1.0f;
        float pan0 = 0.0f, pan1 = 0.0f;
        SvfFilter filter;
    };

    void trigger(const ChirpCloudParams& p, float freqScale) noexcept
    {
        Slot* slot = nullptr;
        for (auto& s : slots)
            if (!s.active)
            {
                slot = &s;
                break;
            }
        if (slot == nullptr)
            return; // все заняты — пропускаем событие

        auto& s = *slot;
        const double shift = std::exp2(static_cast<double>(p.spread * rng.nextBipolar())) * freqScale;
        s.startHz = std::fmax(20.0, p.startHz * shift);
        const double end = std::fmax(20.0, p.endHz * shift);
        s.ratio = end / s.startHz;
        s.hz = s.startHz;
        s.phase = 0.0;
        const float dur = p.duration * (1.0f + p.durationSpread * rng.nextBipolar() * 0.8f);
        s.length = std::max(16, static_cast<int>(dur * static_cast<float>(sampleRate)));
        s.invLength = 1.0f / static_cast<float>(s.length);
        s.age = 0;
        s.amp = 0.4f + 0.6f * rng.next01();
        s.noise = p.noiseSource;
        if (s.noise)
        {
            s.filter.reset();
            s.filter.setResonance(p.resonance);
            s.filter.setCutoff(s.startHz);
        }
        const float side = rng.nextBipolar();
        s.pan0 = std::clamp(side * 0.6f - p.panSweep * (side >= 0 ? 1.0f : -1.0f), -1.0f, 1.0f);
        s.pan1 = std::clamp(side * 0.6f + p.panSweep * (side >= 0 ? 1.0f : -1.0f), -1.0f, 1.0f);
        s.active = true;
    }

    double sampleRate = 48000.0;
    Random rng;
    std::array<Slot, kSlots> slots;
    double countdown = 0.0;
};

} // namespace space::dsp
