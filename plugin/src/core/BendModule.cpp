#include "BendModule.h"

namespace tb {

namespace {
constexpr double kPi = 3.14159265358979323846;
} // namespace

void BendModule::prepare (double sampleRate)
{
    sr = sampleRate > 0 ? sampleRate : 48000;
    shifter.prepare (sr);
    reset();
}

void BendModule::reset()
{
    shifter.clear();
    target = bend = depth = 0;
    phase = vibPhase = 0;
    pan = panTarget = 0;
}

double BendModule::tension (double carrierDistance, double fieldRadius, double curve)
{
    if (fieldRadius <= 0 || carrierDistance >= fieldRadius)
        return 0.0;
    const double p = 1.0 - std::max (0.0, carrierDistance) / fieldRadius; // 0 на границе, 1 у носителя
    // Curve 0 — линейно; 1 — тянет только у самого носителя (p^5)
    return std::pow (p, 1.0 + 4.0 * std::clamp (curve, 0.0, 1.0));
}

void BendModule::update (const ModuleSettings& s, const ModuleContext& ctx)
{
    settings = s;
    target = s.bendAmount * tension (ctx.carrierDistance, ctx.fieldRadius, s.bendCurve);
    panTarget = std::clamp (ctx.position.x / std::max (ctx.fieldRadius, 1e-3), -1.0, 1.0);
}

void BendModule::process (const float* inL, const float* inR, float* outL, float* outR, int n)
{
    for (int i = 0; i < n; ++i) outL[i] = outR[i] = 0.0f;
    if (! shifter.ready()) return;

    const int start = shifter.write (inL, inR, n);
    const double grain = std::clamp ((double) settings.grainMs, 10.0, 300.0) * 0.001 * sr;

    // инерция струны: тянет за Response, отпускается в 1.6 раза медленнее
    const double resp = std::max ((double) settings.bendResponse, 0.005);
    const double pullCoef = std::exp (-1.0 / (resp * sr));
    const double releaseCoef = std::exp (-1.0 / (resp * 1.6 * sr));
    const double panCoef = std::exp (-1.0 / (0.05 * sr));
    const double vibInc = 2.0 * kPi * std::clamp ((double) settings.vibRate, 0.1, 20.0) / sr;
    const double amount = std::abs ((double) settings.bendAmount);

    for (int s = 0; s < n; ++s)
    {
        const bool pulling = std::abs (target) > std::abs (bend);
        const double c = pulling ? pullCoef : releaseCoef;
        bend = target + (bend - target) * c;
        pan = panTarget + (pan - panTarget) * panCoef;

        // вибрато — пропорционально натяжению (сильнее ближе к носителю)
        const double t = amount > 1e-6 ? std::abs (bend) / amount : 0.0;
        depth = settings.vibDepth * t;
        vibPhase += vibInc;
        if (vibPhase > 2.0 * kPi) vibPhase -= 2.0 * kPi;
        const double offset = bend + depth * std::sin (vibPhase);

        DelayShifter::advance (phase, std::pow (2.0, offset / 12.0), grain);
        const double now = (double) (start + s);
        const float yl = shifter.tap (0, now, phase, grain);
        const float yr = shifter.tap (1, now, phase, grain);

        const double a = (pan * 0.6 + 1.0) * 0.25 * kPi; // мягкая панорама по X тела
        outL[s] = (float) (yl * std::cos (a) * 1.4142);
        outR[s] = (float) (yr * std::sin (a) * 1.4142);
    }
}

} // namespace tb
