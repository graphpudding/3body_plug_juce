#pragma once

#include "Math.h"

#include <cmath>

namespace space::dsp
{

enum class LfoShape
{
    Sine,
    Triangle,
    SawUp,
    SawDown,
    Square,
    SampleHold,   // новая случайная ступенька каждый период
    SmoothRandom  // плавно блуждающее случайное значение
};

// Низкочастотный осциллятор для модуляции. Работает на "control rate":
// значение запрашивается раз в несколько десятков сэмплов, поэтому advance()
// принимает число прошедших сэмплов. Выход биполярный, -1..1.
// Алиасинг здесь не важен — LFO не слышен напрямую.
class Lfo
{
public:
    void setSampleRate(double sr) noexcept { sampleRate = sr; }
    void setRate(double hz) noexcept { rate = hz; }
    void setShape(LfoShape s) noexcept { shape = s; }
    void setSeed(std::uint32_t seed) noexcept { rng.setSeed(seed); }

    void reset(double startPhase = 0.0) noexcept
    {
        phase = startPhase - std::floor(startPhase);
        holdValue = rng.nextBipolar();
        prevRandom = holdValue;
        nextRandom = rng.nextBipolar();
    }

    // Продвинуть на numSamples и вернуть текущее значение.
    float advance(int numSamples) noexcept
    {
        phase += rate * numSamples / sampleRate;
        if (phase >= 1.0)
        {
            phase -= std::floor(phase);
            holdValue = rng.nextBipolar();
            prevRandom = nextRandom;
            nextRandom = rng.nextBipolar();
        }
        return value();
    }

    float value() const noexcept
    {
        const auto t = static_cast<float>(phase);
        switch (shape)
        {
            case LfoShape::Sine: return std::sin(2.0f * static_cast<float>(kPi) * t);
            case LfoShape::Triangle: return t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;
            case LfoShape::SawUp: return 2.0f * t - 1.0f;
            case LfoShape::SawDown: return 1.0f - 2.0f * t;
            case LfoShape::Square: return t < 0.5f ? 1.0f : -1.0f;
            case LfoShape::SampleHold: return holdValue;
            case LfoShape::SmoothRandom:
            {
                // косинусная интерполяция между случайными точками
                const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kPi) * t);
                return prevRandom + (nextRandom - prevRandom) * w;
            }
        }
        return 0.0f;
    }

private:
    double sampleRate = 48000.0;
    double rate = 1.0;
    double phase = 0.0;
    LfoShape shape = LfoShape::Sine;
    Random rng;
    float holdValue = 0.0f, prevRandom = 0.0f, nextRandom = 0.0f;
};

// "Аналоговый дрейф": очень медленное плавное случайное блуждание (~0.2–0.5 Гц).
// У настоящих аналоговых осцилляторов высота немного "плывёт" от температуры
// и питания — именно это делает их звук живым. Выход -1..1.
class Drift
{
public:
    void prepare(double sr, std::uint32_t seed) noexcept
    {
        lfo.setSampleRate(sr);
        lfo.setSeed(seed);
        Random r(seed ^ 0x9e3779b9u);
        lfo.setRate(0.15 + 0.35 * r.next01()); // у каждого голоса своя скорость
        lfo.setShape(LfoShape::SmoothRandom);
        lfo.reset(r.next01());
    }

    float advance(int numSamples) noexcept { return lfo.advance(numSamples); }

private:
    Lfo lfo;
};

} // namespace space::dsp
