#pragma once

// Музыкальный слой (порт music.js + updateMusic из main.js): лады, кольца →
// ноты, и расчёт «целевых голосов» из положения тел. Голос = извлекатель в поле
// носителя (или в пустоте), с высотой ноты полосы.

#include "Body.h"
#include <algorithm>

namespace tb {

constexpr int kNumScales = 35; // новые — только в конец: номер лада сохраняется в проекте
constexpr int kMaxBands = 60;   // колец на носитель (как в веб-версии)
constexpr int kVoidSource = 31; // «источник» голоса пустоты в ключе
constexpr int kSpaceSource = 30; // 3Body MIDI: «источник» — кольца Space (Sequence)
constexpr int kSpaceChordSource = 16; // 3Body MIDI: Space Fill — ноты аккорда, источники 16…27 (нота k от тоники)

const char* scaleName (int idx);
int scaleIndexByName (const char* name); // -1, если нет

// Ширина полосы одной ноты вокруг носителя: ~∛mass (как радиус Хилла).
double bandWidth (double mass, double scale);

// Индекс кольца (0 = внутреннее) → MIDI-нота лада от корня, в пределах A0…C8.
int ringToMidi (int ringIndex, int root, int scaleIdx);

// Последнее кольцо, чья нота ещё в диапазоне (≤ C8) и растёт. Дальше кольца
// играли бы один и тот же C8 — там уже «пустота».
int maxRingIndex (int root, int scaleIdx);

// Внешний радиус поля носителя с учётом диапазона нот.
double effectiveFieldRadius (double mass, double bandScale, double fieldRadius, int root, int scaleIdx);

// Сколько ступеней в ладу на октаву (Minor Pentatonic — 5).
int scaleLength (int scaleIdx);

// 3Body MIDI: подогнать поле каждого носителя под конструкцию — каждый
// извлекатель приписан к ближнему носителю, поле = 1.25 × самое дальнее из
// приписанных тел. От носителя до края поля — ровно одна октава лада, поэтому
// любая конструкция звучит в одном регистре. Поля, заданные сценарием
// (BodySystem::presetFields), не трогает — их подобрали по всей орбите.
void fitOctaveFields (BodySystem& sys);

// Space (Sequence): кольца от центра сцены до 1.15 × самого дальнего тела или края его поля.
void fitSpaceField (BodySystem& sys);

// Поле-октава носителя: радиус (авто × ручной множитель) и кольца. Кольца начинаются не
// от центра, а от края тела (зазор = 2 радиуса тела, не больше 40 % поля): Root — первое
// кольцо вокруг носителя, а не точка внутри него. Кольцо k — от inner + k·w до
// inner + (k+1)·w, w = (радиус − inner) / (ступеней + 1); нота кольца — ringToMidi (k):
// кольцо 0 — Root у носителя, последнее (= число ступеней) — Root+12 у края. Внутри
// зазора — тоже кольцо 0. Одна и та же геометрия и для звука, и для подписей на сцене.
inline double octaveFieldRadius (const Body& carrier) { return carrier.octaveField * carrier.fieldScale; }
inline double octaveInner (double radius, double bodyRadius) { return std::min (2.0 * bodyRadius, 0.4 * radius); }
inline double octaveInner (const Body& carrier) { return octaveInner (octaveFieldRadius (carrier), carrier.radius); }
inline int octaveLastRing (int scaleIdx) { return scaleLength (scaleIdx); }
inline double octaveRingWidth (double radius, double inner, int scaleIdx) { return (radius - inner) / (octaveLastRing (scaleIdx) + 1); }
// дробное кольцо на расстоянии d от носителя
inline double octaveRing (double d, double radius, double inner, int scaleIdx)
{
    const double w = octaveRingWidth (radius, inner, scaleIdx);
    return w > 0 ? std::max (0.0, d - inner) / w : 0.0;
}

// Раскладка колец поля 3Body MIDI: сколько колец, где их границы и какая нота в каждом.
// Ноты — лад поля (или свой лад) от тоники, Octaves октав, со сдвигом и, если надо,
// наоборот (высокие у носителя). Границы — по кривой Безье Spacing (прямая — равные
// кольца), самое узкое кольцо — не меньше 15 % средней ширины. Одна раскладка — и для
// звука, и для подписей на сцене, и для «plays …».
constexpr int kMaxRings = 12 * 4 + 1;
struct RingLayout
{
    int last = 0;                    // номер последнего кольца (их last + 1)
    double edge[kMaxRings + 1] {};   // edge[k] — внутренняя граница кольца k; edge[last + 1] — край поля
    int note[kMaxRings] {};

    bool valid() const { return edge[last + 1] > edge[0]; }
    // дробное кольцо на расстоянии d: k + доля пути через кольцо k (внутри зазора — 0)
    double ringAt (double d) const;
    int noteAt (int ring) const { return note[ring < 0 ? 0 : ring > last ? last : ring]; }
};

// Ноты лада поля на октаву (смещения от тоники): лад, свой лад (маска) или лад по умолчанию.
int fieldScaleSteps (int scale, std::uint16_t customMask, int defaultScale, int steps[12]);

// Раскладка поля носителя (radius — внешний, inner — начало колец).
RingLayout makeRingLayout (const FieldNotes& n, int scale, double radius, double inner, int globalRoot, int defaultScale);
inline RingLayout makeRingLayout (const Body& carrier, int globalRoot, int defaultScale)
{
    const double r = octaveFieldRadius (carrier);
    return makeRingLayout (carrier.notes, carrier.scale, r, octaveInner (r, carrier.radius), globalRoot, defaultScale);
}

// Цвет ноты (низкие — синие, высокие — красные), как midiToColor в JS.
void midiToColor (int midi, float rgb[3]);

enum class NoteMode : int { Quantized = 0, Glide = 1, Wave = 2 };

struct MusicParams
{
    int root = 48;
    int defaultScale = 4; // Minor Pentatonic
    double bandScale = 1;
    double fieldRadius = 40;
    int voidNote = 36;
    NoteMode mode = NoteMode::Quantized;
};

struct VoiceTarget
{
    std::uint32_t key = 0; // extractor * 32 + source (индекс носителя или kVoidSource)
    int   note = 0;        // целая нота полосы (для quantized)
    float pitch = 0;       // дробная высота (MIDI), для glide/wave
    float pan = 0;         // -1…1
};

constexpr int kMaxTargets = kMaxBodies * 4;

struct MusicFrame
{
    VoiceTarget targets[kMaxTargets];
    int numTargets = 0;
};

inline std::uint32_t voiceKey (int extractor, int source) { return (std::uint32_t) (extractor * 32 + source); }

int resolveScale (const Body& b, const MusicParams& p);

void computeMusic (const BodySystem& sys, const MusicParams& p, MusicFrame& out);

} // namespace tb
