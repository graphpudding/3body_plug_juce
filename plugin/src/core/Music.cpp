#include "Music.h"

#include <algorithm>
#include <cstring>

namespace tb {

namespace {

struct ScaleDef { const char* name; int len; int steps[12]; };

const ScaleDef kScales[kNumScales] {
    { "Chromatic",        12, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
    { "Major",             7, { 0, 2, 4, 5, 7, 9, 11 } },
    { "Natural Minor",     7, { 0, 2, 3, 5, 7, 8, 10 } },
    { "Harmonic Minor",    7, { 0, 2, 3, 5, 7, 8, 11 } },
    { "Minor Pentatonic",  5, { 0, 3, 5, 7, 10 } },
    { "Major Pentatonic",  5, { 0, 2, 4, 7, 9 } },
    { "Whole Tone",        6, { 0, 2, 4, 6, 8, 10 } },
    { "Hirajoshi",         5, { 0, 2, 3, 7, 8 } },
    { "Blues",             6, { 0, 3, 5, 6, 7, 10 } },
    { "Dorian",            7, { 0, 2, 3, 5, 7, 9, 10 } },
    { "Phrygian",          7, { 0, 1, 3, 5, 7, 8, 10 } },
    { "Lydian",            7, { 0, 2, 4, 6, 7, 9, 11 } },
    { "Mixolydian",        7, { 0, 2, 4, 5, 7, 9, 10 } },
};

constexpr int kMinMidi = 21;  // A0
constexpr int kMaxMidi = 108; // C8

int floorDiv (int a, int b) { int q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) --q; return q; }

} // namespace

const char* scaleName (int idx)
{
    return (idx >= 0 && idx < kNumScales) ? kScales[idx].name : "?";
}

int scaleIndexByName (const char* name)
{
    for (int i = 0; i < kNumScales; ++i)
        if (std::strcmp (kScales[i].name, name) == 0)
            return i;
    return -1;
}

double bandWidth (double mass, double scale)
{
    return 0.5 * scale * std::cbrt (std::max (mass, 1e-6));
}

int ringToMidi (int ringIndex, int root, int scaleIdx)
{
    const ScaleDef& s = kScales[(scaleIdx >= 0 && scaleIdx < kNumScales) ? scaleIdx : 1];
    const int deg = ((ringIndex % s.len) + s.len) % s.len;
    const int oct = floorDiv (ringIndex, s.len);
    return std::clamp (root + oct * 12 + s.steps[deg], kMinMidi, kMaxMidi);
}

int maxRingIndex (int root, int scaleIdx)
{
    const ScaleDef& s = kScales[(scaleIdx >= 0 && scaleIdx < kNumScales) ? scaleIdx : 1];
    int k = 0;
    while (root + ((k + 1) / s.len) * 12 + s.steps[(k + 1) % s.len] <= kMaxMidi)
        ++k;
    return k;
}

double effectiveFieldRadius (double mass, double bandScale, double fieldRadius, int root, int scaleIdx)
{
    const double w = bandWidth (mass, bandScale);
    return std::min (fieldRadius, (maxRingIndex (root, scaleIdx) + 1) * w);
}

int scaleLength (int scaleIdx)
{
    return kScales[(scaleIdx >= 0 && scaleIdx < kNumScales) ? scaleIdx : 1].len;
}

void fitOctaveFields (BodySystem& sys)
{
    double far[kMaxBodies] {};
    for (int i = 0; i < sys.count; ++i)
    {
        if (sys[i].role != Role::Extractor) continue;
        int best = -1;
        double bestD = 1e300;
        for (int c = 0; c < sys.count; ++c)
        {
            if (c == i || sys[c].role != Role::Carrier) continue;
            const double d = (sys[i].position - sys[c].position).length();
            if (d < bestD) { bestD = d; best = c; }
        }
        if (best >= 0) far[best] = std::max (far[best], bestD);
    }
    for (int c = 0; c < sys.count; ++c)
    {
        if (sys[c].role != Role::Carrier) continue;
        if (far[c] <= 0) // извлекателей рядом нет — по самому дальнему телу
            for (int j = 0; j < sys.count; ++j)
                if (j != c) far[c] = std::max (far[c], (sys[j].position - sys[c].position).length());
        sys[c].octaveField = far[c] > 0 ? 1.25 * far[c] : 0.0;
    }
}

void midiToColor (int midi, float rgb[3])
{
    const double t = (double) (midi - kMinMidi) / (kMaxMidi - kMinMidi);
    const double h = (1 - t) * 260 / 360.0, s = 0.7, l = 0.6;
    const double a = s * std::min (l, 1 - l);
    auto f = [&] (double n)
    {
        const double k = std::fmod (n + h * 12, 12.0);
        return l - a * std::max (-1.0, std::min (k - 3, std::min (9 - k, 1.0)));
    };
    rgb[0] = (float) f (0); rgb[1] = (float) f (8); rgb[2] = (float) f (4);
}

int resolveScale (const Body& b, const MusicParams& p)
{
    return (b.scale >= 0 && b.scale < kNumScales) ? b.scale : p.defaultScale;
}

void computeMusic (const BodySystem& sys, const MusicParams& p, MusicFrame& out)
{
    out.numTargets = 0;

    const double field = std::max (p.fieldRadius, 1e-3);

    for (int i = 0; i < sys.count; ++i)
    {
        const Body& b = sys[i];
        if (b.role != Role::Extractor)
            continue;

        const float pan = (float) std::clamp (b.position.x / field, -1.0, 1.0);
        int played = 0;

        for (int c = 0; c < sys.count; ++c)
        {
            const Body& carrier = sys[c];
            if (c == i || carrier.role != Role::Carrier)
                continue;
            const int scale = resolveScale (carrier, p);
            const double d = (b.position - carrier.position).length();
            if (d > effectiveFieldRadius (carrier.mass, p.bandScale, field, p.root, scale))
                continue;

            const double w = bandWidth (carrier.mass, p.bandScale);
            const int k = (int) std::floor (d / w);
            const double f = d / w - k;
            const int nK = ringToMidi (k, p.root, scale);
            const int nK1 = ringToMidi (k + 1, p.root, scale);

            if (out.numTargets < kMaxTargets)
            {
                VoiceTarget& t = out.targets[out.numTargets++];
                t.key = voiceKey (i, c);
                t.note = nK;
                t.pitch = (float) (nK + f * (nK1 - nK));
                t.pan = pan;
            }

            ++played;
        }

        if (played == 0 && out.numTargets < kMaxTargets)
        {
            VoiceTarget& t = out.targets[out.numTargets++];
            t.key = voiceKey (i, kVoidSource);
            t.note = p.voidNote;
            t.pitch = (float) p.voidNote;
            t.pan = pan;
        }
    }
}

} // namespace tb
