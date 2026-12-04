#include "Presets.h"

// Заводские пресеты Space Noise.
//
// Значения — в "человеческих" единицах (Гц, секунды, полутона, октавы;
// выбор — индекс варианта; переключатель — 0/1). Всё, что не указано,
// берётся по умолчанию (см. Parameters.cpp).
//
// "Intensity" (ручка macro + колесо модуляции + aftertouch) в каждом пресете
// играет роль главного "газа" — что именно он делает, написано у пресета.
//
// Выбор фильтра: 0 = Low Pass, 1 = Band Pass, 2 = High Pass.
// Волна тона: 0 = Sine, 1 = Triangle, 2 = Saw, 3 = Square.

std::vector<space::plugin::FactoryPreset> space::noise_plugin::createSpaceNoisePresets()
{
    return {
        { "Init", {} },

        // ---------------------------------------------------------------- техника
        // Ракетный двигатель. Рёв = почти коричневый шум (энергия в низах) через
        // два lowpass-фильтра (гул ~200 Гц + "пламя" ~1.7 кГц). Пламя "рвётся" —
        // быстрая турбулентность. Треск ударных волн (так звучат реальные ракеты
        // вблизи) — резкие сухие щелчки частиц с большим разбросом силы, которые
        // перегруз превращает в хлопки. Атака 1.5 с — "зажигание", огибающая
        // модуляции даёт яркую вспышку старта.
        // Intensity = газ: ярче, плотнее треск, громче, грязнее.
        { "Rocket Engine",
          { { "noise_level", 1.0f }, { "noise_color", 0.85f }, { "noise_width", 0.9f },
            { "flt_mode", 0 }, { "flt_cutoff", 600.0f }, { "flt_reso", 0.1f }, { "flt_keytrack", 0.3f },
            { "bands", 2 }, { "band_spread", 3.0f },
            { "turb", 0.55f }, { "turb_rate", 9.0f },
            { "grain_level", 0.6f }, { "grain_density", 60.0f }, { "grain_dyn", 0.9f }, { "grain_burst", 0.0f },
            { "grain_reso", 0.15f }, { "grain_lo", 300.0f }, { "grain_hi", 3000.0f }, { "grain_decay", 0.01f },
            { "grain_spread", 0.6f },
            { "drive", 0.35f },
            { "aenv_a", 1.5f }, { "aenv_d", 1.0f }, { "aenv_s", 1.0f }, { "aenv_r", 3.0f },
            { "menv_a", 0.01f }, { "menv_d", 2.0f }, { "menv_s", 0.0f }, { "menv_cutoff", 18.0f }, { "menv_density", 2.0f },
            { "macro", 0.3f }, { "mac_cutoff", 30.0f }, { "mac_density", 3.0f }, { "mac_level", 0.6f },
            { "mac_drive", 0.3f }, { "mac_turb", 0.2f },
            { "rev_mix", 0.2f }, { "rev_size", 0.9f }, { "rev_decay", 4.0f },
            { "gain", -2.6f } } },

        // Вход в атмосферу. Свист нарастает: огибающая модуляции медленно (6 с)
        // открывает резонансный полосовой фильтр на 3 октавы, а тон-"свисток"
        // за то же время уходит вверх на 2 октавы. Обшивка трещит всё чаще
        // (огибающая -> плотность частиц +4 октавы). Медленная атака — объект
        // "приближается".
        // Intensity: ярче, грязнее, громче.
        { "Re-entry",
          { { "noise_level", 1.0f }, { "noise_color", 0.6f }, { "flt_mode", 1 }, { "flt_cutoff", 400.0f },
            { "flt_reso", 0.8f }, { "bands", 2 }, { "band_spread", 1.5f }, { "band_drift", 0.3f }, { "band_rate", 0.3f },
            { "turb", 0.5f }, { "turb_rate", 6.0f },
            { "grain_level", 0.5f }, { "grain_density", 30.0f }, { "grain_burst", 0.002f }, { "grain_reso", 0.4f },
            { "grain_lo", 800.0f }, { "grain_hi", 5000.0f }, { "grain_decay", 0.03f }, { "grain_dyn", 0.8f },
            { "tone_level", 0.15f }, { "tone_wave", 0 }, { "tone_octave", 2 }, { "tone_bright", 0.2f },
            { "pitch_env", 24.0f }, { "pitch_time", 6.0f },
            { "drive", 0.25f },
            { "aenv_a", 4.0f }, { "aenv_s", 1.0f }, { "aenv_r", 4.0f },
            { "menv_a", 6.0f }, { "menv_d", 4.0f }, { "menv_s", 0.6f }, { "menv_r", 3.0f },
            { "menv_cutoff", 36.0f }, { "menv_density", 4.0f },
            { "mac_cutoff", 12.0f }, { "mac_drive", 0.4f }, { "mac_level", 0.4f },
            { "rev_mix", 0.3f }, { "rev_decay", 5.0f },
            { "gain", -1.9f } } },

        // Гул корабля / реактора. Пила на октаву ниже ноты через тёмный lowpass,
        // второй осциллятор выше на 1.3 Гц — медленные "трансформаторные"
        // биения. Сверху вентиляция: три плавающие полосы розового шума.
        // Небольшая металлическая комната (реверб с сильным damping).
        // Intensity = раскрутка реактора: высота +7 полутонов, ярче, громче.
        { "Ship Hum / Reactor",
          { { "tone_level", 0.6f }, { "tone_wave", 2 }, { "tone_octave", -1 }, { "tone_beat", 1.3f },
            { "tone_bright", 0.25f }, { "tone_drift", 0.05f },
            { "noise_level", 0.25f }, { "noise_color", 0.4f }, { "flt_mode", 1 }, { "flt_cutoff", 1500.0f },
            { "flt_reso", 0.2f }, { "flt_keytrack", 0.0f }, { "bands", 3 }, { "band_spread", 1.2f },
            { "band_drift", 0.15f }, { "band_rate", 0.05f }, { "turb", 0.15f }, { "turb_rate", 0.7f },
            { "aenv_a", 1.5f }, { "aenv_s", 1.0f }, { "aenv_r", 2.5f },
            { "mac_pitch", 7.0f }, { "mac_cutoff", 12.0f }, { "mac_level", 0.3f },
            { "rev_mix", 0.25f }, { "rev_size", 0.5f }, { "rev_decay", 2.5f }, { "rev_damp", 0.6f },
            { "gain", -4.1f } } },

        // Шлюз / маневровые двигатели. Короткий пшик почти белого шума через highpass:
        // атака 5 мс, спад 0.7 с. Огибающая модуляции делает начало ярче,
        // хвост темнее. Высота ноты двигает "высоту" пшика (key track 100%).
        // Играется как перкуссия.
        // Intensity: темнее и тяжелее (большие двигатели).
        { "Airlock / Thrusters",
          { { "noise_level", 1.0f }, { "noise_color", 0.15f }, { "flt_mode", 2 }, { "flt_cutoff", 1200.0f },
            { "flt_reso", 0.15f }, { "flt_keytrack", 1.0f },
            { "turb", 0.3f }, { "turb_rate", 25.0f },
            { "aenv_a", 0.005f }, { "aenv_d", 0.7f }, { "aenv_s", 0.0f }, { "aenv_r", 0.5f }, { "amp_vel", 0.8f },
            { "menv_a", 0.0f }, { "menv_d", 0.3f }, { "menv_s", 0.0f }, { "menv_cutoff", 12.0f },
            { "mac_cutoff", -24.0f },
            { "rev_mix", 0.2f }, { "rev_size", 0.4f }, { "rev_decay", 1.5f },
            { "gain", 10.0f } } },

        // ---------------------------------------------------------------- радио
        // Шум радиотелескопа. Шипение через банк из 4 узких полос, которые
        // медленно "плавают" на октаву — так выглядит спектр эфира. Медленные
        // замирания (турбулентность 0.4 Гц), редкие щелчки статики, две
        // дрейфующие несущие с биениями и редкие вистлеры (падающий свист).
        // Intensity = "ручка настройки": полосы и несущие уходят вверх, вистлеров больше.
        { "Cosmic Radio",
          { { "noise_level", 0.8f }, { "noise_color", 0.3f }, { "noise_width", 0.6f }, { "flt_mode", 1 },
            { "flt_cutoff", 1500.0f }, { "flt_reso", 0.85f }, { "flt_keytrack", 0.2f }, { "bands", 4 },
            { "band_spread", 1.3f }, { "band_drift", 1.0f }, { "band_rate", 0.07f },
            { "turb", 0.25f }, { "turb_rate", 0.4f },
            { "grain_level", 0.5f }, { "grain_density", 6.0f }, { "grain_dyn", 0.9f }, { "grain_reso", 0.3f },
            { "grain_lo", 1000.0f }, { "grain_hi", 6000.0f }, { "grain_decay", 0.01f },
            { "tone_level", 0.08f }, { "tone_wave", 0 }, { "tone_octave", 2 }, { "tone_beat", 3.5f },
            { "tone_bright", 0.0f }, { "tone_drift", 0.4f },
            { "chirp_level", 0.25f }, { "chirp_rate", 0.12f }, { "chirp_noise", 0 }, { "chirp_start", 7000.0f },
            { "chirp_end", 900.0f }, { "chirp_dur", 1.6f }, { "chirp_spread", 0.3f }, { "chirp_keytrack", 0.0f },
            { "aenv_a", 0.8f }, { "aenv_s", 1.0f }, { "aenv_r", 2.0f },
            { "mac_cutoff", 24.0f }, { "mac_pitch", 12.0f }, { "mac_chirp", 2.0f },
            { "rev_mix", 0.15f }, { "dly_mix", 0.1f }, { "dly_time", 0.42f },
            { "gain", 7.8f } } },

        // Пульсар. Строго периодические импульсы (11 Гц — как пульсар Vela)
        // через резонаторы — каждое "тик" чуть звенит. Под ним шипение эфира
        // с мерцанием (так межзвёздная среда "мерцает" сигнал — scintillation).
        // Выше нота — быстрее вращение (плотность следует за нотой).
        // Intensity: ещё быстрее (до +3 октав — миллисекундные пульсары жужжат).
        { "Pulsar",
          { { "grain_level", 1.0f }, { "grain_density", 11.0f }, { "grain_periodic", 1 }, { "grain_burst", 0.006f },
            { "grain_reso", 0.5f }, { "grain_lo", 300.0f }, { "grain_hi", 1200.0f }, { "grain_decay", 0.04f },
            { "grain_dyn", 0.25f }, { "grain_spread", 0.1f }, { "grain_dens_track", 1.0f },
            { "noise_level", 0.3f }, { "noise_color", 0.4f }, { "flt_mode", 1 }, { "flt_cutoff", 2000.0f },
            { "flt_reso", 0.3f }, { "bands", 2 }, { "band_drift", 0.4f }, { "turb", 0.2f }, { "turb_rate", 0.3f },
            { "aenv_a", 0.5f }, { "aenv_s", 1.0f }, { "aenv_r", 1.5f },
            { "mac_density", 3.0f },
            { "rev_mix", 0.12f },
            { "gain", 6.2f } } },

        // Магнитосферный "хор" (dawn chorus) — реальный VLF-радиофеномен:
        // электроны в радиационных поясах Земли излучают восходящие чирпы,
        // в динамике это звучит как утренний птичий хор. Чирпы вверх
        // 1.8 -> 4.2 кГц, ~5 в секунду, с разбросом, под ними шипение и
        // треск далёких молний (sferics).
        // Intensity: хор гуще (частота событий до x4).
        { "Dawn Chorus",
          { { "chirp_level", 0.35f }, { "chirp_rate", 5.0f }, { "chirp_noise", 0 }, { "chirp_start", 1800.0f },
            { "chirp_end", 4200.0f }, { "chirp_dur", 0.35f }, { "chirp_spread", 0.45f }, { "chirp_pan", 0.2f },
            { "chirp_keytrack", 0.3f },
            { "noise_level", 0.25f }, { "noise_color", 0.5f }, { "flt_mode", 1 }, { "flt_cutoff", 2500.0f },
            { "flt_reso", 0.2f }, { "bands", 2 }, { "band_drift", 0.5f },
            { "grain_level", 0.3f }, { "grain_density", 12.0f }, { "grain_reso", 0.0f }, { "grain_dyn", 0.9f },
            { "aenv_a", 1.0f }, { "aenv_s", 1.0f }, { "aenv_r", 2.0f },
            { "mac_chirp", 2.0f },
            { "rev_mix", 0.3f }, { "dly_mix", 0.15f },
            { "gain", -1.5f } } },

        // Телеметрия зонда. Бипы квадратного тона (~1 кГц) 2.5 раза в секунду,
        // каждый бип — случайная высота в пределах ±7 полутонов ("данные").
        // Сквозь статику: шипение с замираниями, треск, короткие чирпы
        // передачи, лёгкий перегруз "радиотракта" и эхо.
        // Без Beep Random Pitch получится ровное "бип-бип" как у Спутника.
        // Intensity: тон выше, шум ярче, чирпов больше.
        { "Telemetry",
          { { "tone_level", 0.35f }, { "tone_wave", 3 }, { "tone_octave", 3 }, { "tone_bright", 0.15f },
            { "beep_rate", 2.5f }, { "beep_duty", 0.45f }, { "beep_random", 7.0f },
            { "noise_level", 0.25f }, { "noise_color", 0.1f }, { "flt_mode", 1 }, { "flt_cutoff", 2500.0f },
            { "flt_reso", 0.3f }, { "turb", 0.4f }, { "turb_rate", 3.0f },
            { "grain_level", 0.3f }, { "grain_density", 25.0f }, { "grain_reso", 0.0f },
            { "chirp_level", 0.15f }, { "chirp_rate", 3.0f }, { "chirp_start", 1200.0f }, { "chirp_end", 2400.0f },
            { "chirp_dur", 0.06f },
            { "drive", 0.2f },
            { "aenv_a", 0.05f }, { "aenv_s", 1.0f }, { "aenv_r", 0.5f },
            { "mac_pitch", 12.0f }, { "mac_cutoff", 12.0f }, { "mac_chirp", 2.0f },
            { "rev_mix", 0.1f }, { "dly_mix", 0.12f }, { "dly_time", 0.33f },
            { "gain", -3.4f } } },

        // ---------------------------------------------------------------- природа
        // Пересыпающийся песок (PhISEM). 2500 частиц в секунду: крошечные
        // шорохи по 0.6 мс через резонаторы 2.5–9 кГц, сила — большой разброс.
        // Плотность "струится" волнами (flow), как неровная струя. Под ним
        // мягкое шипение.
        // Intensity = сила потока: вдвое–вчетверо плотнее и громче.
        { "Falling Sand",
          { { "grain_level", 0.7f }, { "grain_density", 2500.0f }, { "grain_dyn", 0.7f }, { "grain_burst", 0.0006f },
            { "grain_reso", 0.6f }, { "grain_lo", 2500.0f }, { "grain_hi", 9000.0f }, { "grain_decay", 0.012f },
            { "grain_spread", 0.8f }, { "grain_flow", 0.6f }, { "grain_flow_rate", 0.4f }, { "grain_keytrack", 0.4f },
            { "noise_level", 0.12f }, { "noise_color", 0.2f }, { "flt_mode", 2 }, { "flt_cutoff", 4000.0f },
            { "turb", 0.5f }, { "turb_rate", 0.4f },
            { "aenv_a", 0.3f }, { "aenv_s", 1.0f }, { "aenv_r", 1.2f },
            { "mac_density", 2.0f }, { "mac_level", 0.5f },
            { "rev_mix", 0.15f }, { "rev_size", 0.3f },
            { "gain", -2.7f } } },

        // Чёрная дыра. Тёмная пила на октаву ниже ноты медленно сползает ещё
        // на октаву вниз (постоянная времени 12 с) — "красное смещение".
        // Коричневый гул под ней постепенно закрывается фильтром — звук
        // "засасывает". Редкие глухие удары падающего вещества. Огромный реверб.
        // Intensity: ещё ниже и темнее.
        { "Black Hole",
          { { "tone_level", 0.7f }, { "tone_wave", 2 }, { "tone_octave", -1 }, { "tone_bright", 0.3f },
            { "tone_beat", 0.4f }, { "tone_drift", 0.1f }, { "pitch_env", -12.0f }, { "pitch_time", 12.0f },
            { "noise_level", 0.5f }, { "noise_color", 0.95f }, { "flt_mode", 0 }, { "flt_cutoff", 400.0f },
            { "flt_reso", 0.4f }, { "turb", 0.3f }, { "turb_rate", 0.15f },
            { "menv_a", 0.01f }, { "menv_d", 15.0f }, { "menv_s", 0.0f }, { "menv_cutoff", 24.0f },
            { "grain_level", 0.2f }, { "grain_density", 3.0f }, { "grain_decay", 1.5f }, { "grain_lo", 60.0f },
            { "grain_hi", 300.0f }, { "grain_reso", 1.0f },
            { "aenv_a", 3.0f }, { "aenv_s", 1.0f }, { "aenv_r", 8.0f },
            { "mac_pitch", -7.0f }, { "mac_cutoff", -24.0f },
            { "rev_mix", 0.4f }, { "rev_decay", 12.0f }, { "rev_size", 1.0f },
            { "gain", -11.3f } } },

        // Солнечный ветер. Розовый шум через 3 резонансные полосы, которые
        // широко и медленно бродят (1.3 октавы), полностью независимые L/R —
        // широкое стерео. Порывы — медленная турбулентность.
        // Intensity: выше и порывистее.
        { "Solar Wind",
          { { "noise_level", 1.0f }, { "noise_color", 0.45f }, { "noise_width", 1.0f }, { "flt_mode", 1 },
            { "flt_cutoff", 900.0f }, { "flt_reso", 0.85f }, { "bands", 3 }, { "band_spread", 1.0f },
            { "band_drift", 1.3f }, { "band_rate", 0.08f }, { "turb", 0.55f }, { "turb_rate", 0.35f },
            { "aenv_a", 2.0f }, { "aenv_s", 1.0f }, { "aenv_r", 4.0f },
            { "mac_cutoff", 24.0f }, { "mac_turb", 0.3f },
            { "rev_mix", 0.35f }, { "rev_decay", 6.0f },
            { "gain", 5.3f } } },

        // Лёд Европы (спутник Юпитера с ледяной корой). Редкие резкие трески
        // (~1.5 в секунду) возбуждают резонаторы с длинным звоном (1.2 с) —
        // металлический "пинг" натянутой льдины. Под ним стон льда: очень
        // низкий коричневый шум с медленной турбулентностью. Длинный реверб.
        // Intensity: лёд трещит чаще (до x8).
        { "Europa Ice",
          { { "grain_level", 0.6f }, { "grain_density", 1.5f }, { "grain_dyn", 0.8f }, { "grain_reso", 1.0f },
            { "grain_lo", 600.0f }, { "grain_hi", 5000.0f }, { "grain_decay", 1.2f }, { "grain_spread", 0.9f },
            { "noise_level", 0.35f }, { "noise_color", 1.0f }, { "flt_mode", 0 }, { "flt_cutoff", 120.0f },
            { "flt_reso", 0.5f }, { "turb", 0.6f }, { "turb_rate", 0.2f },
            { "aenv_a", 1.0f }, { "aenv_s", 1.0f }, { "aenv_r", 6.0f },
            { "mac_density", 3.0f },
            { "rev_mix", 0.45f }, { "rev_decay", 9.0f }, { "rev_size", 1.0f }, { "rev_damp", 0.2f },
            { "gain", -1.1f } } },

        // ---------------------------------------------------------------- текстуры
        // Звёздное поле. Редкие "искорки": щелчки через резонаторы с долгим
        // звоном, частоты — только гармоники играемой ноты (Particle Harmonic),
        // поэтому мерцание звучит в тональности. Огромный реверб и пинг-понг.
        // Intensity: звёзд больше.
        { "Starfield",
          { { "grain_level", 0.35f }, { "grain_density", 4.0f }, { "grain_dyn", 0.6f }, { "grain_reso", 1.0f },
            { "grain_harmonic", 1 }, { "grain_lo", 1500.0f }, { "grain_hi", 9000.0f }, { "grain_decay", 2.5f },
            { "grain_spread", 1.0f }, { "grain_keytrack", 1.0f },
            { "noise_level", 0.05f }, { "noise_color", 0.3f }, { "flt_mode", 2 }, { "flt_cutoff", 6000.0f },
            { "aenv_a", 1.0f }, { "aenv_s", 1.0f }, { "aenv_r", 8.0f },
            { "mac_density", 3.0f },
            { "rev_mix", 0.55f }, { "rev_decay", 14.0f }, { "rev_size", 1.0f }, { "rev_damp", 0.3f },
            { "rev_predelay", 60.0f },
            { "dly_mix", 0.25f }, { "dly_time", 0.45f }, { "dly_feedback", 0.5f },
            { "gain", -7.0f } } },

        // Глубокий космос — подложка. 4 резонансные полосы шума настроены от
        // ноты (key track 100% — дрон играется по высоте), очень медленно
        // дрейфуют. Под ними тихий синус на октаву ниже с еле заметными
        // биениями. Атака 4 с, релиз 8 с, хвост реверба 15 с.
        // Intensity: ярче.
        { "Deep Space Drone",
          { { "noise_level", 1.0f }, { "noise_color", 0.6f }, { "noise_width", 1.0f }, { "flt_mode", 1 },
            { "flt_cutoff", 300.0f }, { "flt_reso", 0.93f }, { "flt_keytrack", 1.0f }, { "bands", 4 },
            { "band_spread", 1.0f }, { "band_drift", 0.4f }, { "band_rate", 0.03f },
            { "turb", 0.2f }, { "turb_rate", 0.1f },
            { "tone_level", 0.25f }, { "tone_wave", 0 }, { "tone_octave", -1 }, { "tone_beat", 0.2f },
            { "tone_bright", 0.0f }, { "tone_drift", 0.03f },
            { "aenv_a", 4.0f }, { "aenv_s", 1.0f }, { "aenv_r", 8.0f },
            { "mac_cutoff", 12.0f },
            { "rev_mix", 0.45f }, { "rev_decay", 15.0f }, { "rev_size", 1.0f },
            { "gain", -7.7f } } },

        // Метеорный поток. События-"вжухи": шум через полосовой фильтр,
        // частота которого падает 7 кГц -> 300 Гц (эффект Доплера),
        // и каждый метеор пролетает через стереопанораму. Осколки искрят
        // мелкими частицами.
        // Intensity: метеоров больше (до x5.6).
        { "Meteor Shower",
          { { "chirp_level", 0.9f }, { "chirp_rate", 1.5f }, { "chirp_noise", 1 }, { "chirp_start", 7000.0f },
            { "chirp_end", 300.0f }, { "chirp_dur", 1.1f }, { "chirp_spread", 0.5f }, { "chirp_pan", 0.9f },
            { "chirp_reso", 0.5f }, { "chirp_keytrack", 0.3f },
            { "grain_level", 0.25f }, { "grain_density", 15.0f }, { "grain_burst", 0.001f }, { "grain_reso", 0.5f },
            { "grain_lo", 2000.0f }, { "grain_hi", 7000.0f }, { "grain_decay", 0.05f },
            { "noise_level", 0.08f }, { "noise_color", 0.6f }, { "flt_cutoff", 2000.0f },
            { "aenv_a", 0.5f }, { "aenv_s", 1.0f }, { "aenv_r", 3.0f },
            { "mac_chirp", 2.5f },
            { "rev_mix", 0.3f }, { "rev_decay", 4.0f },
            { "gain", -3.3f } } },

        // Счётчик Гейгера. Одинаковые по силе сухие щелчки в случайные моменты
        // (Пуассон — радиоактивный распад и правда так устроен), лёгкий звон
        // "динамика" ~3 кГц и перегруз. Выше нота — больше радиации.
        // Intensity: радиация растёт до x32.
        { "Geiger Counter",
          { { "grain_level", 0.9f }, { "grain_density", 6.0f }, { "grain_dyn", 0.0f }, { "grain_burst", 0.0f },
            { "grain_reso", 0.35f }, { "grain_lo", 2500.0f }, { "grain_hi", 3500.0f }, { "grain_decay", 0.004f },
            { "grain_spread", 0.0f }, { "grain_dens_track", 1.0f }, { "grain_keytrack", 0.0f },
            { "noise_level", 0.0f }, { "drive", 0.3f },
            { "aenv_a", 0.01f }, { "aenv_s", 1.0f }, { "aenv_r", 0.2f },
            { "mac_density", 5.0f },
            { "rev_mix", 0.05f }, { "rev_size", 0.2f }, { "rev_decay", 0.6f },
            { "gain", 9.6f } } },

        // Удары обломков по обшивке. Редкие (около одного в секунду) удары с
        // большим разбросом силы — в основном мелкие, изредка тяжёлые. Каждый
        // удар — шумовой импульс 4 мс в резонаторы 90–900 Гц со звоном 1.4 с:
        // низкие моды гудят как корпус, высокие звенят как металл. Удары
        // перегружают "микрофон". Внутри — гул корабля и тесный металлический реверб.
        // Intensity = буря: ударов до x8 больше, грязнее.
        { "Hull Impacts",
          { { "grain_level", 1.0f }, { "grain_density", 1.2f }, { "grain_dyn", 0.9f }, { "grain_burst", 0.004f },
            { "grain_reso", 0.85f }, { "grain_lo", 90.0f }, { "grain_hi", 900.0f }, { "grain_decay", 1.4f },
            { "grain_spread", 0.7f }, { "grain_keytrack", 0.3f },
            { "noise_level", 0.2f }, { "noise_color", 1.0f }, { "flt_mode", 0 }, { "flt_cutoff", 200.0f },
            { "turb", 0.3f }, { "turb_rate", 0.5f },
            { "drive", 0.35f },
            { "aenv_a", 0.05f }, { "aenv_s", 1.0f }, { "aenv_r", 3.0f },
            { "mac_density", 3.0f }, { "mac_drive", 0.3f },
            { "rev_mix", 0.25f }, { "rev_size", 0.4f }, { "rev_decay", 2.5f }, { "rev_damp", 0.5f },
            { "gain", 3.0f } } },
    };
}
