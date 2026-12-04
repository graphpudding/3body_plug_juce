#pragma once

#include "NoiseParams.h"

#include "space/dsp/Adsr.h"
#include "space/dsp/ChirpCloud.h"
#include "space/dsp/ColoredNoise.h"
#include "space/dsp/GrainCloud.h"
#include "space/dsp/Lfo.h"
#include "space/dsp/Math.h"
#include "space/dsp/PolyBlepOscillator.h"
#include "space/dsp/SvfFilter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace space::noise
{

// Голос Space Noise — четыре слоя, сумма -> перегруз -> VCA:
//
//   [цветной шум L/R] -> [банк 1..4 фильтров, полосы плавают] -> турбулентность ─┐
//   [облако частиц: щелчки/шорохи -> резонаторы]  (песок, лёд, Гейгер, пульсар) ─┤
//   [тон: 2 осциллятора с биениями -> lowpass, дрейф, уход высоты, бипы]        ─┼─> drive -> VCA -> out
//   [события-чирпы: свипы тона или шума по стерео] (хор, вистлеры, метеоры)    ─┘
//
// Макро "Intensity" (ручка + колесо + aftertouch) одновременно двигает
// несколько параметров — это "газ" двигателя, "сила потока" песка и т.п.
// Внешнее управление одним голосом — когда синт встроен в 3Body и голос
// следует за своим телом. Значения — цели; голос сам их сглаживает (~30 мс),
// поэтому их можно обновлять раз в аудиоблок любого размера.
struct VoiceLink
{
    float macroAdd = 0.0f; // добавка к макро Intensity (0..1 и больше — обрежется)
    float pitchAdd = 0.0f; // полутона (подтяжка ноты телом)
    float pan = 0.0f;      // -1..1 (баланс; в центре звук не меняется)
};

class NoiseVoice
{
public:
    static constexpr int kControlInterval = 16;
    static constexpr std::size_t kMaxBands = 4;

    void prepare(double sr, std::uint32_t seed) noexcept
    {
        sampleRate = sr;
        rng.setSeed(seed);
        noiseL.setSeed(seed * 101u + 1u);
        noiseR.setSeed(seed * 211u + 7u);
        for (std::size_t b = 0; b < kMaxBands; ++b)
        {
            filtL[b].setSampleRate(sr);
            filtR[b].setSampleRate(sr);
            bandLfo[b].setSampleRate(sr);
            bandLfo[b].setSeed(seed * 13u + static_cast<std::uint32_t>(b) * 977u);
            bandLfo[b].setShape(dsp::LfoShape::SmoothRandom);
        }
        turbLfo.setSampleRate(sr);
        turbLfo.setSeed(seed * 17u + 5u);
        turbLfo.setShape(dsp::LfoShape::SmoothRandom);
        driftLfo.setSampleRate(sr);
        driftLfo.setSeed(seed * 19u + 11u);
        driftLfo.setShape(dsp::LfoShape::SmoothRandom);
        driftLfo.setRate(0.08);
        grains.prepare(sr, seed * 23u + 3u);
        chirps.prepare(sr, seed * 29u + 13u);
        toneA.setSampleRate(sr);
        toneB.setSampleRate(sr);
        toneFilter.setSampleRate(sr);
        toneFilter.setMode(dsp::SvfFilter::Mode::LowPass);
        toneFilter.setDrive(0.0f);
        ampEnv.setSampleRate(sr);
        modEnv.setSampleRate(sr);
        ampEnv.reset();
        modEnv.reset();
        gate = false;
        hasPending = false;
        linkCoef = static_cast<float>(1.0 - std::exp(-kControlInterval / (0.03 * sr)));
    }

    // nullptr — голос живёт как обычно (так в самостоятельном плагине).
    void setLink(const VoiceLink* l) noexcept { link = l; }

    // Сразу принять текущие значения связи, без сглаживания (новая нота тела).
    void snapLink() noexcept
    {
        if (link == nullptr)
            return;
        linkNow = *link;
        updatePanTargets();
        panL = panTargetL;
        panR = panTargetR;
    }

    void setParams(const NoiseParams& p) noexcept
    {
        params = &p;
        ampEnv.setParams(p.ampEnv);
        modEnv.setParams(p.modEnv);
    }

    // --- управление нотами (интерфейс VoiceManager) ---

    void start(int note, float velocity, std::uint64_t order, int /*glideFrom*/) noexcept
    {
        if (link != nullptr && !isActive())
            linkNow = *link; // новая нота — сразу с текущими значениями тела, без "доезда"
        noteNumber = note;
        startOrder = order;
        gate = true;
        if (ampEnv.isActive())
        {
            pendingVelocity = velocity;
            hasPending = true;
            ampEnv.kill();
        }
        else
        {
            begin(velocity);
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
        modEnv.noteOn();
    }

    void retriggerTo(int note, float velocity, std::uint64_t order) noexcept
    {
        noteNumber = note;
        retrigger(velocity, order);
    }

    void legatoTo(int note, std::uint64_t order) noexcept
    {
        noteNumber = note;
        startOrder = order;
        gate = true;
    }

    void release() noexcept
    {
        gate = false;
        ampEnv.noteOff();
        modEnv.noteOff();
    }

    bool isActive() const noexcept { return ampEnv.isActive() || hasPending; }
    bool isGateOn() const noexcept { return gate; }
    int getNote() const noexcept { return noteNumber; }
    std::uint64_t getStartOrder() const noexcept { return startOrder; }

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
                begin(pendingVelocity);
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
    void begin(float velocity) noexcept
    {
        setVelocity(velocity);
        ampEnv.noteOn();
        modEnv.reset();
        modEnv.noteOn();
        for (std::size_t b = 0; b < kMaxBands; ++b)
        {
            filtL[b].reset();
            filtR[b].reset();
            bandLfo[b].reset(rng.next01());
        }
        turbLfo.reset(rng.next01());
        driftLfo.reset(rng.next01());
        grains.reset();
        chirps.reset();
        toneA.reset(rng.next01());
        toneB.reset(rng.next01());
        toneFilter.reset();
        beepPhase = 0.0;
        beepGate = 0.0f;
        beepPitch = 0.0f;
        secondsSinceStart = 0.0;
        lastModEnv = 0.0f;
        controlCountdown = 0;
        firstControl = true;
    }

    void setVelocity(float v) noexcept
    {
        velocityGain = (1.0f - params->velToAmp * (1.0f - v)) * kHeadroom;
    }

    void updatePanTargets() noexcept
    {
        if (std::fabs(linkNow.pan) < 1.0e-6f)
        {
            panTargetL = panTargetR = 1.0f; // ровно центр — ровно 1 (бит в бит как без связи)
            return;
        }
        const float a = (std::clamp(linkNow.pan, -1.0f, 1.0f) + 1.0f) * 0.25f * static_cast<float>(dsp::kPi);
        panTargetL = std::cos(a) * 1.41421356f;
        panTargetR = std::sin(a) * 1.41421356f;
    }

    void updateControl(const NoiseParams& p) noexcept
    {
        static const dsp::Performance noPerformance {};
        const auto& perf = p.performance != nullptr ? *p.performance : noPerformance;
        const double dt = kControlInterval / sampleRate;
        secondsSinceStart += dt;

        double notePitch = static_cast<float>(noteNumber) + perf.pitchBend * 2.0f;
        if (link != nullptr)
        {
            linkNow.macroAdd += (link->macroAdd - linkNow.macroAdd) * linkCoef;
            linkNow.pitchAdd += (link->pitchAdd - linkNow.pitchAdd) * linkCoef;
            linkNow.pan += (link->pan - linkNow.pan) * linkCoef;
            macro = std::clamp(p.macro + perf.modWheel + perf.aftertouch + linkNow.macroAdd, 0.0f, 1.0f);
            notePitch += static_cast<double>(linkNow.pitchAdd);
            // Баланс: в центре 1/1, до упора в сторону — √2 в одном канале, 0 в другом.
            updatePanTargets();
        }
        else
        {
            macro = std::clamp(p.macro + perf.modWheel + perf.aftertouch, 0.0f, 1.0f);
        }

        // Турбулентность: случайная "рваная" модуляция, как у пламени или ветра.
        turbLfo.setRate(p.turbulenceRate);
        const float turbAmount = std::clamp(p.turbulence + macro * p.macroToTurbulence, 0.0f, 1.0f);
        const float turb = turbLfo.advance(kControlInterval);
        turbGainTarget = 1.0f - turbAmount * 0.6f * (0.5f - 0.5f * turb);

        // --- шум: банк фильтров ---
        bandCount = static_cast<std::size_t>(std::clamp(p.bands, 1, static_cast<int>(kMaxBands)));
        const double basePitch = dsp::hzToPitch(p.cutoffHz) + p.keyTrack * (notePitch - 60.0)
                               + lastModEnv * p.modEnvToCutoff + macro * p.macroToCutoff
                               + turb * turbAmount * 7.0;
        const auto mode = p.filterMode == NoiseFilterMode::LowPass  ? dsp::SvfFilter::Mode::LowPass
                        : p.filterMode == NoiseFilterMode::BandPass ? dsp::SvfFilter::Mode::BandPass
                                                                    : dsp::SvfFilter::Mode::HighPass;
        for (std::size_t b = 0; b < bandCount; ++b)
        {
            bandLfo[b].setRate(p.bandDriftRate * (0.7 + 0.15 * static_cast<double>(b)));
            const float drift = bandLfo[b].advance(kControlInterval) * p.bandDrift;
            const double centre = static_cast<double>(b) - 0.5 * static_cast<double>(bandCount - 1);
            const double pitch = basePitch + (centre * p.bandSpread + drift) * 12.0;
            const double hz = std::clamp(dsp::pitchToHz(pitch), 20.0, sampleRate * 0.45);
            for (auto* f : { &filtL[b], &filtR[b] })
            {
                f->setMode(mode);
                f->setCutoff(hz);
                f->setResonance(p.resonance);
                f->setDrive(0.0f);
            }
        }
        bandNorm = 1.0f / std::sqrt(static_cast<float>(bandCount));

        // --- частицы ---
        densityScale = static_cast<float>(std::exp2(static_cast<double>(lastModEnv * p.modEnvToDensity
                                                                         + macro * p.macroToDensity)
                                                     + p.grainDensityKeyTrack * (notePitch - 60.0) / 12.0));
        grainFreqScale = static_cast<float>(std::exp2(p.grainKeyTrack * (notePitch - 60.0) / 12.0));
        noteHz = dsp::pitchToHz(notePitch);

        // --- тон ---
        if (p.toneLevel > 0.0f)
        {
            driftValue = driftLfo.advance(kControlInterval);
            const double pitchEnv = p.pitchEnvAmount * (1.0 - std::exp(-secondsSinceStart / std::fmax(0.01f, p.pitchEnvTime)));
            if (p.beepRate > 0.0f)
            {
                beepPhase += p.beepRate * dt;
                if (beepPhase >= 1.0)
                {
                    beepPhase -= std::floor(beepPhase);
                    beepPitch = std::round(p.beepRandomPitch * rng.nextBipolar());
                }
            }
            const double tonePitch = notePitch + p.toneOctave * 12.0 + pitchEnv + driftValue * p.toneDrift
                                   + macro * p.macroToPitch + beepPitch;
            const double hz = dsp::pitchToHz(tonePitch);
            toneA.setFrequency(hz);
            toneB.setFrequency(hz + p.toneBeatHz);
            toneA.setWaveform(p.toneWave);
            toneB.setWaveform(p.toneWave);
            toneFilter.setCutoff(std::clamp(hz * std::exp2(1.0 + 7.0 * p.toneBrightness), 30.0, sampleRate * 0.45));
            toneFilter.setResonance(0.1f);
            beepTarget = p.beepRate <= 0.0f ? 1.0f : (beepPhase < p.beepDuty ? 1.0f : 0.0f);
        }

        chirpRateScale = static_cast<float>(std::exp2(static_cast<double>(macro * p.macroToChirpRate)));
        chirpFreqScale = static_cast<float>(std::exp2(p.chirpKeyTrack * (notePitch - 60.0) / 12.0));

        const float driveAmount = std::clamp(p.drive + macro * p.macroToDrive, 0.0f, 1.0f);
        drivePre = std::exp2(driveAmount * 5.0f);
        drivePost = 1.0f / std::pow(drivePre, 0.6f);
        driveOn = driveAmount > 0.001f;
        levelScale = 1.0f - p.macroToLevel * (1.0f - macro);

        if (firstControl)
        {
            turbGain = turbGainTarget;
            firstControl = false;
        }
        turbStep = (turbGainTarget - turbGain) / kControlInterval;
    }

    void renderSamples(const NoiseParams& p, float* outL, float* outR, int n) noexcept
    {
        std::array<float, kControlInterval> bufL {}, bufR {};

        // Слои 2 и 4 рендерятся блоком сразу в буфер.
        if (p.grainLevel > 0.0f)
        {
            std::array<float, kControlInterval> gl {}, gr {};
            grains.process(p.grain, densityScale, grainFreqScale, noteHz, gl.data(), gr.data(), n);
            for (int i = 0; i < n; ++i)
            {
                bufL[static_cast<std::size_t>(i)] += gl[static_cast<std::size_t>(i)] * p.grainLevel;
                bufR[static_cast<std::size_t>(i)] += gr[static_cast<std::size_t>(i)] * p.grainLevel;
            }
        }
        if (p.chirpLevel > 0.0f)
        {
            std::array<float, kControlInterval> cl {}, cr {};
            chirps.process(p.chirp, chirpRateScale, chirpFreqScale, cl.data(), cr.data(), n);
            for (int i = 0; i < n; ++i)
            {
                bufL[static_cast<std::size_t>(i)] += cl[static_cast<std::size_t>(i)] * p.chirpLevel;
                bufR[static_cast<std::size_t>(i)] += cr[static_cast<std::size_t>(i)] * p.chirpLevel;
            }
        }

        for (int k = 0; k < n; ++k)
        {
            const auto i = static_cast<std::size_t>(k);
            lastModEnv = modEnv.process();
            float l = bufL[i], r = bufR[i];

            if (p.noiseLevel > 0.0f)
            {
                noiseL.setColor(p.noiseColor);
                noiseR.setColor(p.noiseColor);
                const float a = noiseL.process();
                const float b = noiseR.process();
                // width: 0 — одинаковый шум в обоих каналах (моно), 1 — независимый
                const float nl = a;
                const float nr = a + (b - a) * p.noiseWidth;
                float fl = 0.0f, fr = 0.0f;
                for (std::size_t bnd = 0; bnd < bandCount; ++bnd)
                {
                    fl += filtL[bnd].process(nl);
                    fr += filtR[bnd].process(nr);
                }
                const float g = p.noiseLevel * bandNorm * turbGain;
                l += fl * g;
                r += fr * g;
            }

            if (p.toneLevel > 0.0f)
            {
                beepGate += (beepTarget - beepGate) * 0.02f; // ~1 мс сглаживание фронтов бипа
                float t = toneA.process();
                if (p.toneBeatHz > 0.0f)
                    t = 0.5f * (t + toneB.process());
                t = toneFilter.process(t) * p.toneLevel * beepGate;
                l += t;
                r += t;
            }
            turbGain += turbStep;

            if (driveOn)
            {
                l = dsp::fastTanh(l * drivePre) * drivePost;
                r = dsp::fastTanh(r * drivePre) * drivePost;
            }

            const float a = ampEnv.process() * velocityGain * levelScale;
            if (link != nullptr)
            {
                panL += (panTargetL - panL) * 0.002f;
                panR += (panTargetR - panR) * 0.002f;
                outL[k] += l * a * panL;
                outR[k] += r * a * panR;
            }
            else
            {
                outL[k] += l * a;
                outR[k] += r * a;
            }
        }
    }

    static constexpr float kHeadroom = 0.5f;

    const NoiseParams* params = nullptr;
    const VoiceLink* link = nullptr;
    VoiceLink linkNow;
    float linkCoef = 0.1f;
    float panL = 1.0f, panR = 1.0f, panTargetL = 1.0f, panTargetR = 1.0f;
    double sampleRate = 48000.0;
    dsp::Random rng;

    dsp::ColoredNoise noiseL, noiseR;
    std::array<dsp::SvfFilter, kMaxBands> filtL, filtR;
    std::array<dsp::Lfo, kMaxBands> bandLfo;
    dsp::Lfo turbLfo, driftLfo;
    dsp::GrainCloud grains;
    dsp::ChirpCloud chirps;
    dsp::PolyBlepOscillator toneA, toneB;
    dsp::SvfFilter toneFilter;
    dsp::Adsr ampEnv, modEnv;

    std::size_t bandCount = 1;
    float bandNorm = 1.0f;
    float macro = 0.0f;
    float lastModEnv = 0.0f;
    float turbGain = 1.0f, turbGainTarget = 1.0f, turbStep = 0.0f;
    float densityScale = 1.0f, grainFreqScale = 1.0f;
    double noteHz = 261.6;
    float chirpRateScale = 1.0f, chirpFreqScale = 1.0f;
    float drivePre = 1.0f, drivePost = 1.0f;
    bool driveOn = false;
    float levelScale = 1.0f;
    float driftValue = 0.0f;
    double beepPhase = 0.0;
    float beepGate = 0.0f, beepTarget = 1.0f, beepPitch = 0.0f;
    double secondsSinceStart = 0.0;
    int controlCountdown = 0;
    bool firstControl = true;

    int noteNumber = -1;
    bool gate = false;
    float velocityGain = 0.0f;
    std::uint64_t startOrder = 0;
    bool hasPending = false;
    float pendingVelocity = 0.0f;
};

} // namespace space::noise
