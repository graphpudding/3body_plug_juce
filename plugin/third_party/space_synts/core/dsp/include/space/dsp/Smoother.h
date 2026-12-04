#pragma once

#include <cmath>

namespace space::dsp
{

// Плавное следование за целевым значением (однополюсный фильтр, "RC-цепочка").
// Нужен везде, где значение может прийти рывком — с ручки, из MIDI CC, из
// внешнего плагина: резкий скачок громкости или частоты на слух — щелчок.
//
// time — примерно за столько секунд значение проходит ~63% пути (постоянная
// времени); почти до цели (99%) — за ~4.6 * time.
class Smoother
{
public:
    // updateRate — сколько раз в секунду вызывается next() (sampleRate,
    // либо sampleRate / интервал control rate).
    void prepare(double updateRate, double timeSeconds) noexcept
    {
        rate = updateRate;
        setTime(timeSeconds);
    }

    void setTime(double timeSeconds) noexcept
    {
        coef = timeSeconds <= 0.0 ? 0.0 : std::exp(-1.0 / (timeSeconds * rate));
    }

    void setTarget(double t) noexcept { target = t; }
    void snap(double v) noexcept { value = target = v; }

    double next() noexcept
    {
        value = target + (value - target) * coef;
        return value;
    }

    double get() const noexcept { return value; }
    double getTarget() const noexcept { return target; }

private:
    double rate = 48000.0;
    double coef = 0.0;
    double value = 0.0;
    double target = 0.0;
};

// Равномощная панорама: pan -1 (лево) .. +1 (право). В центре оба канала
// ~0.707 — громкость на слух не проседает при движении по стерео.
inline void equalPowerPan(float pan, float& gainL, float& gainR) noexcept
{
    const float p = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
    const float angle = (p + 1.0f) * 0.25f * 3.14159265f;
    gainL = std::cos(angle);
    gainR = std::sin(angle);
}

} // namespace space::dsp
