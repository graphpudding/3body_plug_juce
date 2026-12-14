#pragma once

// MIDI-голоса для 3Body MIDI: кольцо поля = нота. Извлекатель переходит в
// другое кольцо — старая нота отпускается, новая нажимается (с гистерезисом у
// границы). Внутри кольца нота подтягивается бендом не дальше ±bendRange.
// Каждая пара «извлекатель + носитель» — своя нота: в пересечении полей —
// созвучие.
//
//   Channels — каналы раздаются извлекателям подряд с 1 (makeChannelMap): по одному на
//              извлекатель — ноты созвучия на его канале, бенд канала ведёт ближний
//              носитель; со Split — свой канал на каждое поле и на Space.
//   MPE      — нижняя зона: канал 1 — master, 2…16 — ноты, у каждой свой бенд.
//
// Без JUCE и без аллокаций: вызывается из аудиопотока.

#include "Music.h"

namespace tb {

enum class MidiOutMode : int { Channels = 0, Mpe = 1 };
enum class OutsideMode : int { NoteOff = 0, VoidNote = 1 };

struct MidiVoiceParams
{
    int root = 48;
    int defaultScale = 4;       // Minor Pentatonic
    double bandScale = 1;
    double fieldRadius = 40;
    double snap = 0.0;          // форма подтяжки внутри кольца: 0 — линейно, 1 — к центру кольца
    double glideSeconds = 0.06; // сглаживание высоты
    int bendRange = 1;          // полутонов, ± (плагин сам сообщает синту RPN 0)
    MidiOutMode mode = MidiOutMode::Channels;
    OutsideMode outside = OutsideMode::NoteOff;
    int voidNote = 36;
    int velocity = 100;
    int ccProximity = 74;       // 0 — не слать
    int ccSpeed = 1;            // 0 — не слать
    std::uint32_t muteMask = 0; // бит i — тело i молчит (Mute в карточке)
    bool octave = false;        // поле носителя (Body::octaveField) = одна октава от Root
    bool soundEvents = false;   // ещё и события встроенного звука (MidiEventList::pushSound): нота и подтяжка
                                // на каждую пару тело + поле, в MIDI не идут
};

struct MidiEvent
{
    enum Type : std::uint8_t { NoteOn, NoteOff, PitchBend, Controller };
    Type type = NoteOn;
    std::uint8_t channel = 1;   // 1…16
    int data1 = 0;              // нота / номер CC / бенд 0…16383
    int data2 = 0;              // velocity / значение CC
    int body = -1;              // какое тело играет (метка голоса во встроенном звуке); −1 — ничьё
    int source = -1;            // встроенный звук: чьё поле — носитель (индекс) или Space (kSpaceSource и др.)
    bool midi = true;           // false — событие только для встроенного звука (в MIDI не идёт)
};

struct MidiEventList
{
    static constexpr int kMax = 512;
    MidiEvent events[kMax];
    int count = 0;

    void clear() { count = 0; }
    void push (MidiEvent::Type t, int channel, int d1, int d2 = 0, int body = -1)
    {
        if (count < kMax)
            events[count++] = { t, (std::uint8_t) channel, d1, d2, body, -1, true };
    }
    // встроенный звук: нота / подтяжка голоса (тело + поле), каждая пара — отдельно, без каналов
    void pushSound (MidiEvent::Type t, int d1, int d2, int body, int source)
    {
        if (count < kMax)
            events[count++] = { t, 0, d1, d2, body, source, false };
    }
};

// 3Body MIDI, режим Channels: какой извлекатель на какой канал. Каналы получают только
// извлекатели, подряд с 1, по порядку тел: без Split — один канал на тело, со Split —
// по каналу на каждого носителя (по порядку тел) и последний — на Space. Mute канал не
// освобождает (разводка в DAW не едет). Не влезает в 16 — Split снимается с последних.
struct ChannelMap
{
    int single[kMaxBodies] {};             // канал извлекателя без Split; 0 — не извлекатель
    int field[kMaxBodies][kMaxBodies] {};  // Split: канал пары (извлекатель, носитель)
    int space[kMaxBodies] {};              // Split: канал Space
    bool split[kMaxBodies] {};             // Split действует
    int used = 0;                          // сколько каналов занято

    // канал голоса: source — индекс носителя или источник Space (kSpaceSource, аккорд, пустота)
    int of (int body, int source) const
    {
        if (body < 0 || body >= kMaxBodies) return 0;
        if (! split[body]) return single[body];
        return source >= 0 && source < kMaxBodies ? field[body][source] : space[body];
    }
    bool operator== (const ChannelMap& o) const;
    bool operator!= (const ChannelMap& o) const { return ! (*this == o); }
};

ChannelMap makeChannelMap (const BodySystem& sys);
// Сколько каналов понадобится, если Split извлекателя body поставить в split.
int channelsNeeded (const BodySystem& sys, int body, bool split);

// Что сейчас играет тело (для UI и подписей на сцене).
struct BodyVoiceInfo
{
    bool sounding = false;
    bool isVoid = false;
    float pitch = 0;            // нажатая нота ближнего носителя
    int channel = 0;            // 1…16 (в MPE — канал этой ноты)
    int carrier = -1;

    // тело в нескольких полях звучит несколькими нотами — от ближнего носителя к дальнему
    static constexpr int kMaxNotes = 4;
    int noteCount = 0;
    float pitches[kMaxNotes] {};
    bool fromSpace[kMaxNotes] {}; // нота из Space (заливка, кольца, пустота), а не из поля носителя

    std::uint32_t channelMask = 0; // каналы, на которых сейчас звучат ноты тела (бит ch, 1…16)
    std::uint32_t sourceMask = 0;  // откуда: бит носителя; бит 31 — Space
};

// Высота по «координате кольца» x = расстояние / ширина ступени.
// Центр кольца k — нота k лада; между центрами — переход, который Snap
// сжимает к границе колец (1 — почти ступенька, но всё равно скольжение).
double snappedPitch (double ringCoord, int root, int scaleIdx, double snap);
double snappedPitch (double ringCoord, const RingLayout& rings, double snap); // по раскладке поля 3Body MIDI

// 14-битный pitch bend для смещения в полутонах при диапазоне ±range.
int bendValue (double semitones, int range);

class MidiVoices
{
public:
    // Забыть всё без событий (после allNotesOff или при старте).
    void reset();

    // Погасить все ноты и вернуть бенды в центр.
    void allNotesOff (MidiEventList& out);

    // Один control-тик: dt — секунд с прошлого тика.
    void update (const BodySystem& sys, const MidiVoiceParams& p, double dt, MidiEventList& out);

    const BodyVoiceInfo& info (int body) const { return infos[(size_t) body]; }
    int activeNotes() const;

    static constexpr int kMaxVoices = 64;
    static constexpr double kMinSendInterval = 0.002; // бенд/CC не чаще раза в 2 мс
    static constexpr double kHysteresis = 0.2;        // доля кольца: насколько зайти в соседнее, чтобы сменить ноту

private:
    struct Target
    {
        std::uint32_t key = 0;
        int body = 0, carrier = -1;
        int source = 0;         // носитель или источник Space — для канала
        int channel = 0;        // Channels: канал по раскладке
        double ring = 0;        // координата кольца: кольцо k — [k, k+1)
        int lastRing = 0;       // последнее кольцо поля
        int root = 48, scale = 0;
        int transpose = 0;      // сдвиг нот тела, полутоны
        int layout = -1;        // раскладка колец (3Body MIDI): номер носителя или kSpaceLayout
        double pitch = 0;       // пустота: нота космоса
        double proximity = 0;   // 0…1
        double speed = 0;
        bool isVoid = false;
        bool primary = false;   // ведёт бенд своего канала (Channels): ближний носитель на канале
        bool chord = false;     // нота аккорда Space Fill: ровно, бенд канала не ведёт
    };

    struct Voice
    {
        bool used = false;
        bool seen = false;
        std::uint32_t key = 0;
        int body = 0, carrier = -1;
        int channel = 1;
        int note = -1;          // нажатая нота, −1 — нет
        int ring = -1;          // кольцо нажатой ноты
        double pitch = 0;       // сглаженная непрерывная высота (для бенда)
        double sinceSend = 1e9;
        int lastCcProx = -1, lastCcSpeed = -1;
        bool isVoid = false, primary = false;
        int source = 0;
        int soundBend = 8192;   // встроенный звук: последняя подтяжка голоса (свой бенд у каждой пары тело + поле)
        bool soundOn = false;   // встроенный звук: нота голоса нажата во встроенном звуке
    };

    int collectTargets (const BodySystem& sys, const MidiVoiceParams& p, Target* out) const;
    Voice* findVoice (std::uint32_t key);
    int allocateChannel (const MidiVoiceParams& p, const Target& t) const;
    void startNote (Voice& v, int note, const MidiVoiceParams& p, MidiEventList& out);
    void stopNote (Voice& v, MidiEventList& out);
    void sendBend (Voice& v, const MidiVoiceParams& p, MidiEventList& out);
    void sendChannelBend (int channel, int value, MidiEventList& out, int body);
    void ensureConfig (const MidiVoiceParams& p, MidiEventList& out);
    void sendRpn (int channel, int rpnLsb, int value, MidiEventList& out);

    static constexpr int kSpaceLayout = kMaxBodies; // кольца Space
    RingLayout layouts[kMaxBodies + 1];             // раскладки полей на этот тик
    ChannelMap channelMap;                          // раскладка каналов на этот тик
    bool haveMap = false;
    int noteOf (const Target& t, int ring) const;

    Voice voices[kMaxVoices];
    BodyVoiceInfo infos[kMaxBodies];
    double speedPeak[kMaxBodies] {};
    int channelRange[17] {};          // какой диапазон бенда уже сообщили каналу (0 — не сообщали)
    int channelBend[17] {};           // последний отправленный бенд канала (0 — не слали)
    int channelBody[17] {};           // чьё тело последним гнуло канал (метка события бенда в центр)
    std::uint8_t noteRefs[17][128] {};// сколько голосов держат ноту на канале — note off, когда отпустили все
    double channelReleasedAt[17] {};  // для MPE: брать канал, освободившийся раньше всех
    double clock = 0;
    MidiOutMode lastMode = MidiOutMode::Channels;
    bool configured = false;          // MPE-конфиг отправлен
};

} // namespace tb
