#pragma once

#include <cmath>

namespace space::dsp
{

struct AdsrParams
{
    float attack = 0.01f;  // секунды
    float decay = 0.3f;    // секунды
    float sustain = 0.7f;  // уровень 0..1
    float release = 0.5f;  // секунды

    bool operator==(const AdsrParams& o) const noexcept
    {
        // Без float ==: так не ругаются строгие предупреждения JUCE (-Wfloat-equal).
        const auto same = [](float x, float y) { return !(x < y) && !(y < x); };
        return same(attack, o.attack) && same(decay, o.decay) && same(sustain, o.sustain) && same(release, o.release);
    }
    bool operator!=(const AdsrParams& o) const noexcept { return !(*this == o); }
};

// ADSR-огибающая с экспоненциальными сегментами (как в аналоговых синтах,
// где огибающая — это заряд/разряд конденсатора).
//
// Почему экспонента, а не линия: слух воспринимает громкость логарифмически,
// поэтому линейный спад звучит как "долго громко, потом резко пропало",
// а экспоненциальный — как естественное затухание.
//
// Приём (по Nigel Redmon, EarLevel Engineering): каждый сегмент — это
// однополюсный фильтр, который стремится к цели чуть "за" нужным уровнем
// (target + ratio). Так сегмент гарантированно доходит до уровня за конечное
// время, а ratio задаёт кривизну: малый ratio — сильно выгнутая экспонента,
// большой — почти линия.
class Adsr
{
public:
    enum class Stage
    {
        Idle,
        Attack,
        Decay,
        Sustain,
        Release,
        Kill // быстрое гашение при краже голоса
    };

    void setSampleRate(double sr) noexcept
    {
        sampleRate = sr;
        recalculate();
    }

    void setParams(const AdsrParams& p) noexcept
    {
        if (p == params)
            return; // пересчёт с exp/log дорогой — делаем только при изменении
        params = p;
        recalculate();
    }

    // Старт ноты. Атака идёт от текущего уровня, а не от нуля — так повторное
    // нажатие той же ноты не даёт щелчка.
    void noteOn() noexcept { stage = Stage::Attack; }

    void noteOff() noexcept
    {
        if (stage != Stage::Idle && stage != Stage::Kill)
            stage = Stage::Release;
    }

    // Быстро (≈ killTimeSeconds) и линейно увести уровень в ноль.
    // Используется, когда голос нужно отдать другой ноте: мгновенный обрыв
    // звука даёт слышимый щелчок, а 3 мс затухания — нет.
    void kill() noexcept
    {
        if (stage == Stage::Idle)
            return;
        stage = Stage::Kill;
        killStep = level / std::fmax(1.0f, static_cast<float>(killTimeSeconds * sampleRate));
    }

    void reset() noexcept
    {
        stage = Stage::Idle;
        level = 0.0f;
    }

    float process() noexcept
    {
        switch (stage)
        {
            case Stage::Idle:
                break;

            case Stage::Attack:
                level = attackBase + level * attackCoef;
                if (level >= 1.0f)
                {
                    level = 1.0f;
                    stage = Stage::Decay;
                }
                break;

            case Stage::Decay:
                level = decayBase + level * decayCoef;
                if (level <= params.sustain)
                {
                    level = params.sustain;
                    stage = Stage::Sustain;
                }
                break;

            case Stage::Sustain:
                level = params.sustain;
                break;

            case Stage::Release:
                level = releaseBase + level * releaseCoef;
                if (level <= 0.0f)
                {
                    level = 0.0f;
                    stage = Stage::Idle;
                }
                break;

            case Stage::Kill:
                level -= killStep;
                if (level <= 0.0f)
                {
                    level = 0.0f;
                    stage = Stage::Idle;
                }
                break;
        }
        return level;
    }

    bool isActive() const noexcept { return stage != Stage::Idle; }
    Stage getStage() const noexcept { return stage; }
    float getLevel() const noexcept { return level; }

    static constexpr double killTimeSeconds = 0.003;

private:
    static float coef(double samples, double ratio) noexcept
    {
        if (samples <= 0.0)
            return 0.0f;
        return static_cast<float>(std::exp(-std::log((1.0 + ratio) / ratio) / samples));
    }

    void recalculate() noexcept
    {
        attackCoef = coef(params.attack * sampleRate, attackRatio);
        attackBase = static_cast<float>((1.0 + attackRatio) * (1.0 - attackCoef));

        decayCoef = coef(params.decay * sampleRate, decayReleaseRatio);
        decayBase = static_cast<float>((params.sustain - decayReleaseRatio) * (1.0 - decayCoef));

        releaseCoef = coef(params.release * sampleRate, decayReleaseRatio);
        releaseBase = static_cast<float>(-decayReleaseRatio * (1.0 - releaseCoef));
    }

    // Атака почти линейная (как у аналоговых синтов), спады — сильно выгнутые.
    static constexpr double attackRatio = 0.3;
    static constexpr double decayReleaseRatio = 0.0001;

    double sampleRate = 48000.0;
    AdsrParams params;
    Stage stage = Stage::Idle;
    float level = 0.0f;
    float killStep = 0.0f;

    float attackCoef = 0.0f, attackBase = 0.0f;
    float decayCoef = 0.0f, decayBase = 0.0f;
    float releaseCoef = 0.0f, releaseBase = 0.0f;
};

} // namespace space::dsp
