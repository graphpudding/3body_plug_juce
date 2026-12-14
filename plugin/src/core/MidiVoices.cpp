#include "MidiVoices.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tb {

namespace {
constexpr double kSpeedPeakSeconds = 20.0; // за сколько «забывается» максимум скорости для CC
constexpr int kMpeFirst = 2, kMpeLast = 16;

int ccFrom01 (double v) { return std::clamp ((int) std::lround (v * 127.0), 0, 127); }
} // namespace

double snappedPitch (double ringCoord, int root, int scaleIdx, double snap)
{
    // центр кольца k (x = k + 0.5) — нота k; переход между центрами
    const double u = ringCoord - 0.5;
    if (u <= 0)
        return ringToMidi (0, root, scaleIdx);
    const int j = (int) std::floor (u);
    const double g = u - j;
    snap = std::clamp (snap, 0.0, 1.0);
    const double width = 1.0 - 0.92 * snap;                  // доля пути, на которой идёт переход
    double s = std::clamp ((g - 0.5) / width + 0.5, 0.0, 1.0);
    s += snap * (s * s * (3.0 - 2.0 * s) - s);               // скруглить углы перехода
    const int a = ringToMidi (j, root, scaleIdx), b = ringToMidi (j + 1, root, scaleIdx);
    return a + s * (b - a);
}

double snappedPitch (double ringCoord, const RingLayout& rings, double snap)
{
    const double u = std::min (ringCoord, rings.last + 0.5) - 0.5;
    if (u <= 0)
        return rings.noteAt (0);
    const int j = (int) std::floor (u);
    const double g = u - j;
    snap = std::clamp (snap, 0.0, 1.0);
    const double width = 1.0 - 0.92 * snap;
    double s = std::clamp ((g - 0.5) / width + 0.5, 0.0, 1.0);
    s += snap * (s * s * (3.0 - 2.0 * s) - s);
    const int a = rings.noteAt (j), b = rings.noteAt (j + 1);
    return a + s * (b - a);
}

int bendValue (double semitones, int range)
{
    const double r = std::max (1, range);
    return std::clamp ((int) std::lround (8192.0 + semitones / r * 8192.0), 0, 16383);
}

namespace {
// Раскладка каналов с заданными флагами Split (без проверки на 16).
int layoutChannels (const BodySystem& sys, const bool* split, ChannelMap* out)
{
    int carriers[kMaxBodies], nc = 0;
    for (int c = 0; c < sys.count; ++c)
        if (sys[c].role == Role::Carrier) carriers[nc++] = c;
    int ch = 1;
    for (int i = 0; i < sys.count; ++i)
    {
        if (sys[i].role != Role::Extractor) continue;
        if (split[i])
        {
            for (int k = 0; k < nc; ++k)
            {
                if (out != nullptr) out->field[i][carriers[k]] = ch;
                ++ch;
            }
            if (out != nullptr) { out->space[i] = ch; out->split[i] = true; }
            ++ch;
        }
        else
        {
            if (out != nullptr) out->single[i] = ch;
            ++ch;
        }
    }
    return ch - 1;
}
} // namespace

bool ChannelMap::operator== (const ChannelMap& o) const
{
    return used == o.used && std::equal (std::begin (single), std::end (single), std::begin (o.single))
        && std::equal (std::begin (space), std::end (space), std::begin (o.space))
        && std::equal (std::begin (split), std::end (split), std::begin (o.split))
        && std::equal (&field[0][0], &field[0][0] + kMaxBodies * kMaxBodies, &o.field[0][0]);
}

ChannelMap makeChannelMap (const BodySystem& sys)
{
    bool split[kMaxBodies] {};
    for (int i = 0; i < sys.count; ++i)
        split[i] = sys[i].role == Role::Extractor && sys[i].splitChannels;
    // не влезает в 16 — снять Split с последних (роли сменились, а флаги остались)
    for (int i = sys.count - 1; i >= 0 && layoutChannels (sys, split, nullptr) > 16; --i)
        split[i] = false;
    ChannelMap m;
    m.used = layoutChannels (sys, split, &m);
    if (m.used > 16) // извлекателей больше 16 — лишние без канала
    {
        for (int i = 0; i < sys.count; ++i)
            if (m.single[i] > 16) m.single[i] = 0;
        m.used = 16;
    }
    return m;
}

int channelsNeeded (const BodySystem& sys, int body, bool split)
{
    bool flags[kMaxBodies] {};
    for (int i = 0; i < sys.count; ++i)
        flags[i] = sys[i].role == Role::Extractor && (i == body ? split : sys[i].splitChannels);
    return layoutChannels (sys, flags, nullptr);
}

void MidiVoices::reset()
{
    for (auto& v : voices) v = {};
    for (auto& i : infos) i = {};
    for (auto& s : speedPeak) s = 0;
    for (auto& c : channelRange) c = 0;
    for (auto& c : channelBend) c = 0;
    for (auto& c : channelReleasedAt) c = 0;
    std::memset (noteRefs, 0, sizeof (noteRefs));
    clock = 0;
    configured = false;
    haveMap = false;
}

void MidiVoices::allNotesOff (MidiEventList& out)
{
    for (int ch = 1; ch <= 16; ++ch)
    {
        for (int n = 0; n < 128; ++n)
            if (noteRefs[ch][n] > 0)
                out.push (MidiEvent::NoteOff, ch, n, 0);
        if (channelBend[ch] != 0 && channelBend[ch] != 8192)
            out.push (MidiEvent::PitchBend, ch, 8192);
        channelBend[ch] = 8192;
    }
    for (auto& v : voices)
        if (v.used) channelReleasedAt[v.channel] = clock;
    for (auto& v : voices) v = {};
    std::memset (noteRefs, 0, sizeof (noteRefs));
    for (auto& i : infos) i = {};
}

int MidiVoices::activeNotes() const
{
    int n = 0;
    for (const auto& v : voices)
        if (v.used && v.note >= 0) ++n;
    return n;
}

int MidiVoices::collectTargets (const BodySystem& sys, const MidiVoiceParams& p, Target* out) const
{
    int n = 0;
    const double field = std::max (p.fieldRadius, 1e-3);
    MusicParams mp;
    mp.defaultScale = p.defaultScale;

    for (int i = 0; i < sys.count && n < kMaxVoices; ++i)
    {
        const Body& b = sys[i];
        if (b.role != Role::Extractor || (p.muteMask >> i) & 1u) continue;
        const double speed = b.velocity.length();
        const int first = n;

        for (int c = 0; c < sys.count && n < kMaxVoices; ++c)
        {
            const Body& carrier = sys[c];
            if (c == i || carrier.role != Role::Carrier) continue;
            const int scale = resolveScale (carrier, mp);
            const double d = (b.position - carrier.position).length();
            const double octR = octaveFieldRadius (carrier);
            const bool octave = p.octave && octR > 0;
            const double eff = octave ? octR : effectiveFieldRadius (carrier.mass, p.bandScale, field, p.root, scale);
            if (d > eff) continue;

            Target t;
            t.key = voiceKey (i, c);
            t.body = i;
            t.carrier = c;
            t.source = c;
            t.root = p.root;
            t.scale = scale;
            if (octave)
            {
                t.layout = c;
                t.ring = layouts[c].ringAt (d);
                t.lastRing = layouts[c].last;
            }
            else
            {
                t.ring = d / bandWidth (carrier.mass, p.bandScale);
                t.lastRing = maxRingIndex (p.root, scale);
            }
            t.proximity = eff > 0 ? 1.0 - d / eff : 0.0;
            t.speed = speed;
            out[n++] = t;
        }

        // Space: вне полей носителей (или поверх них — Over)
        const bool inField = n > first;
        if (p.octave && sys.spaceMode != SpaceMode::Off && (sys.spaceOver || ! inField))
        {
            if (sys.spaceMode == SpaceMode::Sequence && layouts[kSpaceLayout].valid() && n < kMaxVoices)
            {
                const auto& L = layouts[kSpaceLayout];
                const double d = b.position.length();
                if (d <= L.edge[L.last + 1])
                {
                    Target t;
                    t.key = voiceKey (i, kSpaceSource);
                    t.body = i;
                    t.source = kSpaceSource;
                    t.layout = kSpaceLayout;
                    t.ring = L.ringAt (d);
                    t.lastRing = L.last;
                    t.proximity = 0.5 * (1.0 - d / L.edge[L.last + 1]); // канал ведёт, только если нет носителя
                    t.speed = speed;
                    out[n++] = t;
                }
            }
            else if (sys.spaceMode == SpaceMode::Fill)
            {
                const auto& sn = sys.space.notes;
                const int root = (sn.root >= 0 ? sn.root : p.root) + 12 * std::clamp (sn.shift, -2, 2);
                for (int k = 0; k < 12 && n < kMaxVoices; ++k)
                    if ((sn.chordMask >> k) & 1u)
                    {
                        Target t;
                        t.key = voiceKey (i, kSpaceChordSource + k);
                        t.body = i;
                        t.source = kSpaceChordSource + k;
                        t.pitch = std::clamp (root + k, 0, 127);
                        t.isVoid = true;
                        t.chord = true;
                        t.proximity = -1.0; // бенд канала ведёт поле, а не аккорд
                        t.speed = speed;
                        out[n++] = t;
                    }
            }
        }

        if (n == first && p.outside == OutsideMode::VoidNote
            && (b.voidNote >= 0 || p.voidNote >= 0)) // ни своей, ни общей ноты — гаснет
        {
            Target t;
            t.key = voiceKey (i, kVoidSource);
            t.body = i;
            t.source = kVoidSource;
            t.pitch = b.voidNote >= 0 ? b.voidNote : p.voidNote;
            t.speed = speed;
            t.isVoid = true;
            out[n++] = t;
        }
    }
    for (int k = 0; k < n; ++k) // сдвиг нот извлекателя (октавы, транспонирование)
        if (out[k].body >= 0 && out[k].body < sys.count)
        {
            const auto& b = sys[out[k].body];
            const int src = out[k].source;
            out[k].transpose = std::clamp (b.transpose + (src >= 0 && src < kMaxBodies ? (int) b.transposeBy[src] : 0), -48, 48);
        }
    return n;
}

int MidiVoices::noteOf (const Target& t, int ring) const
{
    return t.layout >= 0 ? layouts[t.layout].noteAt (ring) : ringToMidi (ring, t.root, t.scale);
}

MidiVoices::Voice* MidiVoices::findVoice (std::uint32_t key)
{
    for (auto& v : voices)
        if (v.used && v.key == key) return &v;
    return nullptr;
}

int MidiVoices::allocateChannel (const MidiVoiceParams& p, const Target& t) const
{
    if (p.mode == MidiOutMode::Channels)
        return t.channel >= 1 && t.channel <= 16 ? t.channel : -1;

    bool busy[17] {};
    for (const auto& v : voices)
        if (v.used) busy[v.channel] = true;
    int best = -1;
    for (int ch = kMpeFirst; ch <= kMpeLast; ++ch)
        if (! busy[ch] && (best < 0 || channelReleasedAt[ch] < channelReleasedAt[best]))
            best = ch;
    return best;
}

void MidiVoices::sendRpn (int channel, int rpnLsb, int value, MidiEventList& out)
{
    out.push (MidiEvent::Controller, channel, 101, 0);
    out.push (MidiEvent::Controller, channel, 100, rpnLsb);
    out.push (MidiEvent::Controller, channel, 6, std::clamp (value, 0, 127));
    out.push (MidiEvent::Controller, channel, 38, 0);
    out.push (MidiEvent::Controller, channel, 101, 127); // RPN null — чтобы случайный CC6 ничего не сломал
    out.push (MidiEvent::Controller, channel, 100, 127);
}

void MidiVoices::ensureConfig (const MidiVoiceParams& p, MidiEventList& out)
{
    if (p.mode == MidiOutMode::Mpe && ! configured)
    {
        sendRpn (1, 6, kMpeLast - kMpeFirst + 1, out); // MPE Configuration Message: нижняя зона, 15 каналов
        configured = true;
    }
    // диапазон бенда меняли — сообщить звучащим каналам
    for (auto& v : voices)
        if (v.used && channelRange[v.channel] != p.bendRange)
        {
            sendRpn (v.channel, 0, p.bendRange, out);
            channelRange[v.channel] = p.bendRange;
            channelBend[v.channel] = 0;
        }
}

void MidiVoices::sendChannelBend (int channel, int value, MidiEventList& out, int body)
{
    if (body >= 0) channelBody[channel] = body;
    if (channelBend[channel] != value)
    {
        out.push (MidiEvent::PitchBend, channel, value, 0, channelBody[channel]);
        channelBend[channel] = value;
    }
}

// Бенд внутри кольца: непрерывная высота минус нажатая нота, не дальше ±bendRange.
void MidiVoices::sendBend (Voice& v, const MidiVoiceParams& p, MidiEventList& out)
{
    // встроенный звук: у каждого голоса (тело + поле) своя подтяжка — при любом режиме MIDI
    if (p.soundEvents && v.note >= 0)
    {
        const double r = std::max (1, p.bendRange);
        const int value = bendValue (v.isVoid ? 0.0 : std::clamp (v.pitch - v.note, -r, r), p.bendRange);
        if (value != v.soundBend)
        {
            out.pushSound (MidiEvent::PitchBend, value, 0, v.body, v.source);
            v.soundBend = value;
        }
    }
    // Channels: ноты созвучия на одном канале — бенд ведёт ближний носитель; MPE — у каждой свой
    if (v.note < 0 || (! v.primary && p.mode != MidiOutMode::Mpe)) return;
    const double r = std::max (1, p.bendRange);
    const double semis = v.isVoid ? 0.0 : std::clamp (v.pitch - v.note, -r, r);
    sendChannelBend (v.channel, bendValue (semis, p.bendRange), out, v.body);
}

void MidiVoices::startNote (Voice& v, int note, const MidiVoiceParams& p, MidiEventList& out)
{
    if (channelRange[v.channel] != p.bendRange)
    {
        sendRpn (v.channel, 0, p.bendRange, out); // синт, понимающий RPN 0, сам выставит диапазон
        channelRange[v.channel] = p.bendRange;
        channelBend[v.channel] = 0;
    }
    v.note = std::clamp (note, 0, 127);
    sendBend (v, p, out); // бенд — до ноты, чтобы она сразу зазвучала на нужной высоте
    auto& refs = noteRefs[v.channel][v.note];
    if (refs == 0)
        out.push (MidiEvent::NoteOn, v.channel, v.note, std::clamp (p.velocity, 1, 127), v.body);
    if (refs < 255) ++refs;
    if (p.soundEvents)
    {
        out.pushSound (MidiEvent::NoteOn, v.note, std::clamp (p.velocity, 1, 127), v.body, v.source);
        v.soundOn = true;
    }
}

void MidiVoices::stopNote (Voice& v, MidiEventList& out)
{
    if (v.note >= 0)
    {
        auto& refs = noteRefs[v.channel][v.note];
        if (refs > 0 && --refs == 0)
            out.push (MidiEvent::NoteOff, v.channel, v.note, 0, v.body);
        if (v.soundOn) out.pushSound (MidiEvent::NoteOff, v.note, 0, v.body, v.source);
    }
    v.soundOn = false;
    v.note = -1;
}

void MidiVoices::update (const BodySystem& sys, const MidiVoiceParams& p, double dt, MidiEventList& out)
{
    clock += dt;

    if (p.mode != lastMode)
    {
        allNotesOff (out);
        configured = false;
        lastMode = p.mode;
    }
    ensureConfig (p, out);

    const double peakDecay = std::exp (-dt / kSpeedPeakSeconds);
    for (int i = 0; i < sys.count; ++i)
        speedPeak[i] = std::max (sys[i].velocity.length(), speedPeak[i] * peakDecay);

    // раскладки полей на этот тик (носители и Space)
    if (p.octave)
    {
        for (int c = 0; c < sys.count; ++c)
            if (sys[c].role == Role::Carrier && octaveFieldRadius (sys[c]) > 0)
                layouts[c] = makeRingLayout (sys[c], p.root, p.defaultScale);
        if (sys.spaceMode == SpaceMode::Sequence)
            layouts[kSpaceLayout] = makeRingLayout (sys.space.notes, sys.space.scale, octaveFieldRadius (sys.space), 0.0,
                                                    p.root, p.defaultScale);
        else
            layouts[kSpaceLayout] = {};
    }

    // раскладка каналов сменилась (Split, роли, сценарий) — сначала погасить всё на старых каналах
    const ChannelMap map = makeChannelMap (sys);
    if (haveMap && p.mode == MidiOutMode::Channels && map != channelMap)
        allNotesOff (out);
    channelMap = map;
    haveMap = true;

    Target targets[kMaxVoices];
    const int n = collectTargets (sys, p, targets);

    // каналы и кто ведёт бенд канала: ближний к носителю голос на этом канале (аккорд Space — последним)
    for (int k = 0; k < n; ++k)
        targets[k].channel = p.mode == MidiOutMode::Channels ? channelMap.of (targets[k].body, targets[k].source) : 0;
    for (int k = 0; k < n; ++k)
    {
        bool lead = true;
        if (p.mode == MidiOutMode::Channels)
            for (int j = 0; j < n && lead; ++j)
                if (j != k && targets[j].channel == targets[k].channel
                    && (targets[j].proximity > targets[k].proximity || (targets[j].proximity == targets[k].proximity && j < k)))
                    lead = false;
        targets[k].primary = lead;
    }

    for (auto& v : voices) v.seen = false;

    const double glideCoef = p.glideSeconds > 1e-4 ? 1.0 - std::exp (-dt / p.glideSeconds) : 1.0;

    // ушедшие голоса — сначала, чтобы новые ноты на том же канале встали уже после note off
    for (auto& v : voices)
        if (v.used)
        {
            bool alive = false;
            for (int k = 0; k < n && ! alive; ++k)
                alive = targets[k].key == v.key && (p.mode != MidiOutMode::Channels || targets[k].channel == v.channel);
            if (! alive)
            {
                stopNote (v, out);
                channelReleasedAt[v.channel] = clock;
                v = {};
            }
        }

    for (int k = 0; k < n; ++k)
    {
        const Target& t = targets[k];
        Voice* v = findVoice (t.key);
        bool fresh = false;

        // кольцо — с гистерезисом: смена ноты, только когда тело заметно зашло в соседнее кольцо
        auto ringOf = [&] (double x) { return std::clamp ((int) std::floor (x), 0, t.lastRing); };
        const double contPitch = (double) t.transpose + (t.isVoid ? t.pitch
                               : t.layout >= 0 ? snappedPitch (t.ring, layouts[t.layout], p.snap)
                               : snappedPitch (std::min (t.ring, t.lastRing + 0.5), t.root, t.scale, p.snap));

        if (v == nullptr)
        {
            const int ch = allocateChannel (p, t);
            if (ch < 0) continue; // MPE: все 15 каналов заняты
            for (auto& slot : voices)
                if (! slot.used) { v = &slot; break; }
            if (v == nullptr) continue;
            *v = {};
            v->used = true;
            v->key = t.key;
            v->channel = ch;
            v->pitch = contPitch;
            fresh = true;
        }
        else
        {
            v->pitch += (contPitch - v->pitch) * glideCoef;
        }

        v->seen = true;
        v->body = t.body;
        v->carrier = t.carrier;
        v->isVoid = t.isVoid;
        v->primary = t.primary;
        v->source = t.source;
        v->sinceSend += dt;

        const int ccProx = ccFrom01 (t.proximity);
        const int ccSpeed = ccFrom01 (speedPeak[t.body] > 1e-9 ? t.speed / speedPeak[t.body] : 0.0);
        auto sendControls = [&] (bool force)
        {
            if (p.ccProximity > 0 && (force || ccProx != v->lastCcProx))
            {
                out.push (MidiEvent::Controller, v->channel, std::min (p.ccProximity, 119), ccProx, v->body);
                v->lastCcProx = ccProx;
            }
            if (p.ccSpeed > 0 && (force || ccSpeed != v->lastCcSpeed))
            {
                out.push (MidiEvent::Controller, v->channel, std::min (p.ccSpeed, 119), ccSpeed, v->body);
                v->lastCcSpeed = ccSpeed;
            }
        };

        int ring = v->ring;
        if (t.isVoid)
            ring = -1;
        else if (fresh || ring < 0 || t.ring < ring - kHysteresis || t.ring >= ring + 1 + kHysteresis)
            ring = ringOf (t.ring);
        const int note = t.transpose + (t.isVoid ? (int) std::lround (t.pitch) : noteOf (t, ring));

        if (fresh || v->note < 0 || note != v->note)
        {
            if (fresh) sendControls (true);
            stopNote (*v, out);
            v->ring = ring;
            startNote (*v, note, p, out);
            v->sinceSend = 0;
        }
        else
        {
            v->ring = ring;
            if (v->sinceSend >= kMinSendInterval)
            {
                sendBend (*v, p, out);
                sendControls (false);
                v->sinceSend = 0;
            }
        }
    }

    // канал без голосов — бенд в центр
    bool busy[17] {};
    for (const auto& v : voices)
        if (v.used) busy[v.channel] = true;
    for (int ch = 1; ch <= 16; ++ch)
        if (! busy[ch] && channelBend[ch] != 0 && channelBend[ch] != 8192)
            sendChannelBend (ch, 8192, out, -1);

    // что играет каждое тело: все его ноты, от ближнего носителя (наибольшая близость) к дальнему
    for (auto& i : infos) i = {};
    double prox[kMaxBodies][BodyVoiceInfo::kMaxNotes];
    for (int k = 0; k < n; ++k)
    {
        const Target& t = targets[k];
        const Voice* v = findVoice (t.key);
        if (v == nullptr || v->note < 0) continue;
        auto& info = infos[(size_t) t.body];
        auto* px = prox[t.body];
        int pos = info.noteCount;
        while (pos > 0 && px[pos - 1] < t.proximity) --pos;
        if (pos >= BodyVoiceInfo::kMaxNotes) continue;
        const int last = std::min (info.noteCount, BodyVoiceInfo::kMaxNotes - 1);
        for (int j = last; j > pos; --j) { info.pitches[j] = info.pitches[j - 1]; info.fromSpace[j] = info.fromSpace[j - 1]; px[j] = px[j - 1]; }
        info.pitches[pos] = (float) v->note;
        info.fromSpace[pos] = t.source >= kMaxBodies;
        px[pos] = t.proximity;
        info.noteCount = std::min (info.noteCount + 1, BodyVoiceInfo::kMaxNotes);
        info.channelMask |= 1u << v->channel;
        info.sourceMask |= t.source < kMaxBodies ? 1u << t.source : 1u << 31;
        if (pos == 0)
        {
            info.sounding = true;
            info.isVoid = t.isVoid;
            info.pitch = (float) v->note;
            info.channel = v->channel;
            info.carrier = t.carrier;
        }
    }
}

} // namespace tb
