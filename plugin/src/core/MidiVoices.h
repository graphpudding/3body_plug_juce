#pragma once

// MIDI-голоса для 3Body MIDI: каждый извлекатель держит одну ноту и плавно
// ведёт её pitch bend'ом вслед за расстоянием до носителя. Нота
// перезапускается, только когда высота ушла дальше диапазона бенда.
//
//   Channels — канал = номер тела (1…16), у каждого тела свой синт. Тело
//              звучит по ближайшему носителю; смена носителя — плавный переезд
//              высоты в его лад, без перезапуска ноты.
//   MPE      — нижняя зона: канал 1 — master, 2…16 — ноты. Каждая пара
//              «извлекатель + носитель» — своя нота (до 15 одновременно).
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
    double snap = 0.7;          // 0 — высота свободно плывёт, 1 — держится на нотах лада
    double glideSeconds = 0.06; // сглаживание высоты
    int bendRange = 24;         // полутонов, ± (как должно стоять в синте)
    MidiOutMode mode = MidiOutMode::Channels;
    OutsideMode outside = OutsideMode::NoteOff;
    int voidNote = 36;
    int velocity = 100;
    int ccProximity = 74;       // 0 — не слать
    int ccSpeed = 1;            // 0 — не слать
    bool restrike = false;      // false — один удар, дальше только бенд (упирается в край диапазона)
    std::uint32_t muteMask = 0; // бит i — тело i молчит (Mute в карточке)
    bool octave = false;        // поле носителя (Body::octaveField) = одна октава от Root
};

struct MidiEvent
{
    enum Type : std::uint8_t { NoteOn, NoteOff, PitchBend, Controller };
    Type type = NoteOn;
    std::uint8_t channel = 1;   // 1…16
    int data1 = 0;              // нота / номер CC / бенд 0…16383
    int data2 = 0;              // velocity / значение CC
};

struct MidiEventList
{
    static constexpr int kMax = 512;
    MidiEvent events[kMax];
    int count = 0;

    void clear() { count = 0; }
    void push (MidiEvent::Type t, int channel, int d1, int d2 = 0)
    {
        if (count < kMax)
            events[count++] = { t, (std::uint8_t) channel, d1, d2 };
    }
};

// Что сейчас играет тело (для UI и подписей на сцене).
struct BodyVoiceInfo
{
    bool sounding = false;
    bool isVoid = false;
    float pitch = 0;            // сглаженная высота (MIDI, дробная) — нота ближнего носителя
    int channel = 0;            // 1…16 (в MPE — канал этой ноты)
    int carrier = -1;

    // MPE: тело в нескольких полях звучит несколькими нотами — от ближнего носителя к дальнему
    static constexpr int kMaxNotes = 4;
    int noteCount = 0;
    float pitches[kMaxNotes] {};
};

// Высота по «координате кольца» x = расстояние / ширина ступени.
// Центр кольца k — нота k лада; между центрами — переход, который Snap
// сжимает к границе колец (1 — почти ступенька, но всё равно скольжение).
double snappedPitch (double ringCoord, int root, int scaleIdx, double snap);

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

    static constexpr int kMaxVoices = 32;
    static constexpr double kMinSendInterval = 0.002; // бенд/CC не чаще раза в 2 мс

private:
    struct Target
    {
        std::uint32_t key = 0;
        int body = 0, carrier = -1;
        double pitch = 0;
        double proximity = 0;   // 0…1
        double speed = 0;
        bool isVoid = false;
    };

    struct Voice
    {
        bool used = false;
        bool seen = false;
        std::uint32_t key = 0;
        int body = 0, carrier = -1;
        int channel = 1;
        int note = -1;          // звучащая нота, −1 — нет
        double pitch = 0;       // сглаженная высота
        double sinceSend = 1e9;
        int lastBend = -1, lastCcProx = -1, lastCcSpeed = -1;
        bool isVoid = false;
    };

    int collectTargets (const BodySystem& sys, const MidiVoiceParams& p, Target* out) const;
    Voice* findVoice (std::uint32_t key);
    int allocateChannel (const MidiVoiceParams& p, int body) const;
    void startNote (Voice& v, const MidiVoiceParams& p, MidiEventList& out);
    void stopNote (Voice& v, MidiEventList& out);
    void sendBend (Voice& v, const MidiVoiceParams& p, MidiEventList& out);
    void ensureConfig (const MidiVoiceParams& p, MidiEventList& out);
    void sendRpn (int channel, int rpnLsb, int value, MidiEventList& out);

    Voice voices[kMaxVoices];
    BodyVoiceInfo infos[kMaxBodies];
    double speedPeak[kMaxBodies] {};
    int channelRange[17] {};          // какой диапазон бенда уже сообщили каналу (0 — не сообщали)
    double channelReleasedAt[17] {};  // для MPE: брать канал, освободившийся раньше всех
    double clock = 0;
    MidiOutMode lastMode = MidiOutMode::Channels;
    bool configured = false;          // MPE-конфиг отправлен
};

} // namespace tb
