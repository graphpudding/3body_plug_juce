#pragma once

// Space VA без JUCE: голоса + хорус + дилей + реверб + громкость — то же, что в плагине
// Space VA (PluginProcessor), но для встраивания (3Body, docs/EMBEDDING.md).
//
// Порядок вызовов в аудиопотоке, на каждый блок:
//   setSettings(...)            — значения ручек
//   [setBodies(...)]            — только во встроенном режиме
//   noteOn/noteOff/... по ходу блока, render(...) между событиями
//
// Метка ноты (tag) — номер тела: одинаковые ноты разных тел — разные голоса, голос
// следует физике своего тела. -1 — нота ничья (обычный MIDI), физика на неё не влияет.
// Физика в VA: положение тела — панорама; скорость и ускорение (резкие повороты) — ярче фильтр.

#include "VaVoice.h"

#include "space/dsp/VoiceManager.h"
#include "space/dsp/fx/Chorus.h"
#include "space/dsp/fx/FdnReverb.h"
#include "space/dsp/fx/StereoDelay.h"
#include "space/link/PhysicsAnalyzer.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace space::va
{

struct VaEngineSettings
{
    VaParams voice;
    dsp::VoiceMode mode = dsp::VoiceMode::Poly;
    int polyphony = 16;

    float chorusRate = 0.6f, chorusDepth = 0.5f, chorusMix = 0.3f;
    double delaySeconds = 0.375;
    float delayFeedback = 0.35f, delayDamp = 0.4f, delayMix = 0.15f;
    bool delayPingPong = true;
    float reverbSize = 0.7f, reverbDecay = 5.0f, reverbDamp = 0.4f, reverbPredelay = 20.0f, reverbMix = 0.25f;
    float outputDb = -12.0f;
};

// Сколько физики в звук (ручки встроенного режима), 0..1.
struct VaPhysicsAmounts
{
    float speedToBrightness = 0.3f;
    float accelToBrightness = 0.3f;
    float panAmount = 0.7f;
};

class VaEngine
{
public:
    static constexpr int kMaxVoices = 16;
    static constexpr int kMaxBodies = 16;
    static constexpr float kBrightnessSemis = 24.0f; // ±полутона среза на всю ручку

    void prepare(double sampleRate, int /*maxBlockSize*/)
    {
        voiceParams.performance = &performance;
        voices.prepare(sampleRate);
        chorus.prepare(sampleRate);
        delay.prepare(sampleRate);
        reverb.prepare(sampleRate);
        performance = {};
        gainSteps = static_cast<int>(std::floor(0.02 * sampleRate));
        gainCountdown = 0;
        firstSettings = true;
        if (linksEnabled)
            attachLinks();
    }

    // Встроенный режим: голоса следуют телам. До первого вызова — как плагин Space VA.
    void enableBodyLinks() noexcept
    {
        linksEnabled = true;
        attachLinks();
    }

    void setSettings(const VaEngineSettings& s) noexcept
    {
        voiceParams = s.voice;
        voiceParams.performance = &performance;
        voices.setMode(s.mode);
        voices.setPolyphony(s.polyphony);
        voices.setParams(voiceParams);

        chorus.setRate(s.chorusRate);
        chorus.setDepth(s.chorusDepth);
        chorus.setMix(s.chorusMix);
        delay.setTimeSeconds(s.delaySeconds);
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
        else if (g != gainTarget)
        {
            gainTarget = g;
            gainCountdown = std::max(1, gainSteps);
            gainStep = (gainTarget - gainCurrent) / static_cast<float>(gainCountdown);
        }
    }

    // Состояние тел (раз в блок).
    void setBodies(const std::array<link::BodyDrive, kMaxBodies>& bodies, const VaPhysicsAmounts& a) noexcept
    {
        for (std::size_t t = 0; t < static_cast<std::size_t>(kMaxBodies); ++t)
        {
            const auto& b = bodies[t];
            if (!b.present)
                continue;
            bodyLink[t].cutoffAdd = 2.0f * kBrightnessSemis
                                  * (a.speedToBrightness * (b.speed - 0.5f) + a.accelToBrightness * (b.accel - 0.5f));
            bodyLink[t].pan = a.panAmount * b.pan;
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
        {
            const int tag = voices.getVoiceTag(i);
            if (tag < 0 || tag >= kMaxBodies)
                continue;
            links[i].cutoffAdd = bodyLink[static_cast<std::size_t>(tag)].cutoffAdd;
            links[i].pan = bodyLink[static_cast<std::size_t>(tag)].pan;
        }
    }

    // Подтяжка нот тела в полутонах (бенд 3Body MIDI): сразу на звучащие ноты тела и на следующие.
    void setBodyPitch(int body, float semitones) noexcept
    {
        if (body < 0 || body >= kMaxBodies)
            return;
        bodyLink[static_cast<std::size_t>(body)].pitchAdd = semitones;
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
            if (voices.getVoiceTag(i) == body && voices.getVoice(i).isGateOn())
                links[i].pitchAdd = semitones;
    }

    void noteOn(int note, float velocity, int tag = -1) noexcept
    {
        voices.noteOn(note, velocity, tag);
        if (!linksEnabled)
            return;
        for (std::size_t i = 0; i < static_cast<std::size_t>(kMaxVoices); ++i)
        {
            if (voices.getVoiceTag(i) != tag || voices.getVoice(i).getNote() != note || !voices.getVoice(i).isGateOn())
                continue;
            links[i] = tag >= 0 && tag < kMaxBodies ? bodyLink[static_cast<std::size_t>(tag)] : VaLink {};
            voices.getVoice(i).snapLink();
        }
    }
    void noteOff(int note, int tag = -1) noexcept { voices.noteOff(note, tag); }
    void allNotesOff() noexcept { voices.allNotesOff(); }
    void setSustainPedal(bool down) noexcept { voices.setSustainPedal(down); }
    void setModWheel(float v01) noexcept { performance.modWheel = v01; }
    void setAftertouch(float v01) noexcept { performance.aftertouch = v01; }
    void setPitchBend(float minus1to1) noexcept { performance.pitchBend = std::clamp(minus1to1, -1.0f, 1.0f); }

    // Смена сценария / Reset: ноты отпускаются (хвосты доигрывают), состояние тел забывается.
    void resetBodies() noexcept
    {
        voices.allNotesOff();
        for (auto& b : bodyLink)
            b = {};
    }

    // Пишет (не добавляет) n сэмплов. Цепочка как в плагине: голоса → хорус → дилей → реверб → громкость.
    void render(float* l, float* r, int n) noexcept
    {
        std::fill_n(l, n, 0.0f);
        std::fill_n(r, n, 0.0f);
        voices.render(l, r, n);
        performance.sampleClock += static_cast<std::uint64_t>(n);
        chorus.process(l, r, n);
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

    float nextGain() noexcept
    {
        if (gainCountdown <= 0)
            return gainTarget;
        if (--gainCountdown > 0)
            gainCurrent += gainStep;
        else
            gainCurrent = gainTarget;
        return gainCurrent;
    }

    dsp::VoiceManager<VaVoice, kMaxVoices> voices;
    VaParams voiceParams;
    Performance performance;
    dsp::Chorus chorus;
    dsp::StereoDelay delay;
    dsp::FdnReverb reverb;
    std::array<VaLink, kMaxVoices> links {};
    std::array<VaLink, kMaxBodies> bodyLink {};
    bool linksEnabled = false;

    float gainCurrent = 0.0f, gainTarget = 0.0f, gainStep = 0.0f;
    int gainSteps = 960, gainCountdown = 0;
    bool firstSettings = true;
};

} // namespace space::va
