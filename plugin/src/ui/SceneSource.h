#pragma once

// Общее для сцены обоих плагинов (3Body Pad и 3Body MIDI): снимок состояния
// и то, что SceneView спрашивает у процессора.

#include <JuceHeader.h>
#include "core/Body.h"
#include "core/Music.h"

// Снимок состояния для UI. Аудиопоток пишет его под try-lock (никогда не ждёт),
// UI копирует под обычным lock раз в кадр.
struct SceneSnapshot
{
    struct BodyState
    {
        float x = 0, y = 0, z = 0;
        float mass = 0;
        tb::Role role = tb::Role::Carrier;
        int scale = 0;               // уже разрешённый (с учётом лада по умолчанию)

        // что играет тело (подпись на сцене; Pad пока не заполняет)
        bool sounding = false;
        bool isVoid = false;
        float pitch = 0;             // MIDI, дробная
        int channel = 0;
        float fieldRadius = 0;       // радиус поля носителя; 0 — по массе (как в Pad)
        float fieldInner = 0;        // 3Body MIDI: кольца начинаются отсюда (край тела)
        tb::RingLayout rings;        // 3Body MIDI: раскладка колец поля носителя (ноты, границы)
        int noteCount = 0;           // MPE: ноты тела в нескольких полях, от ближнего носителя
        float pitches[4] {};
        std::uint32_t channelMask = 0; // 3Body MIDI: каналы, на которых сейчас звучат ноты тела (бит ch, 1…16)
        std::uint32_t sourceMask = 0;  // 3Body MIDI: откуда ноты — бит носителя, бит 31 — Space

        // 3Body MIDI: орбита тела (ручки Shape / Size)
        std::uint32_t orbitAround = 0; // центр орбиты (маска тел) — хвост меряется оборотами вокруг него
        float orbitE = -1, orbitA = -1; // текущая орбита; −1 — ручек нет / не связана
        bool orbitMoving = false;       // идёт переход к новой форме
        bool orbitLoose = false;        // между звёздами: эллипса нет, призрак не рисуем
        bool orbitRoot = false;         // центральное тело: его ручки — для орбит вокруг него
        float ocx = 0, ocy = 0, ocz = 0;   // центр орбиты (фокус)
        float onx = 0, ony = 1, onz = 0;   // ось плоскости орбиты
        float opx = 1, opy = 0, opz = 0;   // направление на перицентр
        float targetA = -1, targetE = 0;   // орбита, к которой ведут ручки
        int orbitLimit = 0;                // ручку упёрли: 1 — дальняя точка (край полей / устойчивость), 2 — ближняя
        int ringCarrier = -1;              // носитель, по кольцам которого считаются ноты орбиты
        bool hasTurns = false;          // хвост — по оборотам (turns), иначе по времени
        double turns = 0;               // накопленный поворот, рад: вокруг центра орбиты или направления скорости
    };

    std::uint32_t generation = 0;    // меняется при пересборке системы
    int count = 0;
    BodyState bodies[tb::kMaxBodies];
    double simTime = 0;
    double energyDrift = 0;          // %
    int voices = 0;
    double cpu = 0;                  // загрузка аудиоблока, 0…1
    int root = 48;                   // для подписи интервала

    // 3Body MIDI: Space — с центром в центре сцены; кольца — в режиме Sequence
    tb::SpaceMode spaceMode = tb::SpaceMode::Off;
    tb::RingLayout spaceRings;
    bool mpe = false;                // выход MPE: каналы раздаются на лету, подписи каналов не нужны
};

// Параметры поля носителя, нужные сцене для границ.
struct SceneFieldParams
{
    float bandScale = 1.0f;
    float fieldRadius = 40.0f;
    int root = 48;
};

class SceneSource
{
public:
    virtual ~SceneSource() = default;

    virtual juce::ValueTree getViewState() = 0;
    virtual void copySnapshot (SceneSnapshot& out) const = 0;
    // Система сценария с правками (без живых позиций): имена, цвета, радиусы.
    virtual const tb::BodySystem& getBaseSystem() const = 0;
    // Роль тела в самом сценарии (до правок пользователя): по ней выбирается вид и размер тела в 3D,
    // чтобы смена роли в интерфейсе их не меняла.
    virtual tb::Role scenarioRole (int i) const { return getBaseSystem()[i].role; }
    // поставить скорость времени (у каждой системы — своя «родная», задаётся в настройках вида сцены)
    virtual void setTimeSpeed (float) {}
    virtual SceneFieldParams getFieldParams() const = 0;
    // Рисовать ли у звучащих тел подпись «нота + интервал».
    virtual bool showNoteLabels() const { return false; }
    // Длина хвоста во времени симуляции; 0 — по кадрам (trailLength из вида, как в Pad).
    virtual double trailSimTime() const { return 0; }
    // Камера следит за телом (вид "follow"), клик по телу — следить за ним; хвост — "trailScale".
    virtual bool cameraControls() const { return false; }
    // 3Body MIDI 3D: номер сценария — по нему выбирается вид тел (dev-панель Scene); −1 — нет
    virtual int sceneKey() const { return -1; }
    // dev-панель Scene поправила опоры сцены (поле, орбиты) — источник пересобирает систему
    virtual void sceneBaseChanged() {}
};
