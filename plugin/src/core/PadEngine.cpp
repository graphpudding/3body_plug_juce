#include "PadEngine.h"

#include <algorithm>

namespace tb {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kCoefInterval = 16; // пересчёт коэффициентов фильтров раз в N сэмплов
constexpr double kSilent = 1e-5;  // −100 дБ — голос можно освобождать

double midiToHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }
} // namespace

void PadEngine::prepare (double sampleRate)
{
    sr = sampleRate > 0 ? sampleRate : 48000;
    setParams (params);
    reset();
}

void PadEngine::reset()
{
    for (auto& v : voices)
        v = Voice {};
}

void PadEngine::setParams (const PadParams& p)
{
    const bool timbreChanged = std::abs (p.decaySeconds - params.decaySeconds) > 0
                            || std::abs (p.brightness - params.brightness) > 0
                            || std::abs (p.focus - params.focus) > 0;
    params = p;
    if (timbreChanged)
        for (auto& v : voices)
            v.coefDirty = true;
    const double att = std::max (p.attackSeconds, 0.001);
    const double rel = std::max (p.releaseSeconds, 0.01);
    attackCoef = std::exp (-3.0 / (att * sr));   // ~95 % к концу атаки
    releaseCoef = std::exp (-6.9 / (rel * sr));  // −60 дБ к концу релиза
    glideCoef16 = std::exp (-(double) kCoefInterval / (0.03 * sr)); // высота ~30 мс, шаг = kCoefInterval
    panCoef = std::exp (-1.0 / (0.05 * sr));

    // Brightness: вес гармоники h ~ h^(-p), p от 2.5 (тёмно) до 0 (ровно).
    const double slope = 2.5 * (1.0 - std::clamp (p.brightness, 0.0, 1.0));
    double sum2 = 0;
    for (int h = 0; h < kPartials; ++h)
    {
        harmonicWeights[h] = std::pow ((double) (h + 1), -slope);
        sum2 += harmonicWeights[h] * harmonicWeights[h];
    }
    const double norm = 1.0 / std::sqrt (sum2);
    for (auto& w : harmonicWeights) w *= norm;
}

PadEngine::Voice* PadEngine::findVoice (std::uint32_t key)
{
    for (auto& v : voices)
        if (v.used && ! v.releasing && v.key == key)
            return &v;
    return nullptr;
}

PadEngine::Voice* PadEngine::allocVoice()
{
    for (auto& v : voices)
        if (! v.used)
            return &v;

    // Свободных нет: забираем самый тихий затухающий, иначе самый тихий вообще.
    Voice* best = nullptr;
    for (auto& v : voices)
        if (v.releasing && (best == nullptr || v.env < best->env))
            best = &v;
    if (best == nullptr)
        for (auto& v : voices)
            if (best == nullptr || v.env < best->env)
                best = &v;
    return best;
}

void PadEngine::startVoice (Voice& v, const VoiceTarget& t)
{
    v = Voice {};
    v.used = true;
    v.key = t.key;
    v.note = t.note;
    const double p = params.mode == NoteMode::Quantized ? (double) t.note : (double) t.pitch;
    v.startNote = (float) p;
    v.pitch = v.pitchTarget = p;
    v.pan = v.panTarget = t.pan;
    updateCoefficients (v);
}

void PadEngine::updateCoefficients (Voice& v)
{
    // Decay → полоса резонатора: B ≈ ln(1000)/(π·T60) Гц, Q = f / B.
    const double t60 = std::max (params.decaySeconds, 0.05);
    const double bw = 6.9078 / (kPi * t60);
    // Узкая полоса на широкополосном входе звучит тихо — частично компенсируем.
    // Ring: узкая полоса на широкополосном входе звучит тихо — частично компенсируем.
    // Color: широкая полоса (Q ≈ 3, ~1/2 октавы) пропускает вход как есть — без компенсации.
    // Между ними — интерполяция в логарифме (и Q, и компенсации).
    const double focus = std::clamp (params.focus, 0.0, 1.0);
    constexpr double kColorGain = 2.82; // +9 дБ: Color пропускает только полосы аккорда — тише входа
    const double makeup = std::pow (kColorGain, 1.0 - focus) * std::pow (std::pow (sr / (kPi * bw), 0.3), focus);
    constexpr double kColorQ = 3.0;
    const double f0 = midiToHz (v.pitch);

    for (int h = 0; h < kPartials; ++h)
    {
        Partial& pt = v.partials[h];
        const double f = f0 * (h + 1);
        if (f >= 0.45 * sr)
        {
            pt.on = false;
            pt.ic1 = pt.ic2 = 0;
            continue;
        }
        const double qRing = std::clamp (f / bw, 0.7, 40000.0);
        const double q = std::exp (std::log (kColorQ) + focus * (std::log (qRing) - std::log (kColorQ)));
        const double g = std::tan (kPi * f / sr);
        pt.k = 1.0 / q;
        pt.a1 = 1.0 / (1.0 + g * (g + pt.k));
        pt.a2 = g * pt.a1;
        pt.a3 = g * pt.a2;
        pt.gain = harmonicWeights[h] * makeup;
        pt.on = true;
    }
    v.coefCountdown = kCoefInterval;
}

void PadEngine::update (const VoiceTarget* targets, int numTargets)
{
    bool seen[kMaxVoices] {};

    for (int i = 0; i < numTargets; ++i)
    {
        const VoiceTarget& t = targets[i];
        Voice* v = findVoice (t.key);

        bool restart = false;
        if (v != nullptr)
        {
            switch (params.mode)
            {
                case NoteMode::Quantized: restart = (t.note != v->note); break;
                case NoteMode::Glide:     restart = std::abs (t.pitch - v->startNote) > params.glideRange; break;
                case NoteMode::Wave:      restart = false; break;
            }
            if (restart)
                v->releasing = true; // старый доигрывает хвост
        }

        if (v == nullptr || restart)
        {
            v = allocVoice();
            startVoice (*v, t);
        }
        else
        {
            v->pitchTarget = params.mode == NoteMode::Quantized ? (double) t.note : (double) t.pitch;
            v->panTarget = t.pan;
        }

        seen[v - voices] = true;
    }

    for (int i = 0; i < kMaxVoices; ++i)
    {
        Voice& v = voices[i];
        if (v.used && ! v.releasing && ! seen[i])
            v.releasing = true;
        v.age += 1;
    }
}

void PadEngine::process (const float* in, float* outL, float* outR, int n)
{
    for (auto& v : voices)
    {
        if (! v.used)
            continue;

        const double envTarget = v.releasing ? 0.0 : 1.0;
        const double envCoef = v.releasing ? releaseCoef : attackCoef;
        double gl = 0, gr = 0;
        auto updatePan = [&]
        {
            const double a = (v.pan + 1.0) * 0.25 * kPi; // равномощная панорама
            gl = std::cos (a);
            gr = std::sin (a);
        };
        updatePan();

        for (int s = 0; s < n; ++s)
        {
            v.env = envTarget + (v.env - envTarget) * envCoef;
            v.pan = v.panTarget + (v.pan - v.panTarget) * panCoef;

            if (--v.coefCountdown <= 0)
            {
                if (v.coefDirty || std::abs (v.pitch - v.pitchTarget) > 1e-6)
                {
                    v.pitch = v.pitchTarget + (v.pitch - v.pitchTarget) * glideCoef16;
                    v.coefDirty = false;
                    updateCoefficients (v);
                }
                else
                {
                    v.coefCountdown = kCoefInterval;
                }
                updatePan();
            }

            const double x = in[s];
            double y = 0;
            for (auto& pt : v.partials)
            {
                if (! pt.on)
                    continue;
                // TPT SVF (Andrew Simper), нормированный bandpass: k·v1, пик = 1
                const double v3 = x - pt.ic2;
                const double v1 = pt.a1 * pt.ic1 + pt.a2 * v3;
                const double v2 = pt.ic2 + pt.a2 * pt.ic1 + pt.a3 * v3;
                pt.ic1 = 2 * v1 - pt.ic1;
                pt.ic2 = 2 * v2 - pt.ic2;
                y += pt.k * v1 * pt.gain;
            }

            y *= v.env;
            outL[s] += (float) (y * gl);
            outR[s] += (float) (y * gr);
        }

        if (v.releasing && v.env < kSilent)
            v.used = false;
    }
}

void PadEngine::releaseAll()
{
    for (auto& v : voices)
        if (v.used)
            v.releasing = true;
}

int PadEngine::activeVoices() const
{
    int n = 0;
    for (const auto& v : voices)
        if (v.used && ! v.releasing)
            ++n;
    return n;
}

} // namespace tb

namespace tb {
bool PadEngine::anyVoice() const
{
    for (const auto& v : voices)
        if (v.used)
            return true;
    return false;
}
} // namespace tb
