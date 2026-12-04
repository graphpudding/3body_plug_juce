#include "Presets.h"

// Заводские пресеты Space VA. Значения — в "человеческих" единицах; всё,
// что не указано, берётся по умолчанию (init-патч, см. Parameters.cpp).
//
// Индексы выбора:
//   волна: 0 Sine, 1 Triangle, 2 Saw, 3 Square
//   фильтр: 0 Ladder 24, 1 LP 12, 2 BP 12, 3 HP 12
//   форма LFO: 0 Sine, 1 Triangle, 2 Saw Up, 3 Saw Down, 4 Square, 5 S&H, 6 Random
//   назначение LFO: 0 Off, 1 Pitch, 2 Cutoff, 3 Amp, 4 Pan
//   режим голосов: 0 Poly, 1 Mono, 2 Legato

std::vector<space::plugin::FactoryPreset> createSpaceVAPresets()
{
    return {
        { "Init", {} },

        // Широкий медленный пэд: 7 голосов unison, мягкий LP 12, медленная
        // атака, фильтр еле дышит от LFO, большой реверб.
        { "Nebula Pad",
          { { "osc1_wave", 2 }, { "osc2_wave", 1 }, { "osc2_level", 0.5f }, { "osc2_octave", 1 },
            { "unison", 7 }, { "uni_detune", 22.0f }, { "uni_spread", 1.0f }, { "drift", 0.5f },
            { "flt_type", 1 }, { "flt_cutoff", 1200.0f }, { "flt_reso", 0.2f }, { "flt_env", 12.0f },
            { "fenv_a", 2.5f }, { "fenv_d", 4.0f }, { "fenv_s", 0.4f }, { "fenv_r", 4.0f },
            { "aenv_a", 1.8f }, { "aenv_d", 2.0f }, { "aenv_s", 0.9f }, { "aenv_r", 4.0f },
            { "lfo1_dest", 2 }, { "lfo1_rate", 0.15f }, { "lfo1_amount", 0.2f },
            { "cho_mix", 0.4f }, { "rev_mix", 0.45f }, { "rev_decay", 9.0f }, { "rev_size", 1.0f },
            { "dly_mix", 0.15f }, { "dly_time", 450.0f  }, { "gain", -19.2f } } },

        // "Горизонт событий": суперпила — 7 пил unison с большой расстройкой,
        // открытый фильтр, хорус. Для аккордов и лидов.
        { "Supersaw Horizon",
          { { "osc1_wave", 2 }, { "osc2_wave", 2 }, { "osc2_level", 0.4f }, { "osc2_octave", -1 },
            { "unison", 7 }, { "uni_detune", 35.0f }, { "uni_spread", 0.9f },
            { "flt_type", 1 }, { "flt_cutoff", 6000.0f }, { "flt_reso", 0.1f }, { "flt_env", 6.0f },
            { "aenv_a", 0.01f }, { "aenv_s", 1.0f }, { "aenv_r", 0.8f },
            { "cho_mix", 0.35f }, { "rev_mix", 0.3f }, { "dly_mix", 0.2f  }, { "gain", -16.6f } } },

        // Moog-подобный бас: моно, квадрат + саб, лестничный фильтр с резонансом,
        // короткая огибающая фильтра даёт "чавк". Фаза Retrigger — атака
        // одинаковая на каждой ноте.
        { "Ladder Bass",
          { { "osc1_wave", 3 }, { "osc2_wave", 2 }, { "osc2_level", 0.5f }, { "osc2_octave", -1 },
            { "osc2_fine", 4.0f }, { "sub_level", 0.6f }, { "osc_phase", 1 }, { "drift", 0.15f },
            { "flt_type", 0 }, { "flt_cutoff", 180.0f }, { "flt_reso", 0.55f }, { "flt_drive", 0.4f },
            { "flt_env", 42.0f }, { "flt_keytrack", 0.3f }, { "flt_vel", 18.0f },
            { "fenv_a", 0.001f }, { "fenv_d", 0.25f }, { "fenv_s", 0.1f }, { "fenv_r", 0.2f },
            { "aenv_a", 0.002f }, { "aenv_d", 0.3f }, { "aenv_s", 0.8f }, { "aenv_r", 0.15f },
            { "voice_mode", 2 }, { "glide", 0.04f },
            { "lfo1_dest", 0 }, { "cho_mix", 0.0f }, { "dly_mix", 0.0f }, { "rev_mix", 0.05f  }, { "gain", -2.2f } } },

        // Звёздный плак: треугольник + синус на октаву выше, быстрый спад
        // фильтра и громкости, пинг-понг дилей и длинный реверб.
        { "Star Pluck",
          { { "osc1_wave", 1 }, { "osc2_wave", 0 }, { "osc2_level", 0.4f }, { "osc2_octave", 1 },
            { "flt_type", 0 }, { "flt_cutoff", 700.0f }, { "flt_reso", 0.3f }, { "flt_env", 40.0f },
            { "fenv_a", 0.001f }, { "fenv_d", 0.35f }, { "fenv_s", 0.0f }, { "fenv_r", 0.4f },
            { "aenv_a", 0.001f }, { "aenv_d", 0.9f }, { "aenv_s", 0.0f }, { "aenv_r", 0.9f },
            { "lfo1_dest", 0 },
            { "dly_mix", 0.35f }, { "dly_sync", 7 }, { "dly_feedback", 0.5f }, { "dly_pingpong", 1 },
            { "rev_mix", 0.4f }, { "rev_decay", 7.0f  }, { "gain", -2.7f } } },

        // Лид со скольжением: моно-легато, glide 120 мс, вибрато от колеса
        // модуляции, слегка перегруженная лестница.
        { "Orbit Lead",
          { { "osc1_wave", 2 }, { "osc2_wave", 3 }, { "osc2_level", 0.5f }, { "osc2_fine", 8.0f },
            { "unison", 3 }, { "uni_detune", 10.0f }, { "uni_spread", 0.4f },
            { "flt_type", 0 }, { "flt_cutoff", 1800.0f }, { "flt_reso", 0.35f }, { "flt_drive", 0.5f },
            { "flt_env", 18.0f }, { "fenv_d", 0.5f }, { "fenv_s", 0.4f },
            { "aenv_a", 0.01f }, { "aenv_s", 0.9f }, { "aenv_r", 0.3f },
            { "voice_mode", 2 }, { "glide", 0.12f }, { "mw_vibrato", 0.6f },
            { "lfo1_dest", 0 }, { "dly_mix", 0.25f }, { "dly_sync", 7 }, { "rev_mix", 0.25f  }, { "gain", -14.2f } } },

        // Сигнал маяка: синус с вибрато от LFO S&H по высоте — "компьютерная"
        // случайная мелодия, пан гуляет, большое эхо.
        { "Beacon",
          { { "osc1_wave", 0 }, { "osc2_level", 0.0f },
            { "flt_type", 1 }, { "flt_cutoff", 20000.0f }, { "flt_env", 0.0f },
            { "aenv_a", 0.01f }, { "aenv_s", 0.7f }, { "aenv_r", 1.0f },
            { "lfo1_shape", 5 }, { "lfo1_rate", 6.0f }, { "lfo1_dest", 1 }, { "lfo1_amount", 0.55f },
            { "lfo2_shape", 0 }, { "lfo2_rate", 0.2f }, { "lfo2_dest", 4 }, { "lfo2_amount", 0.8f },
            { "dly_mix", 0.4f }, { "dly_feedback", 0.6f }, { "rev_mix", 0.4f }, { "rev_decay", 8.0f  }, { "gain", -18.8f } } },

        // Дрейфующие клавиши: два треугольника с сильным аналоговым дрейфом,
        // тремоло от LFO2, хорус — как старый плёночный синт на орбите.
        { "Drift Keys",
          { { "osc1_wave", 1 }, { "osc2_wave", 1 }, { "osc2_level", 0.7f }, { "osc2_fine", 12.0f },
            { "drift", 1.0f }, { "flt_type", 1 }, { "flt_cutoff", 2500.0f }, { "flt_env", 10.0f },
            { "aenv_a", 0.005f }, { "aenv_d", 1.5f }, { "aenv_s", 0.5f }, { "aenv_r", 0.8f },
            { "lfo1_dest", 0 }, { "lfo2_shape", 0 }, { "lfo2_rate", 4.5f }, { "lfo2_dest", 3 }, { "lfo2_amount", 0.3f },
            { "cho_mix", 0.5f }, { "rev_mix", 0.3f  }, { "gain", -11.4f } } },
    };
}
