#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace space::dsp
{

enum class VoiceMode
{
    Poly,   // каждая нота — свой голос
    Mono,   // один голос, каждая нота перезапускает огибающие
    Legato  // один голос, связные ноты не перезапускают огибающие (только высоту)
};

// Распределяет MIDI-ноты по фиксированному пулу голосов. Шаблон — чтобы
// разные синты серии могли подставить свой голос. От VoiceT требуется:
//
//   prepare(sampleRate, seed)
//   start(note, velocity, order, glideFromNote)   — новая нота (голос может быть занят: тогда он
//                                                   сам быстро гасит старую)
//   retrigger(velocity, order)                    — та же нота ещё раз
//   retriggerTo(note, velocity, order)            — моно: новая высота + перезапуск огибающих
//   legatoTo(note, order)                         — моно: новая высота без перезапуска
//   release()
//   render(left, right, numSamples)               — добавляет звук в буферы
//   isActive(), isGateOn(), getNote(), getStartOrder()
//
// Poly-правила:
//  - та же нота уже звучит        -> перезапуск этого же голоса;
//  - есть свободный голос         -> берём его;
//  - все заняты (voice stealing)  -> крадём самый старый из отпущенных,
//                                    а если таких нет — самый старый вообще.
// Mono/Legato: стек зажатых нот, приоритет последней. Отпустили верхнюю —
// голос возвращается к предыдущей зажатой.
// Педаль сустейна (CC64): note-off откладывается до отпускания педали.
//
// Метка (tag) — кто играет ноту, например номер тела в 3Body. Одинаковые ноты
// с разными метками — разные голоса: одно тело не обрывает ноту другого.
// По умолчанию метка -1 у всех — поведение как без меток.
template <class VoiceT, std::size_t MaxVoices = 32>
class VoiceManager
{
public:
    static constexpr std::size_t kMaxVoices = MaxVoices;

    void prepare(double sampleRate) noexcept
    {
        for (std::size_t i = 0; i < kMaxVoices; ++i)
            voices[i].prepare(sampleRate, static_cast<std::uint32_t>(i + 1));
        sustained.fill(false);
        sustainPedal = false;
        heldCount = 0;
        lastNote = -1;
        tags.fill(-1);
    }

    void setPolyphony(int n) noexcept
    {
        polyphony = static_cast<std::size_t>(std::clamp(n, 1, static_cast<int>(kMaxVoices)));
    }

    void setMode(VoiceMode m) noexcept
    {
        if (m == mode)
            return;
        mode = m;
        allNotesOff();
    }

    VoiceMode getMode() const noexcept { return mode; }

    template <class ParamsT>
    void setParams(const ParamsT& p) noexcept
    {
        for (auto& v : voices)
            v.setParams(p);
    }

    void noteOn(int note, float velocity, int tag = -1) noexcept
    {
        const auto order = ++orderCounter;
        const int glideFrom = lastNote;
        lastNote = note;

        if (mode != VoiceMode::Poly)
        {
            monoNoteOn(note, velocity, order, glideFrom);
            return;
        }

        for (std::size_t i = 0; i < polyphony; ++i)
        {
            if (voices[i].isActive() && voices[i].getNote() == note && tags[i] == tag)
            {
                sustained[i] = false;
                voices[i].retrigger(velocity, order);
                return;
            }
        }

        const auto index = findVoiceToUse();
        sustained[index] = false;
        tags[index] = tag;
        voices[index].start(note, velocity, order, glideFrom);
    }

    void noteOff(int note, int tag = -1) noexcept
    {
        if (mode != VoiceMode::Poly)
        {
            monoNoteOff(note);
            return;
        }

        for (std::size_t i = 0; i < kMaxVoices; ++i)
        {
            auto& v = voices[i];
            if (v.isGateOn() && v.getNote() == note && tags[i] == tag)
            {
                if (sustainPedal)
                    sustained[i] = true;
                else
                    v.release();
            }
        }
    }

    void setSustainPedal(bool down) noexcept
    {
        sustainPedal = down;
        if (down)
            return;
        for (std::size_t i = 0; i < kMaxVoices; ++i)
        {
            if (sustained[i])
            {
                sustained[i] = false;
                voices[i].release();
            }
        }
    }

    void allNotesOff() noexcept
    {
        sustainPedal = false;
        sustained.fill(false);
        heldCount = 0;
        for (auto& v : voices)
            v.release();
    }

    // Рендерит все голоса, добавляя в left/right. Голоса за пределами
    // текущей полифонии тоже доигрывают свой хвост, если она уменьшилась.
    void render(float* left, float* right, int numSamples) noexcept
    {
        for (auto& v : voices)
            if (v.isActive())
                v.render(left, right, numSamples);
    }

    int getNumActiveVoices() const noexcept
    {
        return static_cast<int>(std::count_if(voices.begin(), voices.end(),
                                              [](const VoiceT& v) { return v.isActive(); }));
    }

    const VoiceT& getVoice(std::size_t i) const noexcept { return voices[i]; }
    VoiceT& getVoice(std::size_t i) noexcept { return voices[i]; }
    int getVoiceTag(std::size_t i) const noexcept { return tags[i]; }

private:
    // --- моно ---
    void monoNoteOn(int note, float velocity, std::uint64_t order, int glideFrom) noexcept
    {
        removeHeld(note);
        if (heldCount < held.size())
            held[heldCount++] = { note, velocity };

        auto& v = voices[0];
        sustained[0] = false;
        if (!v.isActive())
            v.start(note, velocity, order, glideFrom);
        else if (mode == VoiceMode::Legato && v.isGateOn())
            v.legatoTo(note, order);
        else
            v.retriggerTo(note, velocity, order);
    }

    void monoNoteOff(int note) noexcept
    {
        removeHeld(note);
        auto& v = voices[0];
        if (!v.isGateOn() || v.getNote() != note)
            return;

        if (heldCount > 0)
        {
            // Вернуться к предыдущей зажатой ноте.
            const auto prev = held[heldCount - 1];
            lastNote = prev.note;
            if (mode == VoiceMode::Legato)
                v.legatoTo(prev.note, ++orderCounter);
            else
                v.retriggerTo(prev.note, prev.velocity, ++orderCounter);
        }
        else if (sustainPedal)
        {
            sustained[0] = true;
        }
        else
        {
            v.release();
        }
    }

    void removeHeld(int note) noexcept
    {
        std::size_t w = 0;
        for (std::size_t r = 0; r < heldCount; ++r)
            if (held[r].note != note)
                held[w++] = held[r];
        heldCount = w;
    }

    // --- поли ---
    std::size_t findVoiceToUse() const noexcept
    {
        for (std::size_t i = 0; i < polyphony; ++i)
            if (!voices[i].isActive())
                return i;

        constexpr auto none = kMaxVoices;
        std::size_t oldestReleased = none;
        std::size_t oldest = 0;
        for (std::size_t i = 0; i < polyphony; ++i)
        {
            const auto& v = voices[i];
            if (!v.isGateOn() && !sustained[i]
                && (oldestReleased == none || v.getStartOrder() < voices[oldestReleased].getStartOrder()))
                oldestReleased = i;
            if (v.getStartOrder() < voices[oldest].getStartOrder())
                oldest = i;
        }
        return oldestReleased != none ? oldestReleased : oldest;
    }

    struct HeldNote
    {
        int note;
        float velocity;
    };

    std::array<VoiceT, kMaxVoices> voices;
    std::array<int, kMaxVoices> tags = [] { std::array<int, kMaxVoices> t {}; t.fill(-1); return t; }();
    std::array<bool, kMaxVoices> sustained {};
    std::array<HeldNote, 16> held {};
    std::size_t heldCount = 0;
    std::size_t polyphony = std::min<std::size_t>(16, MaxVoices);
    VoiceMode mode = VoiceMode::Poly;
    bool sustainPedal = false;
    int lastNote = -1;
    std::uint64_t orderCounter = 0;
};

} // namespace space::dsp
