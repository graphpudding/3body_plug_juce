#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace space::dsp
{

// Кольцевой буфер задержки с дробным чтением.
// Размер — степень двойки, чтобы "заворачивать" индекс битовой маской.
// prepare() аллоцирует — вызывать только вне аудиопотока.
class DelayLine
{
public:
    void prepare(std::size_t maxDelaySamples)
    {
        std::size_t size = 1;
        while (size < maxDelaySamples + 4)
            size <<= 1;
        buffer.assign(size, 0.0f);
        mask = size - 1;
        writePos = 0;
    }

    void clear() noexcept { std::fill(buffer.begin(), buffer.end(), 0.0f); }

    void push(float x) noexcept
    {
        writePos = (writePos + 1) & mask;
        buffer[writePos] = x;
    }

    // Целая задержка: 0 = только что записанный сэмпл.
    float read(std::size_t delay) const noexcept { return buffer[(writePos - delay) & mask]; }

    // Линейная интерполяция — дёшево, слегка заваливает верха. Хватает для реверба.
    float readLinear(float delay) const noexcept
    {
        const auto i = static_cast<std::size_t>(delay);
        const float f = delay - static_cast<float>(i);
        const float a = read(i);
        const float b = read(i + 1);
        return a + (b - a) * f;
    }

    // Кубическая интерполяция Эрмита — чище для модулированных задержек (хорус, дилей).
    float readCubic(float delay) const noexcept
    {
        const auto i = static_cast<std::size_t>(delay);
        const float f = delay - static_cast<float>(i);
        const float xm1 = read(i == 0 ? 0 : i - 1);
        const float x0 = read(i);
        const float x1 = read(i + 1);
        const float x2 = read(i + 2);
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }

    std::size_t capacity() const noexcept { return buffer.size() - 4; }

private:
    std::vector<float> buffer;
    std::size_t mask = 0;
    std::size_t writePos = 0;
};

} // namespace space::dsp
