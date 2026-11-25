#include "ShiftModule.h"

#include <algorithm>

namespace tb {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kMinDelay = 2.0;  // сэмплов — чтобы не читать ещё не записанное
constexpr double kSilent = 1e-5;
} // namespace

void ShiftModule::prepare (double sampleRate)
{
    sr = sampleRate > 0 ? sampleRate : 48000;
    // буфер ≥ 0.6 с (зерно до 300 мс + запас), степень двойки — индекс по маске
    int size = 1;
    while (size < (int) (sr * 0.6)) size <<= 1;
    bufL.assign ((size_t) size, 0.0f);
    bufR.assign ((size_t) size, 0.0f);
    mask = size - 1;
    reset();
}

void ShiftModule::reset()
{
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    writePos = 0;
    for (auto& v : voices) v = Voice {};
}

double ShiftModule::offsetFor (const VoiceTarget& t, const ModuleContext& ctx, double rangeOct)
{
    if ((int) (t.key % 32) == kVoidSource)
        return 0.0; // пустота — исходная высота
    const double p = ctx.mode == NoteMode::Quantized ? (double) t.note : (double) t.pitch;
    const double span = 12.0 * std::clamp (std::round (rangeOct), 1.0, 4.0);
    const double off = p - ctx.root;
    return off - span * std::floor (off / span + 1e-9);
}

ShiftModule::Voice* ShiftModule::find (std::uint32_t key)
{
    for (auto& v : voices)
        if (v.used && ! v.releasing && v.key == key)
            return &v;
    return nullptr;
}

ShiftModule::Voice* ShiftModule::alloc()
{
    for (auto& v : voices)
        if (! v.used) return &v;
    Voice* best = nullptr;
    for (auto& v : voices)
        if (v.releasing && (best == nullptr || v.env < best->env)) best = &v;
    if (best == nullptr)
        for (auto& v : voices)
            if (best == nullptr || v.env < best->env) best = &v;
    return best;
}

void ShiftModule::start (Voice& v, const VoiceTarget& t, double offset)
{
    v = Voice {};
    v.used = true;
    v.key = t.key;
    v.note = t.note;
    v.startOffset = v.offset = v.offsetTarget = offset;
    v.pan = v.panTarget = t.pan;
}

void ShiftModule::update (const ModuleSettings& s, const ModuleContext& ctx)
{
    settings = s;
    mode = ctx.mode;
    glideRange = ctx.glideRange;
    attackCoef = std::exp (-3.0 / (std::max ((double) s.attack, 0.001) * sr));
    releaseCoef = std::exp (-6.9 / (std::max ((double) s.release, 0.01) * sr));
    offsetCoef = std::exp (-1.0 / (0.03 * sr));
    panCoef = std::exp (-1.0 / (0.05 * sr));

    bool seen[kMaxVoices] {};
    for (int i = 0; i < ctx.numTargets; ++i)
    {
        const VoiceTarget& t = ctx.targets[i];
        const double off = offsetFor (t, ctx, s.rangeOct);
        Voice* v = find (t.key);

        bool restart = false;
        if (v != nullptr)
        {
            switch (mode)
            {
                case NoteMode::Quantized: restart = t.note != v->note; break;
                case NoteMode::Glide:     restart = std::abs (off - v->startOffset) > glideRange; break;
                case NoteMode::Wave:      restart = false; break;
            }
            if (restart) v->releasing = true; // старый доигрывает, новый вступает — кроссфейд
        }
        if (v == nullptr || restart)
        {
            v = alloc();
            start (*v, t, off);
        }
        else
        {
            v->offsetTarget = off;
            v->panTarget = t.pan;
        }
        seen[v - voices] = true;
    }
    for (int i = 0; i < kMaxVoices; ++i)
        if (voices[i].used && ! voices[i].releasing && ! seen[i])
            voices[i].releasing = true;
}

float ShiftModule::read (const std::vector<float>& buf, double pos) const
{
    // линейная интерполяция в кольцевом буфере (pos — абсолютная позиция, может быть < 0)
    const double fl = std::floor (pos);
    const int i0 = (int) fl & mask;
    const int i1 = (i0 + 1) & mask;
    const float f = (float) (pos - fl);
    return buf[(size_t) i0] + (buf[(size_t) i1] - buf[(size_t) i0]) * f;
}

void ShiftModule::process (const float* inL, const float* inR, float* outL, float* outR, int n)
{
    for (int i = 0; i < n; ++i) outL[i] = outR[i] = 0.0f;
    if (bufL.empty()) return;

    // вход пишется в буфер всегда (даже без голосов) — новый голос сразу имеет историю
    const int start = writePos;
    for (int s = 0; s < n; ++s)
    {
        bufL[(size_t) ((start + s) & mask)] = inL[s];
        bufR[(size_t) ((start + s) & mask)] = inR[s];
    }
    writePos = (start + n) & mask;

    const double grain = std::clamp ((double) settings.grainMs, 10.0, 300.0) * 0.001 * sr;
    const double spreadPhase = 0.25 * std::clamp ((double) settings.spread, 0.0, 1.0);

    for (auto& v : voices)
    {
        if (! v.used) continue;
        const double envTarget = v.releasing ? 0.0 : 1.0;
        const double envCoef = v.releasing ? releaseCoef : attackCoef;

        for (int s = 0; s < n; ++s)
        {
            v.env = envTarget + (v.env - envTarget) * envCoef;
            v.offset = v.offsetTarget + (v.offset - v.offsetTarget) * offsetCoef;
            v.pan = v.panTarget + (v.pan - v.panTarget) * panCoef;

            const double ratio = std::pow (2.0, v.offset / 12.0);
            v.phase += (1.0 - ratio) / grain;
            v.phase -= std::floor (v.phase);

            const double now = (double) (start + s); // позиция только что записанного сэмпла
            auto tap = [&] (const std::vector<float>& buf, double ph)
            {
                ph -= std::floor (ph);
                const double pb = ph + 0.5 - std::floor (ph + 0.5);
                const double wa = std::sin (kPi * ph), wb = std::sin (kPi * pb);
                return read (buf, now - kMinDelay - ph * grain) * (float) (wa * wa)
                     + read (buf, now - kMinDelay - pb * grain) * (float) (wb * wb);
            };

            const float yl = tap (bufL, v.phase);
            const float yr = tap (bufR, v.phase + spreadPhase);

            const double a = (v.pan * 0.6 + 1.0) * 0.25 * kPi; // мягкая панорама по X тела
            const double gl = std::cos (a) * 1.4142, gr = std::sin (a) * 1.4142;
            outL[s] += (float) (yl * v.env * gl);
            outR[s] += (float) (yr * v.env * gr);
        }
        if (v.releasing && v.env < kSilent) v.used = false;
    }
}

void ShiftModule::releaseAll()
{
    for (auto& v : voices)
        if (v.used) v.releasing = true;
}

int ShiftModule::activeVoices() const
{
    int c = 0;
    for (const auto& v : voices)
        if (v.used && ! v.releasing) ++c;
    return c;
}

bool ShiftModule::isSounding() const
{
    for (const auto& v : voices)
        if (v.used) return true;
    return false;
}

} // namespace tb
