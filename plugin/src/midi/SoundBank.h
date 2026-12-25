#pragma once

// 3Body MIDI 3D, звук (сборка THREEBODY_SOUND): свой синт у каждой пары «извлекатель + поле» — как
// Split по полям в MIDI, только вместо каналов синты. Поле — носитель или Space. Извлекатель в двух
// полях играет двумя своими синтами; два извлекателя в одном поле — каждый своим. Синт — из space_synts
// (docs/EMBEDDING.md там): Space VA (обычный синт, по умолчанию) или Space Noise (шумы и текстуры).
// Голос следует физике своего извлекателя: положение — панорама, скорость и ускорение — ярче (VA) /
// Intensity (Noise); подтяжка — своя у каждой пары.
//
// Синты пар создаются только для пар, которые есть в сцене (ensurePairs, message thread): у каждого свои
// эффекты и буферы, все 16 × 17 сразу заняли бы лишнюю память. Аудиопоток видит их через атомарную
// таблицу; созданные синты живут до конца плагина (аудиопоток не наткнётся на удалённый).
// Параметры синтов в DAW не выставляются: свои скрытые наборы (APVTS внутренних процессоров-держателей),
// сохраняются в состоянии плагина. Правятся из карточки извлекателя.
//
// Потоки: beginBlock / event / renderAdd / allNotesOff / resetAll — аудиопоток (без аллокаций);
// prepare — prepareToPlay; ensurePairs / params / applyPreset / setType / saveState / loadState — message thread.

#include <JuceHeader.h>
#include "core/MidiVoices.h"
#include "SpaceNoiseEmbedded.h"
#include "SpaceVAEmbedded.h"
#include "OrbitPresets.h"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class SoundBank
{
public:
    static constexpr int kSpaceField = tb::kMaxBodies;   // поле Space (кольца, аккорд); 0…15 — носители
    static constexpr int kFields = tb::kMaxBodies + 1;
    static constexpr int kPairs = tb::kMaxBodies * kFields;
    enum Type : int { VA = 0, Noise = 1, Orbit = 2, kNumTypes = 3 }; // Orbit — библиотека инструментов с переходами (OrbitSynth.h)
    static constexpr const char* kNoisePrefix = "sn_";
    static constexpr const char* kVAPrefix = "va_";
    static constexpr const char* kOrbitPrefix = "ob_";

    // поле ноты по её источнику: носитель — его индекс, всё остальное (Space, аккорд) — Space
    static int fieldOf (int source) { return source >= 0 && source < tb::kMaxBodies ? source : kSpaceField; }

    SoundBank();
    ~SoundBank();

    void prepare (double sampleRate, int maxBlock);

    // message thread: синты для всех пар сцены (извлекатели × носители и Space) — создать, каких нет.
    void ensurePairs (const tb::BodySystem& sys);

    // Раз в блок: состояние всех тел. paused — пауза / Stop: голоса держат последнее состояние.
    // true — у какой-то пары сменили тип синта: звучащие ноты надо перезапустить.
    bool beginBlock (const tb::BodySystem& sys, bool paused, double blockSeconds) noexcept;

    // Событие встроенного звука (MidiEvent::midi == false) → синт пары; остальные — пропустить.
    void event (const tb::MidiEvent& e, int bendRange) noexcept;

    // Добавить n сэмплов всех звучащих синтов в l / r (r может быть nullptr — моно).
    void renderAdd (float* l, float* r, int n, float gain) noexcept;

    void allNotesOff() noexcept;
    void resetAll() noexcept;   // смена сценария / Reset: ноты отпускаются, физика тел — с нуля
    double tailSeconds() const noexcept;
    int activeVoices (int body, int field) const noexcept;
    bool hasPair (int body, int field) const noexcept { return pairAt (body, field) != nullptr; }

    // message thread; пары, которой нет, — создаётся
    juce::AudioProcessorValueTreeState& params (int body, int field, int type);
    int typeOf (int body, int field);
    void setType (int body, int field, int t);
    int numPresets (int type) const;
    juce::String presetName (int type, int i) const;
    int presetOf (int body, int field, int t);
    void applyPreset (int body, int field, int t, int index);
    // Orbit: семейство инструмента и ручка «как сейчас» — с учётом привязок к полёту (для огонька на дуге)
    int presetFamily (int type, int index) const;
    // сделать синт пары (куда) точной копией другой пары: тип, инструмент и все ручки (общий синт Space у всех тел)
    void copyPair (int fromBody, int fromField, int toBody, int toField);
    // Набор синтов системы: какой инструмент у пары «тело + поле» по умолчанию. Новые пары создаются уже с ним;
    // applyPalette — поставить его всем существующим парам (вход в систему, где ещё ничего не настраивали).
    struct Choice { int type = VA; int index = 1; };
    Choice find (const char* spec) const;            // "o:Felt Keys", "v:Nebula Pad", "n:Pulsar"; не нашли — Space VA № 1
    void setPalette (std::vector<Choice> bodies, Choice space, int rotation);
    void factoryReset();   // «сбросить всё»: все пары — ручки и инструменты по умолчанию
    void applyPalette();
    float orbitShown (int body, int field, int knob) const noexcept;
    juce::ValueTree saveState() const;
    void loadState (const juce::ValueTree& t);

private:
    template <class Embedded> struct Holder;
    struct Slot;
    static int key (int body, int field) { return body * kFields + field; }
    Slot* pairAt (int body, int field) const noexcept;
    Slot& pair (int body, int field);   // message thread: есть или создать
    void applyOrbit (Slot& s, int index);
    void applyChoice (Slot& s, Choice c);
    Choice choiceFor (int body, int field) const;
    std::vector<Choice> palette; Choice paletteSpace; int paletteRot = 0;

    std::vector<std::unique_ptr<Slot>> owned;           // message thread: все созданные синты
    std::array<std::atomic<Slot*>, kPairs> table {};    // аудиопоток: пара → синт (nullptr — нет)
    std::mutex createLock;                              // ensurePairs / prepare (не аудиопоток)
    double sampleRate = 0;
    int maxBlock = 512;
    space::link::PhysicsFrame frame;
};
