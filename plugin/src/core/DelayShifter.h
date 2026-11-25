#pragma once

// Общий движок сдвига высоты на линии задержки (Shift, Bend): кольцевой стерео
// буфер входа + чтение «зерна» двумя отводами с окнами sin², сдвинутыми на
// полпериода. Фаза зерна у каждого голоса своя: phase += (1 − ratio) / grain.

#include <algorithm>
#include <cmath>
#include <vector>

namespace tb {

class DelayShifter
{
public:
    void prepare (double sampleRate, double maxSeconds = 0.6)
    {
        int size = 1;
        while (size < (int) (sampleRate * maxSeconds)) size <<= 1;
        bufL.assign ((size_t) size, 0.0f);
        bufR.assign ((size_t) size, 0.0f);
        mask = size - 1;
        writePos = 0;
    }

    void clear()
    {
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        writePos = 0;
    }

    bool ready() const { return ! bufL.empty(); }

    // Записать кусок входа; возвращает абсолютную позицию первого сэмпла куска.
    int write (const float* inL, const float* inR, int n)
    {
        const int start = writePos;
        for (int s = 0; s < n; ++s)
        {
            bufL[(size_t) ((start + s) & mask)] = inL[s];
            bufR[(size_t) ((start + s) & mask)] = inR[s];
        }
        writePos = (start + n) & mask;
        return start;
    }

    // Продвинуть фазу зерна для сдвига ratio = 2^(полутона/12).
    static void advance (double& phase, double ratio, double grainSamples)
    {
        phase += (1.0 - ratio) / grainSamples;
        phase -= std::floor (phase);
    }

    // Сдвинутый сэмпл канала (0 = L, 1 = R) для только что записанной позиции now.
    float tap (int channel, double now, double phase, double grainSamples) const
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kMinDelay = 2.0; // не читать ещё не записанное
        const auto& buf = channel == 0 ? bufL : bufR;
        phase -= std::floor (phase);
        const double pb = phase + 0.5 - std::floor (phase + 0.5);
        const double wa = std::sin (kPi * phase), wb = std::sin (kPi * pb);
        return read (buf, now - kMinDelay - phase * grainSamples) * (float) (wa * wa)
             + read (buf, now - kMinDelay - pb * grainSamples) * (float) (wb * wb);
    }

private:
    float read (const std::vector<float>& buf, double pos) const
    {
        const double fl = std::floor (pos);
        const int i0 = (int) fl & mask;
        const int i1 = (i0 + 1) & mask;
        const float f = (float) (pos - fl);
        return buf[(size_t) i0] + (buf[(size_t) i1] - buf[(size_t) i0]) * f;
    }

    std::vector<float> bufL, bufR;
    int mask = 0, writePos = 0;
};

} // namespace tb
