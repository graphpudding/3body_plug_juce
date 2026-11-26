#include "MidiVoices.h"

#include <algorithm>
#include <cmath>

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

int bendValue (double semitones, int range)
{
    const double r = std::max (1, range);
    return std::clamp ((int) std::lround (8192.0 + semitones / r * 8192.0), 0, 16383);
}

void MidiVoices::reset()
{
    for (auto& v : voices) v = {};
    for (auto& i : infos) i = {};
    for (auto& s : speedPeak) s = 0;
    for (auto& c : channelRange) c = 0;
    for (auto& c : channelReleasedAt) c = 0;
    clock = 0;
    configured = false;
}

void MidiVoices::allNotesOff (MidiEventList& out)
{
    for (auto& v : voices)
    {
        if (! v.used) continue;
        if (v.note >= 0)
            out.push (MidiEvent::NoteOff, v.channel, v.note, 0);
        out.push (MidiEvent::PitchBend, v.channel, 8192);
        channelReleasedAt[v.channel] = clock;
        v = {};
    }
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

        int nearest = -1;
        Target best;
        double bestWeight = -1, wSum = 0, wPitch = 0, wProx = 0;
        int inFields = 0;

        for (int c = 0; c < sys.count; ++c)
        {
            const Body& carrier = sys[c];
            if (c == i || carrier.role != Role::Carrier) continue;
            const int scale = resolveScale (carrier, mp);
            const double d = (b.position - carrier.position).length();
            const bool octave = p.octave && carrier.octaveField > 0;
            const double eff = octave ? carrier.octaveField
                                      : effectiveFieldRadius (carrier.mass, p.bandScale, field, p.root, scale);
            if (d > eff) continue;

            Target t;
            t.body = i;
            t.carrier = c;
            if (octave)
            {
                // N ступеней лада + октава: центр кольца 0 — Root у носителя, кольцо N — Root+12 у края
                const int len = scaleLength (scale);
                t.pitch = snappedPitch (std::min (d / eff * (len + 1), len + 0.5), p.root, scale, p.snap);
            }
            else
                t.pitch = snappedPitch (d / bandWidth (carrier.mass, p.bandScale), p.root, scale, p.snap);
            t.proximity = eff > 0 ? 1.0 - d / eff : 0.0;
            t.speed = speed;
            ++inFields;

            if (p.mode == MidiOutMode::Mpe)
            {
                t.key = voiceKey (i, c);
                if (n < kMaxVoices) out[n++] = t;
            }
            else
            {
                // смешивание носителей: вес резко растёт к ближнему ((1/d)^6), у края поля плавно
                // гаснет — на стыке полей высота перетягивается от одного носителя к другому
                const double w = std::pow (1.0 / std::max (d, 1e-3), 6.0) * std::min (1.0, t.proximity / 0.15);
                wSum += w;
                wPitch += w * t.pitch;
                wProx += w * t.proximity;
                if (w > bestWeight) { bestWeight = w; best = t; nearest = c; }
            }
        }

        if (p.mode == MidiOutMode::Channels && nearest >= 0)
        {
            best.key = (std::uint32_t) i;
            if (wSum > 0)
            {
                best.pitch = wPitch / wSum;
                best.proximity = wProx / wSum;
            }
            out[n++] = best;
        }
        else if (inFields == 0 && p.outside == OutsideMode::VoidNote
                 && (b.voidNote >= 0 || p.voidNote >= 0)) // ни своей, ни общей ноты — гаснет
        {
            Target t;
            t.key = p.mode == MidiOutMode::Mpe ? voiceKey (i, kVoidSource) : (std::uint32_t) i;
            t.body = i;
            t.pitch = b.voidNote >= 0 ? b.voidNote : p.voidNote;
            t.speed = speed;
            t.isVoid = true;
            out[n++] = t;
        }
    }
    return n;
}

MidiVoices::Voice* MidiVoices::findVoice (std::uint32_t key)
{
    for (auto& v : voices)
        if (v.used && v.key == key) return &v;
    return nullptr;
}

int MidiVoices::allocateChannel (const MidiVoiceParams& p, int body) const
{
    if (p.mode == MidiOutMode::Channels)
        return std::clamp (body + 1, 1, 16);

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
            v.lastBend = -1;
        }
}

void MidiVoices::sendBend (Voice& v, const MidiVoiceParams& p, MidiEventList& out)
{
    const int b = bendValue (v.pitch - v.note, p.bendRange);
    if (b != v.lastBend)
    {
        out.push (MidiEvent::PitchBend, v.channel, b);
        v.lastBend = b;
    }
}

void MidiVoices::startNote (Voice& v, const MidiVoiceParams& p, MidiEventList& out)
{
    if (channelRange[v.channel] != p.bendRange)
    {
        sendRpn (v.channel, 0, p.bendRange, out); // синт, понимающий RPN 0, сам выставит диапазон
        channelRange[v.channel] = p.bendRange;
    }
    v.note = std::clamp ((int) std::lround (v.pitch), 0, 127);
    v.lastBend = -1;
    sendBend (v, p, out); // бенд — до ноты, чтобы она сразу зазвучала на нужной высоте
    out.push (MidiEvent::NoteOn, v.channel, v.note, std::clamp (p.velocity, 1, 127));
}

void MidiVoices::stopNote (Voice& v, MidiEventList& out)
{
    if (v.note >= 0)
        out.push (MidiEvent::NoteOff, v.channel, v.note, 0);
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

    Target targets[kMaxVoices];
    const int n = collectTargets (sys, p, targets);

    for (auto& v : voices) v.seen = false;

    const double glideCoef = p.glideSeconds > 1e-4 ? 1.0 - std::exp (-dt / p.glideSeconds) : 1.0;

    for (int k = 0; k < n; ++k)
    {
        const Target& t = targets[k];
        Voice* v = findVoice (t.key);
        bool fresh = false;

        if (v == nullptr)
        {
            const int ch = allocateChannel (p, t.body);
            if (ch < 0) continue; // MPE: все 15 каналов заняты
            for (auto& slot : voices)
                if (! slot.used) { v = &slot; break; }
            if (v == nullptr) continue;
            *v = {};
            v->used = true;
            v->key = t.key;
            v->channel = ch;
            v->pitch = t.pitch;
            fresh = true;
        }
        else
        {
            v->pitch += (t.pitch - v->pitch) * glideCoef;
        }

        v->seen = true;
        v->body = t.body;
        v->carrier = t.carrier;
        v->isVoid = t.isVoid;
        v->sinceSend += dt;

        const int ccProx = ccFrom01 (t.proximity);
        const int ccSpeed = ccFrom01 (speedPeak[t.body] > 1e-9 ? t.speed / speedPeak[t.body] : 0.0);
        auto sendControls = [&] (bool force)
        {
            if (p.ccProximity > 0 && (force || ccProx != v->lastCcProx))
            {
                out.push (MidiEvent::Controller, v->channel, std::min (p.ccProximity, 119), ccProx);
                v->lastCcProx = ccProx;
            }
            if (p.ccSpeed > 0 && (force || ccSpeed != v->lastCcSpeed))
            {
                out.push (MidiEvent::Controller, v->channel, std::min (p.ccSpeed, 119), ccSpeed);
                v->lastCcSpeed = ccSpeed;
            }
        };

        if (fresh)
        {
            sendControls (true);
            startNote (*v, p, out);
            v->sinceSend = 0;
            continue;
        }

        // ушли дальше диапазона бенда: Restrike — перезапуск ноты, иначе струна упирается в край
        if (v->note < 0 || (p.restrike && std::abs (v->pitch - v->note) > p.bendRange))
        {
            stopNote (*v, out);
            startNote (*v, p, out);
            v->sinceSend = 0;
        }
        else if (v->sinceSend >= kMinSendInterval)
        {
            sendBend (*v, p, out);
            sendControls (false);
            v->sinceSend = 0;
        }
    }

    for (auto& v : voices)
        if (v.used && ! v.seen)
        {
            stopNote (v, out);
            out.push (MidiEvent::PitchBend, v.channel, 8192);
            channelReleasedAt[v.channel] = clock;
            v = {};
        }

    // что играет каждое тело: все его ноты, от ближнего носителя (наибольшая близость) к дальнему
    for (auto& i : infos) i = {};
    double prox[kMaxBodies][BodyVoiceInfo::kMaxNotes];
    for (int k = 0; k < n; ++k)
    {
        const Target& t = targets[k];
        const Voice* v = findVoice (t.key);
        if (v == nullptr) continue;
        auto& info = infos[(size_t) t.body];
        auto* px = prox[t.body];
        int pos = info.noteCount;
        while (pos > 0 && px[pos - 1] < t.proximity) --pos;
        if (pos >= BodyVoiceInfo::kMaxNotes) continue;
        const int last = std::min (info.noteCount, BodyVoiceInfo::kMaxNotes - 1);
        for (int j = last; j > pos; --j) { info.pitches[j] = info.pitches[j - 1]; px[j] = px[j - 1]; }
        info.pitches[pos] = (float) v->pitch;
        px[pos] = t.proximity;
        info.noteCount = std::min (info.noteCount + 1, BodyVoiceInfo::kMaxNotes);
        if (pos == 0)
        {
            info.sounding = true;
            info.isVoid = t.isVoid;
            info.pitch = (float) v->pitch;
            info.channel = v->channel;
            info.carrier = t.carrier;
        }
    }
}

} // namespace tb
