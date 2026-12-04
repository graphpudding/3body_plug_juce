#pragma once

#include "../DelayLine.h"
#include "../Math.h"
#include "DryWet.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace space::dsp
{

// Алгоритмический реверб на сети задержек с обратной связью (FDN, feedback
// delay network — идея Jot/Stautner/Puckette, на ней построено большинство
// современных "больших" ревербов).
//
// Как это работает:
//  1. Predelay — пауза перед началом хвоста (ощущение размера помещения).
//  2. Диффузоры — цепочка all-pass фильтров: "размазывают" атаку звука
//     в плотное облако отражений, не меняя тембр.
//  3. Сеть: 8 линий задержки разной (взаимно "некратной") длины. Выход каждой
//     линии смешивается со всеми остальными матрицей Хаусхолдера и подаётся
//     обратно на входы. Энергия гуляет по сети, отражения множатся
//     экспоненциально — получается плотный гладкий хвост.
//  4. Затухание: каждая линия умножается на коэффициент, рассчитанный так,
//     чтобы за decay секунд хвост упал на 60 дБ (RT60). Lowpass в петле делает
//     верха затухающими быстрее, как в реальном воздухе.
//  5. Модуляция: длины линий слегка медленно "плавают" — это убирает
//     металлический звон резонансов и даёт "дышащий" хвост.
class FdnReverb
{
public:
    static constexpr std::size_t kLines = 8;

    void prepare(double sr)
    {
        sampleRate = sr;
        const auto ms = [sr](double t) { return static_cast<std::size_t>(t * 0.001 * sr); };

        preL.prepare(ms(kMaxPredelayMs) + 2);
        preR.prepare(ms(kMaxPredelayMs) + 2);

        for (std::size_t i = 0; i < kDiffusers; ++i)
        {
            diffL[i].line.prepare(ms(kDiffuserMs[i] * 1.1) + 2);
            diffR[i].line.prepare(ms(kDiffuserMs[i] * 1.1) + 2);
            diffL[i].length = std::max<std::size_t>(1, ms(kDiffuserMs[i]));
            diffR[i].length = std::max<std::size_t>(1, ms(kDiffuserMs[i] * 1.07)); // L/R слегка разные
        }

        for (std::size_t i = 0; i < kLines; ++i)
        {
            lines[i].prepare(ms(kLineMs[i] * kMaxSize + kModDepthMs * 2.0) + 4);
            Random r(static_cast<std::uint32_t>(i * 7919u + 13u));
            modPhase[i] = r.next01();
            modInc[i] = (0.07 + 0.5 * r.next01()) / sr; // 0.07..0.57 Гц
            damp[i] = 0.0f;
        }

        currentSize = targetSize;
        sizeSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (0.2 * sr)));
        updateGains();
    }

    static constexpr double kMaxPredelayMs = 250.0;
    static constexpr double kMaxSize = 2.0;

    // 0..1 -> масштаб длин линий 0.4 .. 2.0
    void setSize(float s) noexcept { targetSize = 0.4f + 1.6f * std::clamp(s, 0.0f, 1.0f); }
    void setDecaySeconds(float s) noexcept { decay = std::max(0.1f, s); updateGains(); }
    // 0..1 -> lowpass в петле от 18 кГц до ~1.2 кГц
    void setDamping(float d) noexcept
    {
        const double hz = 18000.0 * std::pow(1200.0 / 18000.0, static_cast<double>(std::clamp(d, 0.0f, 1.0f)));
        dampCoef = static_cast<float>(1.0 - std::exp(-2.0 * kPi * hz / sampleRate));
    }
    void setPredelayMs(float ms) noexcept
    {
        predelay = static_cast<std::size_t>(std::clamp<double>(ms, 0.0, kMaxPredelayMs) * 0.001 * sampleRate);
    }
    void setMix(float m) noexcept { gains = DryWet::fromMix(m); active = m > 0.0f; }

    void reset() noexcept
    {
        preL.clear();
        preR.clear();
        for (auto& d : diffL) d.line.clear();
        for (auto& d : diffR) d.line.clear();
        for (auto& l : lines) l.clear();
        damp.fill(0.0f);
    }

    void process(float* l, float* r, int n) noexcept
    {
        if (!active)
            return;

        for (int s = 0; s < n; ++s)
        {
            // Размер меняем плавно: скачок длины линий дал бы щелчок.
            if (std::abs(targetSize - currentSize) > 1.0e-4f)
            {
                currentSize += (targetSize - currentSize) * sizeSmooth;
                if ((s & 63) == 0)
                    updateGains();
            }

            preL.push(l[s]);
            preR.push(r[s]);
            float inL = preL.read(predelay);
            float inR = preR.read(predelay);
            for (std::size_t i = 0; i < kDiffusers; ++i)
            {
                inL = diffL[i].process(inL);
                inR = diffR[i].process(inR);
            }

            // Читаем выходы линий (с модуляцией длины).
            std::array<float, kLines> o {};
            float sum = 0.0f;
            for (std::size_t i = 0; i < kLines; ++i)
            {
                modPhase[i] += modInc[i];
                if (modPhase[i] >= 1.0)
                    modPhase[i] -= 1.0;
                const double mod = kModDepthMs * 0.001 * sampleRate * (1.0 + std::sin(2.0 * kPi * modPhase[i]));
                const auto len = static_cast<float>(kLineMs[i] * currentSize * 0.001 * sampleRate + mod);

                float y = lines[i].readLinear(len);
                damp[i] += (y - damp[i]) * dampCoef;
                y = damp[i] * lineGain[i];
                o[i] = y;
                sum += y;
            }

            // Матрица Хаусхолдера: f_i = o_i - (2/N) * sum(o). Ортогональная —
            // перемешивает энергию между линиями, не добавляя и не теряя её.
            const float householder = sum * (2.0f / static_cast<float>(kLines));
            for (std::size_t i = 0; i < kLines; ++i)
            {
                const float in = (i & 1) ? inR : inL;
                lines[i].push(o[i] - householder + in);
            }

            // Выход: разные комбинации линий для L и R -> декоррелированное стерео.
            float wetL = 0.0f, wetR = 0.0f;
            for (std::size_t i = 0; i < kLines; ++i)
            {
                wetL += o[i] * kOutL[i];
                wetR += o[i] * kOutR[i];
            }
            wetL *= kOutputGain;
            wetR *= kOutputGain;

            l[s] = l[s] * gains.dry + wetL * gains.wet;
            r[s] = r[s] * gains.dry + wetR * gains.wet;
        }
    }

private:
    struct Allpass
    {
        DelayLine line;
        std::size_t length = 1;
        float process(float x) noexcept
        {
            constexpr float g = 0.62f;
            const float delayed = line.read(length - 1);
            const float w = x - g * delayed;
            line.push(w);
            return delayed + g * w;
        }
    };

    void updateGains() noexcept
    {
        // g = 10^(-3 * T_line / RT60): за RT60 секунд сигнал проходит линию
        // RT60/T_line раз и в сумме падает на 60 дБ.
        for (std::size_t i = 0; i < kLines; ++i)
        {
            const double t = kLineMs[i] * currentSize * 0.001;
            lineGain[i] = static_cast<float>(std::pow(10.0, -3.0 * t / decay));
        }
    }

    static constexpr std::size_t kDiffusers = 4;
    static constexpr std::array<double, kDiffusers> kDiffuserMs { 4.77, 3.59, 12.73, 9.31 };
    static constexpr std::array<double, kLines> kLineMs { 31.71, 37.11, 41.17, 47.29, 53.91, 59.33, 67.13, 73.79 };
    static constexpr std::array<float, kLines> kOutL { 1, -1, 1, -1, 1, 1, -1, -1 };
    static constexpr std::array<float, kLines> kOutR { 1, 1, -1, -1, 1, -1, 1, -1 };
    static constexpr double kModDepthMs = 0.35;
    static constexpr float kOutputGain = 0.5f;

    double sampleRate = 48000.0;
    DelayLine preL, preR;
    std::array<Allpass, kDiffusers> diffL, diffR;
    std::array<DelayLine, kLines> lines;
    std::array<double, kLines> modPhase {}, modInc {};
    std::array<float, kLines> damp {}, lineGain {};
    std::size_t predelay = 0;
    float targetSize = 1.0f, currentSize = 1.0f, sizeSmooth = 0.001f;
    float decay = 4.0f, dampCoef = 0.5f;
    DryWet gains;
    bool active = false;
};

} // namespace space::dsp
