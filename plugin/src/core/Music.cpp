#include "Music.h"

#include <algorithm>
#include <cstring>
#include <cstdio>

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
    // ── добавлено позже (в меню стоят по разделам, см. MidiPanel) ──
    { "Melodic Minor",     7, { 0, 2, 3, 5, 7, 9, 11 } },
    { "Locrian",           7, { 0, 1, 3, 5, 6, 8, 10 } },
    { "Lydian Dominant",   7, { 0, 2, 4, 6, 7, 9, 10 } },
    { "Diminished",        8, { 0, 2, 3, 5, 6, 8, 9, 11 } },
    { "Augmented",         6, { 0, 3, 4, 7, 8, 11 } },
    { "Hijaz",             7, { 0, 1, 4, 5, 7, 8, 10 } },   // арабский / фригийский доминантовый
    { "Byzantine",         7, { 0, 1, 4, 5, 7, 8, 11 } },   // двойной гармонический
    { "Hungarian Minor",   7, { 0, 2, 3, 6, 7, 8, 11 } },
    { "Persian",           7, { 0, 1, 4, 5, 6, 8, 11 } },
    { "In Sen",            5, { 0, 1, 5, 7, 10 } },         // японские пентатоники
    { "Iwato",             5, { 0, 1, 5, 6, 10 } },
    { "Kumoi",             5, { 0, 2, 3, 7, 9 } },
    { "Yo",                5, { 0, 2, 5, 7, 9 } },
    { "Pelog",             5, { 0, 1, 3, 7, 8 } },          // гамелан (приближение в 12 полутонах)
    { "Chinese",           5, { 0, 4, 6, 7, 11 } },
    { "Egyptian",          5, { 0, 2, 5, 7, 10 } },
    { "Prometheus",        6, { 0, 2, 4, 6, 9, 10 } },
    { "Fifths",            2, { 0, 7 } },                   // созвучия: кольца играют ноты одного аккорда
    { "Major Triad",       3, { 0, 4, 7 } },
    { "Minor Triad",       3, { 0, 3, 7 } },
    { "Major 7",           4, { 0, 4, 7, 11 } },
    { "Minor 7",           4, { 0, 3, 7, 10 } },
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
        if (sys.presetFields && sys[c].octaveField > 0) continue; // поле задал сценарий (вся орбита, не стартовая точка)
        if (far[c] <= 0) // извлекателей рядом нет — по самому дальнему телу
            for (int j = 0; j < sys.count; ++j)
                if (j != c) far[c] = std::max (far[c], (sys[j].position - sys[c].position).length());
        sys[c].octaveField = far[c] > 0 ? 1.25 * far[c] : 0.0;
    }
}

double RingLayout::ringAt (double d) const
{
    if (d <= edge[0]) return 0.0;
    for (int k = 0; k <= last; ++k)
        if (d < edge[k + 1])
            return k + (d - edge[k]) / std::max (1e-12, edge[k + 1] - edge[k]);
    return last + 1.0;
}

int fieldScaleSteps (int scale, std::uint16_t customMask, int defaultScale, int steps[12])
{
    int n = 0;
    if (scale == kCustomScale)
    {
        for (int b = 0; b < 12; ++b)
            if (customMask & (1u << b)) steps[n++] = b;
        if (n == 0) steps[n++] = 0; // пустой лад — одна тоника
        return n;
    }
    const ScaleDef& s = kScales[(scale >= 0 && scale < kNumScales) ? scale
                              : (defaultScale >= 0 && defaultScale < kNumScales ? defaultScale : 4)];
    for (int i = 0; i < s.len; ++i) steps[n++] = s.steps[i];
    return n;
}

RingLayout makeRingLayout (const FieldNotes& n, int scale, double radius, double inner, int globalRoot, int defaultScale)
{
    RingLayout L;
    int steps[12];
    const int len = fieldScaleSteps (scale, n.customMask, defaultScale, steps);
    const int octaves = std::clamp (n.octaves, 1, 4);
    L.last = std::min (len * octaves, kMaxRings - 1);
    const int root = (n.root >= 0 ? n.root : globalRoot) + 12 * std::clamp (n.shift, -2, 2);
    for (int k = 0; k <= L.last; ++k)
    {
        const int kk = n.inverted ? L.last - k : k;
        const int note = root + 12 * (kk / len) + steps[kk % len];
        L.note[k] = std::clamp (note, kMinMidi, kMaxMidi);
    }

    // границы: y(x) по кривой Безье (0,0)–(x1,y1)–(x2,y2)–(1,1), x = номер границы / число колец
    constexpr int kSamples = 96;
    double cx[kSamples + 1], cy[kSamples + 1];
    for (int i = 0; i <= kSamples; ++i)
    {
        const double t = (double) i / kSamples, u = 1 - t;
        const double b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
        cx[i] = b1 * n.curve[0] + b2 * n.curve[2] + b3;
        cy[i] = b1 * n.curve[1] + b2 * n.curve[3] + b3;
        if (i > 0) { cx[i] = std::max (cx[i], cx[i - 1]); cy[i] = std::max (cy[i], cy[i - 1]); } // загиб назад — выпрямить
    }
    cx[kSamples] = cy[kSamples] = 1;
    auto yAt = [&] (double x)
    {
        int i = 1;
        while (i < kSamples && cx[i] < x) ++i;
        const double dx = cx[i] - cx[i - 1];
        return dx > 1e-12 ? cy[i - 1] + (cy[i] - cy[i - 1]) * (x - cx[i - 1]) / dx : cy[i];
    };
    const int rings = L.last + 1;
    double w[kMaxRings], sum = 0;
    double prev = 0;
    for (int k = 0; k < rings; ++k)
    {
        const double y = yAt ((double) (k + 1) / rings);
        w[k] = std::max (y - prev, 0.15 / rings); // самое узкое — не меньше 15 % средней
        prev = y;
        sum += w[k];
    }
    // минимум держится и после нормировки: лишнее снимается с широких колец
    for (int it = 0; it < 12; ++it)
    {
        double total = 0;
        for (int k = 0; k < rings; ++k) total += w[k];
        for (int k = 0; k < rings; ++k) w[k] = std::max (w[k] / total, 0.15 / rings);
    }
    sum = 0;
    for (int k = 0; k < rings; ++k) sum += w[k];
    const double span = std::max (0.0, radius - inner);
    L.edge[0] = inner;
    for (int k = 0; k < rings; ++k)
        L.edge[k + 1] = L.edge[k] + span * w[k] / sum;
    L.edge[rings] = std::max (radius, inner);
    return L;
}

void fitSpaceField (BodySystem& sys)
{
    double far = 0;
    for (int i = 0; i < sys.count; ++i)
        far = std::max (far, sys[i].position.length() + (sys[i].role == Role::Carrier ? octaveFieldRadius (sys[i]) : 0.0));
    sys.space.octaveField = far > 0 ? 1.15 * far : 0.0;
    sys.space.role = Role::Carrier;
    sys.space.radius = 0; // кольца — от самого центра
    std::snprintf (sys.space.name, sizeof (sys.space.name), "Space");
    sys.space.color[0] = sys.space.color[1] = 0.85f; sys.space.color[2] = 0.9f;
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
