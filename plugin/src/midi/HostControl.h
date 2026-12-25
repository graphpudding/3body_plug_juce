#pragma once

// Управление сценой из хоста (Bitwig и др.): настройки тел, полей и Space — параметры хоста. Их можно
// автоматизировать, модулировать и двигать скриптами. docs/MIDI.md, «Управление из DAW».
//
// VST3 не умеет добавлять параметры на лету — набор постоянный: 16 слотов тел (tb::kMaxBodies) по
// kBodyProps настроек и Space. Имя слота — имя тела текущей сцены («1 Sun: Mass»), пустой слот — «12 —: …»;
// при смене сцены хосту говорится обновить имена. Сцена и ручки синтов в хост не выносятся (решение 2026-12-23).
//
// Значения: масса, размер поля и орбиты — относительно сцены (×1 / +0 — как в сцене), лад и ноты поля — как есть
// (при выборе сцены встают в её значения). Источник правды — по-прежнему MidiSystemConfig (правки тел):
//   хост → аудиопоток: каждый блок значения накладываются на конфиг (MidiProcessor: overlayHostParams) — без
//                       message thread, работает и в оффлайн-рендере;
//   хост → UI/проект:  таймер на message thread переносит их в config;
//   UI → хост:         publishConfig пишет значения из config в параметры (Bitwig видит и записывает).

#include <JuceHeader.h>
#include "core/Body.h"
#include "core/Music.h"
#include "core/OrbitControl.h"

namespace hostctl {

enum BodyProp { Mass, Rings, Shape, Size, Mute, Transpose, Scale, Root, Octaves, Shift, High, kBodyProps };
enum SpaceProp { SMode, SOver, SScale, SRoot, SShift, SRings, kSpaceProps };

inline const char* bodyKey (int p)
{
    static const char* const k[] { "mass", "rings", "shape", "size", "mute", "transpose", "scale", "root", "octaves", "shift", "high" };
    return k[p];
}
inline const char* bodyLabel (int p)
{
    static const char* const k[] { "Mass", "Rings", "Shape", "Size", "Mute", "Transpose", "Scale", "Root", "Octaves", "Shift",
                                   "High at body" };
    return k[p];
}
inline const char* spaceKey (int p)
{
    static const char* const k[] { "mode", "over", "scale", "root", "shift", "rings" };
    return k[p];
}
inline const char* spaceLabel (int p)
{
    static const char* const k[] { "Mode", "Over fields", "Scale", "Root", "Shift", "Rings" };
    return k[p];
}
inline juce::String bodyId (int slot, int p)  { return "b" + juce::String (slot + 1) + "_" + bodyKey (p); }
inline juce::String spaceId (int p)           { return juce::String ("space_") + spaceKey (p); }

// Диапазоны
constexpr float kMassMin = 0.1f, kMassMax = 10.0f;      // × масса тела в сцене
constexpr float kShapeOffset = 0.5f;                    // ± к форме орбиты сцены (у центра — сдвиг орбит вокруг него)
constexpr int kTransposeMax = 36;
constexpr int kRootMin = 0, kRootMax = 127;
constexpr int kCustomChoice = tb::kNumScales;           // последний пункт Scale — Custom (свой лад из Keys)

inline int scaleToChoice (int scale, int fallback)
{
    if (scale == tb::kCustomScale) return kCustomChoice;
    return scale >= 0 && scale < tb::kNumScales ? scale : fallback;
}
inline int choiceToScale (int choice) { return choice >= kCustomChoice ? tb::kCustomScale : juce::jlimit (0, tb::kNumScales - 1, choice); }

// Имена тел текущей сцены — для имён параметров (хост спрашивает из любого потока)
struct Names
{
    juce::String get (int slot) const { const juce::ScopedLock l (lock); return body[(size_t) slot]; }
    bool set (int slot, const juce::String& s)
    {
        const juce::ScopedLock l (lock);
        if (body[(size_t) slot] == s) return false;
        body[(size_t) slot] = s;
        return true;
    }
private:
    juce::CriticalSection lock;
    std::array<juce::String, tb::kMaxBodies> body;
};

template <class Base>
class Slot : public Base
{
public:
    template <class... A>
    Slot (const Names& n, int slotIndex, const char* whatLabel, A&&... args)
        : Base (std::forward<A> (args)...), names (n), slot (slotIndex), what (whatLabel) {}

    juce::String getName (int maxLen) const override
    {
        const auto body = slot < 0 ? juce::String ("Space") : names.get (slot);
        const auto head = slot < 0 ? body : juce::String (slot + 1) + " " + (body.isEmpty() ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) : body);
        return (head + ": " + what).substring (0, maxLen);
    }
private:
    const Names& names;
    const int slot;
    const char* what;
};

inline juce::StringArray scaleChoices()
{
    juce::StringArray s;
    for (int i = 0; i < tb::kNumScales; ++i) s.add (tb::scaleName (i));
    s.add ("Custom");
    return s;
}

inline void addTo (juce::AudioProcessorValueTreeState::ParameterLayout& layout, const Names& names)
{
    using namespace juce;
    auto note = [] (int v, int) { static const char* n[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                                  return String (n[v % 12]) + String (v / 12 - 1); };
    auto times = [] (float v, int) { return "x" + String (v, 2); };
    auto plus = [] (float v, int) { return (v >= 0 ? "+" : "") + String (v, 2); };
    NormalisableRange<float> mass (kMassMin, kMassMax);  mass.setSkewForCentre (1.0f);
    NormalisableRange<float> rings (0.25f, 4.0f);        rings.setSkewForCentre (1.0f);
    NormalisableRange<float> size ((float) tb::kOrbitSizeMin, (float) tb::kOrbitSizeMax); size.setSkewForCentre (1.0f);
    const auto scales = scaleChoices();

    for (int i = 0; i < tb::kMaxBodies; ++i)
    {
        auto id = [&] (int p) { return ParameterID { bodyId (i, p), 1 }; };
        auto lbl = [] (int p) { return bodyLabel (p); };
        layout.add (std::make_unique<Slot<AudioParameterFloat>> (names, i, lbl (Mass), id (Mass), bodyLabel (Mass), mass, 1.0f,
                        AudioParameterFloatAttributes().withStringFromValueFunction (times)));
        layout.add (std::make_unique<Slot<AudioParameterFloat>> (names, i, lbl (Rings), id (Rings), bodyLabel (Rings), rings, 1.0f,
                        AudioParameterFloatAttributes().withStringFromValueFunction (times)));
        layout.add (std::make_unique<Slot<AudioParameterFloat>> (names, i, lbl (Shape), id (Shape), bodyLabel (Shape),
                        NormalisableRange<float> (-kShapeOffset, kShapeOffset), 0.0f,
                        AudioParameterFloatAttributes().withStringFromValueFunction (plus)));
        layout.add (std::make_unique<Slot<AudioParameterFloat>> (names, i, lbl (Size), id (Size), bodyLabel (Size), size, 1.0f,
                        AudioParameterFloatAttributes().withStringFromValueFunction (times)));
        layout.add (std::make_unique<Slot<AudioParameterBool>> (names, i, lbl (Mute), id (Mute), bodyLabel (Mute), false));
        layout.add (std::make_unique<Slot<AudioParameterInt>> (names, i, lbl (Transpose), id (Transpose), bodyLabel (Transpose),
                        -kTransposeMax, kTransposeMax, 0));
        layout.add (std::make_unique<Slot<AudioParameterChoice>> (names, i, lbl (Scale), id (Scale), bodyLabel (Scale), scales, 4));
        layout.add (std::make_unique<Slot<AudioParameterInt>> (names, i, lbl (Root), id (Root), bodyLabel (Root), kRootMin, kRootMax, 48,
                        AudioParameterIntAttributes().withStringFromValueFunction (note)));
        layout.add (std::make_unique<Slot<AudioParameterInt>> (names, i, lbl (Octaves), id (Octaves), bodyLabel (Octaves), 1, 4, 1));
        layout.add (std::make_unique<Slot<AudioParameterInt>> (names, i, lbl (Shift), id (Shift), bodyLabel (Shift), -2, 2, 0));
        layout.add (std::make_unique<Slot<AudioParameterBool>> (names, i, lbl (High), id (High), bodyLabel (High), false));
    }
    auto sid = [] (int p) { return ParameterID { spaceId (p), 1 }; };
    layout.add (std::make_unique<Slot<AudioParameterChoice>> (names, -1, spaceLabel (SMode), sid (SMode), "Space mode",
                    StringArray { "Off", "Fill", "Sequence" }, 0));
    layout.add (std::make_unique<Slot<AudioParameterBool>> (names, -1, spaceLabel (SOver), sid (SOver), "Space over fields", false));
    layout.add (std::make_unique<Slot<AudioParameterChoice>> (names, -1, spaceLabel (SScale), sid (SScale), "Space scale", scales, 4));
    layout.add (std::make_unique<Slot<AudioParameterInt>> (names, -1, spaceLabel (SRoot), sid (SRoot), "Space root", kRootMin, kRootMax, 36,
                    AudioParameterIntAttributes().withStringFromValueFunction (note)));
    layout.add (std::make_unique<Slot<AudioParameterInt>> (names, -1, spaceLabel (SShift), sid (SShift), "Space shift", -2, 2, 0));
    layout.add (std::make_unique<Slot<AudioParameterFloat>> (names, -1, spaceLabel (SRings), sid (SRings), "Space rings", rings, 1.0f,
                    AudioParameterFloatAttributes().withStringFromValueFunction (times)));
}

// Значения параметров (атомики APVTS) и сами параметры (запись из message thread)
struct Refs
{
    std::array<std::array<std::atomic<float>*, kBodyProps>, tb::kMaxBodies> body {};
    std::array<std::atomic<float>*, kSpaceProps> space {};
    std::array<std::array<juce::RangedAudioParameter*, kBodyProps>, tb::kMaxBodies> bodyParam {};
    std::array<juce::RangedAudioParameter*, kSpaceProps> spaceParam {};

    void bind (juce::AudioProcessorValueTreeState& s)
    {
        for (int i = 0; i < tb::kMaxBodies; ++i)
            for (int p = 0; p < kBodyProps; ++p)
            {
                body[(size_t) i][(size_t) p] = s.getRawParameterValue (bodyId (i, p));
                bodyParam[(size_t) i][(size_t) p] = s.getParameter (bodyId (i, p));
                jassert (body[(size_t) i][(size_t) p] != nullptr);
            }
        for (int p = 0; p < kSpaceProps; ++p)
        {
            space[(size_t) p] = s.getRawParameterValue (spaceId (p));
            spaceParam[(size_t) p] = s.getParameter (spaceId (p));
        }
    }
    float get (int slot, int p) const { return body[(size_t) slot][(size_t) p]->load (std::memory_order_relaxed); }
    float getSpace (int p) const      { return space[(size_t) p]->load (std::memory_order_relaxed); }
};

// Что показывают параметры тела / Space при данном конфиге (без правки — как в сцене)
struct View
{
    float mass = 1, rings = 1, shape = 0, size = 1; bool mute = false; int transpose = 0, scale = 4, root = 48, octaves = 1, shift = 0;
    bool high = false;
};
struct SpaceView { int mode = 0; bool over = false; int scale = 4, root = 48, shift = 0; float rings = 1; };

// Параметр «другой», чем значение конфига: сравнение в шкале 0…1 самого параметра (float и скос шкалы теряют
// точность; значение из UI, записанное в параметр и прочитанное обратно, — то же самое). Порог больше, чем у write:
// после записи параметр всегда «тот же».
inline bool differs (const juce::RangedAudioParameter* p, float param, float view)
{
    return std::abs (p->convertTo0to1 (param) - p->convertTo0to1 (view)) > 1e-4f;
}

// Записать в параметр (UI → хост), если значение заметно другое; жестом — чтобы DAW могла записать автоматизацию.
// open != nullptr — идёт жест в окне плагина (зажата мышь, открыт список): жест параметра начинается при первой
// записи и закрывается вместе с жестом окна (endGesture) — в режиме Touch DAW держит значение, пока держат ручку.
inline void write (juce::RangedAudioParameter* p, float plain, std::vector<juce::RangedAudioParameter*>* open = nullptr)
{
    if (p == nullptr) return;
    const float n = p->convertTo0to1 (p->getNormalisableRange().snapToLegalValue (plain));
    if (std::abs (n - p->getValue()) <= 1e-5f) return;
    if (open != nullptr)
    {
        if (std::find (open->begin(), open->end(), p) == open->end()) { p->beginChangeGesture(); open->push_back (p); }
        p->setValueNotifyingHost (n);
        return;
    }
    p->beginChangeGesture();
    p->setValueNotifyingHost (n);
    p->endChangeGesture();
}

} // namespace hostctl
