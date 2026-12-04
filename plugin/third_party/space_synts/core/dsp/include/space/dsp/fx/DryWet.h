#pragma once

#include <algorithm>

namespace space::dsp
{

// Закон смешивания для эффектов: до середины ручки сухой сигнал остаётся
// на полной громкости и добавляется мокрый, после середины уходит сухой.
// mix = 0 — только сухой, 0.5 — оба на полную, 1 — только эффект.
struct DryWet
{
    float dry = 1.0f;
    float wet = 0.0f;

    static DryWet fromMix(float mix) noexcept
    {
        mix = std::clamp(mix, 0.0f, 1.0f);
        return { std::min(1.0f, 2.0f - 2.0f * mix), std::min(1.0f, 2.0f * mix) };
    }
};

} // namespace space::dsp
