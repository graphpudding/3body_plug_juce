#pragma once

#include "NoiseVoice.h"

#include "space/dsp/Math.h"
#include "space/dsp/Performance.h"
#include "space/dsp/VoiceManager.h"
#include "space/dsp/fx/FdnReverb.h"
#include "space/dsp/fx/StereoDelay.h"
#include "space/link/PhysicsAnalyzer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace space::noise
{

// Все настройки движка Space Noise (то, что в плагине — ручки).
struct NoiseEngineSettings
{
    NoiseParams voice;
    int polyphony = 8;

    float delayTime = 0.4f; // с
    float delayFeedback = 0.4f;
    float delayDamp = 0.3f;
    bool delayPingPong = true;
    float delayMix = 0.0f;

    float reverbSize = 0.7f;
    float reverbDecay = 4.0f; // с
    float reverbDamp = 0.4f;
    float reverbPredelay = 20.0f; // мс
    float reverbMix = 0.25f;

    float outputDb = 0.0f;
};

using space::link::BodyDrive;

// Насколько физика тела управляет его голосом (ручки встроенного режима).
// Все величины BodyDrive в среднем 0.5 ("как обычно"), поэтому макро
// Intensity двигается в обе стороны: быстрее обычного — выше, медленнее — ниже.
//   добавка к Intensity = Σ amount · (значение − 0.5) · 2
struct PhysicsAmounts
{
    float speedToIntensity = 0.5f; // быстро летит — громче, ярче, плотнее
    float accelToIntensity = 0.25f; // резкий поворот у тяжёлого тела — всплеск
    float closenessToIntensity = 0.35f;  // сближение с другим телом — нарастание
    float panAmount = 0.7f;         // положение по X -> стерео
};

// Движок Space Noise целиком: голоса, эффекты, выходная громкость.
// Без JUCE — его используют и плагин Space Noise, и встраивание (3Body).
//
// Порядок вызовов в аудиопотоке, на каждый блок:
//   setSettings(...)            — значения ручек
//   [setBodies(...)]            — только во встроенном режиме
//   noteOn/noteOff/... по ходу блока, render(...) между событиями
//
// Метка ноты (tag) — номер тела, которое её играет: одинаковые ноты разных
// тел звучат разными голосами, и каждый голос следует физике своего тела.
// -1 — нота ничья (обычный MIDI), физика на неё не влияет.
class NoiseEngine
{
public:
    static constexpr int kMaxVoices = 16;
    static constexpr int kMaxBodies = 16;

    // Вне аудиопотока.
    void prepare(double sampleRate, int /*maxBlockSize*/)
    {
        sr = sampleRate;
        voiceParams.performance = &performance;
        voices.prepare(sampleRate);
        delay.prepare(sampleRate);
        reverb.prepare(sampleRate);
        performance = {};
        // Как juce::SmoothedValue<float> с reset(sr, 0.02): линейный ход за 20 мс.
        gainSteps = static_cast<int>(std::floor(0.02 * sampleRate));
        gainCountdown = 0;
        firstSettings = true;
        if (linksEnabled)
            attachLinks();
    }

    // Включить управление голосов телами (встроенный режим). До первого вызова
    // движок звучит в точности как плагин Space Noise.
    void enableBodyLinks() noexcept
    {
        linksEnabled = true;
        attachLinks();
    }

    // Сразу выставить выходную громкость (без 20-мс хода) — после prepare().
    void setOutputGainImmediately(float db) noexcept
    {
        gainCurrent = gainTarget = dbToGain(db);
        gainCountdown = 0;
        firstSettings = false;
    }

    void setSettings(const NoiseEngineSettings& s) noexcept
    {
        voiceParams = s.voice;
        voiceParams.performance = &performance;
        voices.setPolyphony(s.polyphony);
        voices.setParams(voiceParams);

        delay.setTimeSeconds(s.delayTime);
        delay.setFeedback(s.delayFeedback);
        delay.setDamping(s.delayDamp);
        delay.setPingPong(s.delayPingPong);
        delay.setMix(s.delayMix);

        reverb.setSize(s.reverbSize);
        reverb.setDecaySeconds(s.reverbDecay);
        reverb.setDamping(s.reverbDamp);
        reverb.setPredelayMs(s.reverbPredelay);
        reverb.setMix(s.reverbMix);

        const float g = dbToGain(s.outputDb);
        if (firstSettings)
        {
            gainCurrent = gainTarget = g;
            gainCountdown = 0;
            firstSettings = false;
        }
        else
        {
            setGainTarget(g);
        }
    }

    // Состояние тел (раз в блок). amounts — ручки "сколько физики".
    void setBodies(const std::array<BodyDrive, kMaxBodies>& bodies, const PhysicsAmounts& amounts) noexcept
    {
        for (std::size_t t = 0; t < static_cast<std::size_t>(kMaxBodies); ++t)
        {
            const auto& b = bodies[t];
            if (!b.present)
                continue; // тело пропало из кадра — держим последнее состояние
            bodyLink[t].macroAdd = 2.0f * (amounts.speedToIntensity * (b.speed - 0.5f)
                                            + amounts.accelToIntensity * (b.accel - 0.5f)
                                            + amounts.closenessToIntensity * (b.closeness - 0.5f));
            bodyLink[t].pan = amounts.panAmount * b.pan;
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
        {
            const int tag = voices.getVoiceTag(i);
            if (tag < 0 || tag >= kMaxBodies)
                continue;
            const auto& src = bodyLink[static_cast<std::size_t>(tag)];
            links[i].macroAdd = src.macroAdd;
            links[i].pan = src.pan;
        }
    }

    // Подтяжка нот тела в полутонах (то, что 3Body MIDI шлёт pitch bend'ом).
    // Действует на все голоса с меткой body; применяется в следующем setBodies().
    // Действует сразу на звучащие ноты тела (отпущенные хвосты не гнутся).
    void setBodyPitch(int body, float semitones) noexcept
    {
        if (body < 0 || body >= kMaxBodies)
            return;
        bodyLink[static_cast<std::size_t>(body)].pitchAdd = semitones;
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
            if (voices.getVoiceTag(i) == body && voices.getVoice(i).isGateOn())
                links[i].pitchAdd = semitones;
    }

    // --- ноты и контроллеры ---
    // Нота тела сразу звучит с текущим состоянием этого тела (подтяжка, Intensity,
    // панорама) — без "доезда" от того, что было в голосе до неё.
    void noteOn(int note, float velocity, int tag = -1) noexcept
    {
        voices.noteOn(note, velocity, tag);
        if (!linksEnabled)
            return;
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
        {
            if (voices.getVoiceTag(i) != tag || voices.getVoice(i).getNote() != note || !voices.getVoice(i).isGateOn())
                continue;
            links[i] = tag >= 0 && tag < kMaxBodies ? bodyLink[static_cast<std::size_t>(tag)] : VoiceLink {};
            voices.getVoice(i).snapLink();
        }
    }
    void noteOff(int note, int tag = -1) noexcept { voices.noteOff(note, tag); }
    void allNotesOff() noexcept { voices.allNotesOff(); }
    void setSustainPedal(bool down) noexcept { voices.setSustainPedal(down); }
    void setModWheel(float v01) noexcept { performance.modWheel = v01; }
    void setAftertouch(float v01) noexcept { performance.aftertouch = v01; }
    void setPitchBend(float minus1to1) noexcept { performance.pitchBend = std::clamp(minus1to1, -1.0f, 1.0f); }

    // Смена сценария / Reset в 3Body: все ноты отпускаются (хвосты доигрывают
    // сами — без щелчка), состояние тел забывается.
    void resetBodies() noexcept
    {
        voices.allNotesOff();
        for (auto& b : bodyLink)
            b = {};
    }

    // Пишет (не добавляет) n сэмплов в l и r.
    void render(float* l, float* r, int n) noexcept
    {
        std::fill_n(l, n, 0.0f);
        std::fill_n(r, n, 0.0f);
        voices.render(l, r, n);
        performance.sampleClock += static_cast<std::uint64_t>(n);

        delay.process(l, r, n);
        reverb.process(l, r, n);

        for (int i = 0; i < n; ++i)
        {
            const float g = nextGain();
            l[i] = dsp::softClip(l[i] * g);
            r[i] = dsp::softClip(r[i] * g);
        }
    }

    int getNumActiveVoices() const noexcept { return voices.getNumActiveVoices(); }

private:
    static float dbToGain(float db) noexcept { return db > -60.0f ? std::pow(10.0f, db * 0.05f) : 0.0f; }

    void attachLinks() noexcept
    {
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
            voices.getVoice(i).setLink(&links[i]);
    }

    // Линейное сглаживание громкости — бит в бит как juce::SmoothedValue<float>,
    // чтобы вынос движка из плагина не изменил ни одного сэмпла.
    void setGainTarget(float g) noexcept
    {
        const float diff = std::fabs(g - gainTarget);
        if (!(diff > std::max(std::numeric_limits<float>::min(),
                              std::numeric_limits<float>::epsilon() * std::max(std::fabs(g), std::fabs(gainTarget)))))
            return;
        if (gainSteps <= 0)
        {
            gainCurrent = gainTarget = g;
            gainCountdown = 0;
            return;
        }
        gainTarget = g;
        gainCountdown = gainSteps;
        gainStep = (gainTarget - gainCurrent) / static_cast<float>(gainCountdown);
    }

    float nextGain() noexcept
    {
        if (gainCountdown <= 0)
            return gainTarget;
        --gainCountdown;
        if (gainCountdown > 0)
            gainCurrent += gainStep;
        else
            gainCurrent = gainTarget;
        return gainCurrent;
    }

    double sr = 48000.0;
    dsp::VoiceManager<NoiseVoice, kMaxVoices> voices;
    NoiseParams voiceParams;
    dsp::Performance performance;
    dsp::StereoDelay delay;
    dsp::FdnReverb reverb;
    std::array<VoiceLink, kMaxVoices> links {};
    std::array<VoiceLink, kMaxBodies> bodyLink {}; // последнее состояние каждого тела
    bool linksEnabled = false;

    int gainSteps = 0, gainCountdown = 0;
    float gainCurrent = 1.0f, gainTarget = 1.0f, gainStep = 0.0f;
    bool firstSettings = true;
};

} // namespace space::noise
