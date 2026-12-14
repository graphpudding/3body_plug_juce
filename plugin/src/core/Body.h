#pragma once

// Ядро симуляции не зависит от JUCE: только числа, фиксированные массивы,
// никаких аллокаций — всё это безопасно вызывать из аудиопотока.

#include <array>
#include <cmath>
#include <cstdint>

namespace tb {

struct Vec3
{
    double x = 0, y = 0, z = 0;

    Vec3 operator+ (const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator- (const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator* (double s) const      { return { x * s, y * s, z * s }; }
    Vec3& operator+= (const Vec3& o)     { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-= (const Vec3& o)     { x -= o.x; y -= o.y; z -= o.z; return *this; }
    double length() const                { return std::sqrt (x * x + y * y + z * z); }
};

enum class Role : std::uint8_t { Carrier = 0, Extractor = 1, Mute = 2 };

constexpr int kMaxBodies = 16;
constexpr int kDefaultScale = -1; // носитель играет «лад по умолчанию» (параметр)
constexpr int kCustomScale = 100; // 3Body MIDI: свой лад поля — ноты из FieldNotes::customMask

// 3Body MIDI: ноты поля носителя (и Space).
struct FieldNotes
{
    int root = -1;                  // тоника поля; −1 — общий Root
    int octaves = 1;                // сколько октав от носителя до края (1…4)
    int shift = 0;                  // сдвиг поля по октавам (−2…+2)
    bool inverted = false;          // у носителя — высокие ноты
    std::uint16_t customMask = 0x0A95; // свой лад: бит n — нота n от тоники (по умолчанию — Major)
    float curve[4] { 1.0f / 3, 1.0f / 3, 2.0f / 3, 2.0f / 3 }; // кривая Безье колец: (x1,y1),(x2,y2); прямая — равные кольца
    std::uint16_t chordMask = 0x0001; // Space в режиме Fill: бит n — нота n от тоники звучит (одна нота — только тоника)
};

// 3Body MIDI: Space — общее поле с центром в центре сцены (0, 0, 0).
//   Off      — вне полей носителей тишина;
//   Fill     — весь космос — одна нота или аккорд (FieldNotes::chordMask от тоники);
//   Sequence — кольца от центра сцены, как у поля носителя.
enum class SpaceMode : std::uint8_t { Off = 0, Fill = 1, Sequence = 2 };

struct Body
{
    char   name[16] {};
    double mass = 1;
    float  radius = 0.5f;         // визуальный радиус
    float  color[3] { 1, 1, 1 };
    Role   role = Role::Carrier;
    int    scale = kDefaultScale; // индекс лада или kDefaultScale
    int    voidNote = -1;         // 3Body MIDI: нота космоса тела, −1 — общая
    double octaveField = 0;       // 3Body MIDI: авто-радиус поля носителя = одна октава (0 — не задан)
    double fieldScale = 1;        // 3Body MIDI: ручной множитель размера поля (Field в карточке)
    bool   pinned = false;        // закреплено: тянет остальных, само не движется (звёзды «Between stars»)
    bool   spinning = false;      // звезда крутящейся фигуры (Between stars): движется сама, ручек орбиты нет
    std::int8_t transposeBy[kMaxBodies] {}; // …и добавка в поле конкретного носителя (синт «per carrier»)
    int    transpose = 0;         // 3Body MIDI, извлекатель: сдвиг всех его нот, полутоны (октавы и транспонирование)
    bool   splitChannels = false; // 3Body MIDI, извлекатель: свой MIDI-канал на каждое поле (и на Space), иначе один канал
    bool   star = false;          // 3Body MIDI 3D: звезда — светится сама и освещает сцену (иначе планета или корабль)
    FieldNotes notes;             // 3Body MIDI: ноты поля (если тело — носитель)

    // 3Body MIDI, ручки орбиты (Shape / Size): вокруг каких тел (маска) тело летает — центр
    // его орбиты задаёт сценарий. 0 — ручек нет (фигуры, маятник, классика, тяжёлые тела).
    std::uint32_t orbitAround = 0;
    double orbitPeriMin = 0;      // ближе к центру не подводить (0 — 4 × смягчение)
    bool   orbitAuto = false;     // центр выбран автоматически (сценарий его не задал)
    bool   orbitRoot = false;     // центральное (самое тяжёлое) тело: своей орбиты нет, его ручки — для орбит вокруг него
    bool   orbitLoose = false;    // центр — не одна точка (между звёздами): удаление держит энергия, предел — по 2a
    double orbitApoMax = 0;       // дальше не уводить: предел устойчивости (и в любом случае — не за край полей центра)

    Vec3 position, velocity, acceleration;
};

struct BodySystem
{
    std::array<Body, kMaxBodies> bodies {};
    int count = 0;

    // Физика по сценарию (по умолчанию — как всегда: смягчение 0.6, Верле с фиксированным шагом).
    double softening = 0.6;     // ε в r² + ε²
    double timeScale = 1;       // множитель времени симуляции (период фигуры — в секунды на ×1)
    bool precise = false;       // RK4 с подшагами по ближайшему сближению (фигуры 3 тел)
    double loopPeriod = 0;      // > 0 — каждый период вернуть начальное состояние (неустойчивые фигуры)
    bool presetFields = false;  // 3Body MIDI: поля носителей заданы сценарием (octaveField), не подгонять
    double trailTime = 0;       // 3Body MIDI: длина хвоста во времени симуляции (0 — по кадрам, как в Pad)

    // 3Body MIDI: Space — с центром в центре сцены. Over — звучит и поверх полей носителей,
    // иначе только там, где полей нет. Настройки — как у поля носителя (octaveField — радиус колец).
    SpaceMode spaceMode = SpaceMode::Off;
    bool spaceOver = false;
    Body space;

    Body&       operator[] (int i)       { return bodies[(size_t) i]; }
    const Body& operator[] (int i) const { return bodies[(size_t) i]; }
};

} // namespace tb
