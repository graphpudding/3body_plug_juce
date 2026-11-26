#pragma once

// Музыкальный слой (порт music.js + updateMusic из main.js): лады, кольца →
// ноты, и расчёт «целевых голосов» из положения тел. Голос = извлекатель в поле
// носителя (или в пустоте), с высотой ноты полосы.

#include "Body.h"

namespace tb {

constexpr int kNumScales = 13;
constexpr int kMaxBands = 60;   // колец на носитель (как в веб-версии)
constexpr int kVoidSource = 31; // «источник» голоса пустоты в ключе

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
// любая конструкция звучит в одном регистре.
void fitOctaveFields (BodySystem& sys);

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
