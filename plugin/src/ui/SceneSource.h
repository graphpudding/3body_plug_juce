#pragma once

// Общее для сцены обоих плагинов (3Body Pad и 3Body MIDI): снимок состояния
// и то, что SceneView спрашивает у процессора.

#include <JuceHeader.h>
#include "core/Body.h"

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
        int noteCount = 0;           // MPE: ноты тела в нескольких полях, от ближнего носителя
        float pitches[4] {};
    };

    std::uint32_t generation = 0;    // меняется при пересборке системы
    int count = 0;
    BodyState bodies[tb::kMaxBodies];
    double simTime = 0;
    double energyDrift = 0;          // %
    int voices = 0;
    double cpu = 0;                  // загрузка аудиоблока, 0…1
    int root = 48;                   // для подписи интервала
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
    virtual SceneFieldParams getFieldParams() const = 0;
    // Рисовать ли у звучащих тел подпись «нота + интервал».
    virtual bool showNoteLabels() const { return false; }
};
