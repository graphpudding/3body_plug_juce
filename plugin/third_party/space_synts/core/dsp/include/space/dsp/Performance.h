#pragma once

#include <cstdint>

namespace space::dsp
{

// "Исполнительские" контроллеры: приходят из MIDI посреди блока, общие для всех голосов.
struct Performance
{
    float pitchBend = 0.0f;  // -1..1
    float modWheel = 0.0f;   // 0..1
    float aftertouch = 0.0f; // 0..1
    std::uint64_t sampleClock = 0; // для free-running LFO
};

} // namespace space::dsp
