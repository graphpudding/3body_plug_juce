#pragma once

#include "VaParams.h"

#include "space/dsp/Adsr.h"
#include "space/dsp/LadderFilter.h"
#include "space/dsp/Lfo.h"
#include "space/dsp/Math.h"
#include "space/dsp/PolyBlepOscillator.h"
#include "space/dsp/SvfFilter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace space::va
{

// Связь голоса с телом 3Body (встроенный режим, VaEngine): подтяжка ноты, панорама, яркость.
// Без связи (link == nullptr) голос звучит в точности как в плагине Space VA.
struct VaLink
{
    float pitchAdd = 0.0f;  // полутона
    float pan = 0.0f;       // −1..1
    float cutoffAdd = 0.0f; // полутона к частоте среза
};

// Голос субтрактивного синта:
//
//   [OSC1 x unison] ─┐
//   [OSC2 x unison] ─┼─> стерео-микс ──> [фильтр L/R] ──> [VCA] ──> out L/R
//   [SUB] [NOISE] ───┘                       ▲               ▲
//                                    filter env, LFO,     amp env, velocity,
//                                    velocity, keytrack,  LFO (тремоло/пан)
//                                    mod wheel, aftertouch
//
// Модуляция считается на "control rate" — раз в kControlInterval сэмплов
// (0.33 мс при 48 кГц): это на порядок дешевле, чем на каждом сэмпле, а на слух
// неотличимо. Огибающие и сам звук — на каждом сэмпле.
class VaVoice
{
public:
    static constexpr std::size_t kMaxUnison = 7;
    static constexpr int kControlInterval = 16;

    void prepare(double sr, std::uint32_t seed) noexcept
    {
        sampleRate = sr;
        rng.setSeed(seed);
        for (std::size_t u = 0; u < kMaxUnison; ++u)
        {
            osc1[u].setSampleRate(sr);
            osc2[u].setSampleRate(sr);
            drift[u].prepare(sr, seed * 31u + static_cast<std::uint32_t>(u));
        }
        sub.setSampleRate(sr);
        ladderL.setSampleRate(sr);
        ladderR.setSampleRate(sr);
        svfL.setSampleRate(sr);
        svfR.setSampleRate(sr);
        ampEnv.setSampleRate(sr);
        filterEnv.setSampleRate(sr);
        for (auto& l : lfo)
        {
            l.setSampleRate(sr);
            l.setSeed(seed * 7u + 3u);
        }
        vibrato.setSampleRate(sr);
        vibrato.setRate(5.5);
        vibrato.setShape(dsp::LfoShape::Sine);
        ampEnv.reset();
        filterEnv.reset();
        hasPending = false;
        gate = false;
        linkCoef = static_cast<float>(1.0 - std::exp(-kControlInterval / (0.03 * sr)));
    }

    // Встроенный режим: голос следует своему телу (сглаживание ~30 мс).
    void setLink(const VaLink* l) noexcept { link = l; }
    void snapLink() noexcept
    {
        if (link != nullptr)
            linkNow = *link;
    }

    void setParams(const VaParams& p) noexcept
    {
        params = &p;
        ampEnv.setParams(p.ampEnv);
        filterEnv.setParams(p.filterEnv);
    }

    // --- управление нотами (см. требования в VoiceManager.h) ---

    void start(int note, float velocity, std::uint64_t order, int glideFrom) noexcept
    {
        noteNumber = note;
        startOrder = order;
        gate = true;

        if (ampEnv.isActive())
        {
            // Голос крадут: быстро гасим старую ноту (3 мс), новая начнётся потом.
            pendingVelocity = velocity;
            pendingGlideFrom = glideFrom;
            hasPending = true;
            ampEnv.kill();
        }
        else
        {
            begin(note, velocity, glideFrom);
        }
    }

    void retrigger(float velocity, std::uint64_t order) noexcept
    {
        startOrder = order;
        gate = true;
        if (hasPending)
        {
            pendingVelocity = velocity;
            return;
        }
        setVelocity(velocity);
        ampEnv.noteOn();
        filterEnv.noteOn();
        retriggerLfos();
    }

    void retriggerTo(int note, float velocity, std::uint64_t order) noexcept
    {
        noteNumber = note;
        retrigger(velocity, order);
        if (!hasPending)
            setTargetPitch(note);
    }

    void legatoTo(int note, std::uint64_t order) noexcept
    {
        noteNumber = note;
        startOrder = order;
        gate = true;
        if (!hasPending)
            setTargetPitch(note);
    }

    void release() noexcept
    {
        gate = false;
        ampEnv.noteOff();
        filterEnv.noteOff();
    }

    bool isActive() const noexcept { return ampEnv.isActive() || hasPending; }
    bool isGateOn() const noexcept { return gate; }
    int getNote() const noexcept { return noteNumber; }
    std::uint64_t getStartOrder() const noexcept { return startOrder; }
    double getCurrentPitch() const noexcept { return currentPitch; }

    // --- звук ---

    void render(float* outL, float* outR, int numSamples) noexcept
    {
        const auto& p = *params;
        int i = 0;
        while (i < numSamples)
        {
            if (!ampEnv.isActive())
            {
                if (!hasPending)
                    return;
                hasPending = false;
                begin(noteNumber, pendingVelocity, pendingGlideFrom);
                if (!gate)
                    release();
            }

            if (controlCountdown == 0)
            {
                updateControl(p);
                controlCountdown = kControlInterval;
            }

            const int n = std::min(controlCountdown, numSamples - i);
            renderSamples(p, outL + i, outR + i, n);
            controlCountdown -= n;
            i += n;
        }
    }

private:
    void begin(int note, float velocity, int glideFrom) noexcept
    {
        const auto& p = *params;
        setVelocity(velocity);
        targetPitch = note;
        currentPitch = (p.glideSeconds > 0.0f && glideFrom >= 0) ? glideFrom : note;

        // Фаза: Free — случайная (как у аналоговых осцилляторов, аккорды не
        // складываются пиками, звук "живее"); Retrigger — с нуля (стабильная
        // атака, важна для басов и перкуссии).
        for (std::size_t u = 0; u < kMaxUnison; ++u)
        {
            osc1[u].reset(p.phaseRetrigger ? 0.0 : rng.next01());
            osc2[u].reset(p.phaseRetrigger ? 0.0 : rng.next01());
        }
        sub.reset(p.phaseRetrigger ? 0.0 : rng.next01());

        ladderL.reset();
        ladderR.reset();
        svfL.reset();
        svfR.reset();

        ampEnv.noteOn();
        filterEnv.reset();
        filterEnv.noteOn();
        lastFilterEnv = 0.0f;

        for (std::size_t k = 0; k < lfo.size(); ++k)
        {
            const auto& lp = p.lfo[k];
            if (lp.retrigger || p.performance == nullptr)
                lfo[k].reset(0.0);
            else // free-running: фаза из общих "часов", у всех голосов одинаковая
                lfo[k].reset(static_cast<double>(p.performance->sampleClock) * lp.rateHz / sampleRate);
        }
        vibrato.reset(0.0);

        controlCountdown = 0;
        firstControl = true;
        if (link != nullptr)
            linkNow = *link; // новая нота — сразу с текущим состоянием тела
    }

    void retriggerLfos() noexcept
    {
        for (std::size_t k = 0; k < lfo.size(); ++k)
            if (params->lfo[k].retrigger)
                lfo[k].reset(0.0);
    }

    void setVelocity(float v) noexcept
    {
        noteVelocity = v;
        // velToAmp = 0: громкость не зависит от силы удара; 1: полностью зависит.
        velocityGain = (1.0f - params->velToAmp * (1.0f - v)) * kHeadroom;
    }

    void setTargetPitch(int note) noexcept
    {
        targetPitch = note;
        if (params->glideSeconds <= 0.0f)
            currentPitch = note;
    }

    void updateControl(const VaParams& p) noexcept
    {
        static const Performance noPerformance {};
        const auto& perf = p.performance != nullptr ? *p.performance : noPerformance;

        // Glide (портаменто): высота экспоненциально подтягивается к целевой.
        if (p.glideSeconds > 0.0f)
        {
            const double coef = 1.0 - std::exp(-kControlInterval / (p.glideSeconds * sampleRate));
            currentPitch += (targetPitch - currentPitch) * coef;
        }
        else
        {
            currentPitch = targetPitch;
        }

        // LFO
        float pitchMod = 0.0f, cutoffMod = 0.0f, ampMod = 1.0f, panMod = 0.0f;
        for (std::size_t k = 0; k < lfo.size(); ++k)
        {
            const auto& lp = p.lfo[k];
            lfo[k].setRate(lp.rateHz);
            lfo[k].setShape(lp.shape);
            const float v = lfo[k].advance(kControlInterval);
            switch (lp.dest)
            {
                case LfoDest::Off: break;
                // квадратичная шкала: мелкие значения (вибрато) настраиваются точно
                case LfoDest::Pitch: pitchMod += v * lp.amount * std::fabs(lp.amount) * 12.0f; break;
                case LfoDest::Cutoff: cutoffMod += v * lp.amount * 48.0f; break;
                case LfoDest::Amp:
                    ampMod *= 1.0f - std::fabs(lp.amount) * (0.5f + 0.5f * v * (lp.amount >= 0.0f ? 1.0f : -1.0f));
                    break;
                case LfoDest::Pan: panMod += v * lp.amount; break;
            }
        }

        // Вибрато от колеса модуляции и aftertouch (до 1 полутона).
        const float vibDepth = std::clamp(perf.modWheel * p.mwVibrato + perf.aftertouch * p.atVibrato, 0.0f, 1.0f);
        const float vib = vibrato.advance(kControlInterval) * vibDepth;

        double pitch = currentPitch + perf.pitchBend * p.bendRange + pitchMod + vib;
        if (link != nullptr)
        {
            linkNow.pitchAdd += (link->pitchAdd - linkNow.pitchAdd) * linkCoef;
            linkNow.pan += (link->pan - linkNow.pan) * linkCoef;
            linkNow.cutoffAdd += (link->cutoffAdd - linkNow.cutoffAdd) * linkCoef;
            pitch += static_cast<double>(linkNow.pitchAdd);
            panMod += linkNow.pan;
        }

        // Unison: копии расстроены симметрично вокруг центра и разведены по стерео.
        const auto n = static_cast<std::size_t>(std::clamp(p.unisonVoices, 1, static_cast<int>(kMaxUnison)));
        activeUnison = n;
        const float norm = std::sqrt(2.0f / static_cast<float>(n));
        const double osc2Offset = p.osc2Octave * 12.0 + p.osc2Semitone + p.osc2FineCents * 0.01;
        float drift0 = 0.0f;
        for (std::size_t u = 0; u < n; ++u)
        {
            const float pos = n > 1 ? 2.0f * static_cast<float>(u) / static_cast<float>(n - 1) - 1.0f : 0.0f;
            const float dr = drift[u].advance(kControlInterval) * p.drift;
            if (u == 0)
                drift0 = dr;
            // дрейф до ±12 центов
            const double base = pitch + pos * p.unisonDetuneCents * 0.01 + dr * 0.12;
            osc1[u].setFrequency(dsp::pitchToHz(base));
            osc2[u].setFrequency(dsp::pitchToHz(base + osc2Offset));

            // равномощное панорамирование
            const float angle = (1.0f + pos * p.unisonSpread) * 0.25f * static_cast<float>(dsp::kPi);
            gainL[u] = std::cos(angle) * norm;
            gainR[u] = std::sin(angle) * norm;
        }
        sub.setFrequency(dsp::pitchToHz(pitch - 12.0));
        sub.setWaveform(p.subSine ? dsp::Waveform::Sine : dsp::Waveform::Square);
        for (std::size_t u = 0; u < n; ++u)
        {
            osc1[u].setWaveform(p.osc1Wave);
            osc2[u].setWaveform(p.osc2Wave);
        }

        // Частота среза считается в полутонах: так модуляция "звучит" одинаково
        // на любой высоте (+12 = на октаву ярче), как в аналоговых синтах (1 В/окт).
        const double cutoffPitch = dsp::hzToPitch(p.cutoffHz)
                                 + lastFilterEnv * p.filterEnvAmount
                                 + p.keyTrack * (currentPitch - 60.0)
                                 + p.velToCutoff * (noteVelocity - 1.0f)
                                 + cutoffMod
                                 + perf.modWheel * p.mwCutoff
                                 + perf.aftertouch * p.atCutoff
                                 + drift0 * 1.5f // аналоговый "разброс" фильтра
                                 + (link != nullptr ? linkNow.cutoffAdd : 0.0f);
        const double hz = std::clamp(dsp::pitchToHz(cutoffPitch), 16.0, sampleRate * 0.45);

        filterType = p.filterType;
        if (filterType == FilterType::Ladder24)
        {
            ladderL.setCutoff(hz);
            ladderR.setCutoff(hz);
            ladderL.setResonance(p.resonance);
            ladderR.setResonance(p.resonance);
            ladderL.setDrive(p.drive);
            ladderR.setDrive(p.drive);
        }
        else
        {
            const auto mode = filterType == FilterType::LowPass12   ? dsp::SvfFilter::Mode::LowPass
                            : filterType == FilterType::BandPass12 ? dsp::SvfFilter::Mode::BandPass
                                                                   : dsp::SvfFilter::Mode::HighPass;
            for (auto* f : { &svfL, &svfR })
            {
                f->setMode(mode);
                f->setCutoff(hz);
                f->setResonance(p.resonance);
                f->setDrive(p.drive);
            }
        }

        // Тремоло и панораму LFO меняем линейной рампой внутри control-блока,
        // иначе быстрые LFO давали бы "ступеньки" (треск).
        const float pan = std::clamp(panMod, -1.0f, 1.0f);
        if (firstControl)
        {
            ampModCurrent = ampMod;
            panCurrent = pan;
            firstControl = false;
        }
        ampModStep = (ampMod - ampModCurrent) / kControlInterval;
        panStep = (pan - panCurrent) / kControlInterval;
    }

    void renderSamples(const VaParams& p, float* outL, float* outR, int n) noexcept
    {
        const std::size_t u = activeUnison;
        const float lvl1 = p.osc1Level, lvl2 = p.osc2Level;
        const float lvlSub = p.subLevel * 0.7071f, lvlNoise = p.noiseLevel * 0.35f;
        const bool ladder = filterType == FilterType::Ladder24;

        for (int i = 0; i < n; ++i)
        {
            lastFilterEnv = filterEnv.process();

            float l = 0.0f, r = 0.0f;
            for (std::size_t k = 0; k < u; ++k)
            {
                float s = 0.0f;
                if (lvl1 > 0.0f) s += osc1[k].process() * lvl1;
                if (lvl2 > 0.0f) s += osc2[k].process() * lvl2;
                l += s * gainL[k];
                r += s * gainR[k];
            }
            float c = 0.0f;
            if (lvlSub > 0.0f) c += sub.process() * lvlSub;
            if (lvlNoise > 0.0f) c += rng.nextBipolar() * lvlNoise;
            l += c;
            r += c;

            if (ladder)
            {
                l = ladderL.process(l);
                r = ladderR.process(r);
            }
            else
            {
                l = svfL.process(l);
                r = svfR.process(r);
            }

            const float a = ampEnv.process() * velocityGain * ampModCurrent;
            ampModCurrent += ampModStep;
            const float panL = 1.0f - std::max(0.0f, panCurrent);
            const float panR = 1.0f + std::min(0.0f, panCurrent);
            panCurrent += panStep;

            outL[i] += l * a * panL;
            outR[i] += r * a * panR;
        }
    }

    // -6 dB на голос: запас, чтобы аккорд из многих нот не клиппил.
    static constexpr float kHeadroom = 0.5f;

    const VaParams* params = nullptr;
    const VaLink* link = nullptr;
    VaLink linkNow;
    float linkCoef = 0.1f;
    double sampleRate = 48000.0;
    dsp::Random rng;

    std::array<dsp::PolyBlepOscillator, kMaxUnison> osc1, osc2;
    std::array<dsp::Drift, kMaxUnison> drift;
    std::array<float, kMaxUnison> gainL {}, gainR {};
    dsp::PolyBlepOscillator sub;
    dsp::LadderFilter ladderL, ladderR;
    dsp::SvfFilter svfL, svfR;
    dsp::Adsr ampEnv, filterEnv;
    std::array<dsp::Lfo, 2> lfo;
    dsp::Lfo vibrato;

    FilterType filterType = FilterType::Ladder24;
    std::size_t activeUnison = 1;
    int controlCountdown = 0;
    bool firstControl = true;
    float lastFilterEnv = 0.0f;
    float ampModCurrent = 1.0f, ampModStep = 0.0f;
    float panCurrent = 0.0f, panStep = 0.0f;

    int noteNumber = -1;
    bool gate = false;
    float noteVelocity = 1.0f, velocityGain = 0.0f;
    double currentPitch = 60.0, targetPitch = 60.0;
    std::uint64_t startOrder = 0;

    bool hasPending = false;
    float pendingVelocity = 0.0f;
    int pendingGlideFrom = -1;
};

} // namespace space::va
