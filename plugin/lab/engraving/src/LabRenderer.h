#pragma once

// Рендер лаборатории на Filament: кадр вне экрана (headless swap chain) → juce::Image,
// как в 3Body MIDI 3D. Свой облик: без PBR, без IBL, линейный тонмаппинг, экспозиция 1 —
// что посчитал шейдер, то и на бумаге.

#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <vector>
#include "Look.h"

class LabRenderer
{
public:
    LabRenderer();
    ~LabRenderer();

    bool ok() const { return impl != nullptr; }
    juce::String backendName() const;

    enum Surface { Earth = 0, Moon, Metal, Sun, kNumSurfaces };

    struct Body
    {
        float pos[3] {};
        float radius = 1;
        float spin = 0;                    // 0…1 оборота
        int surface = Earth;
        juce::Colour tint { juce::Colours::white };
        bool selfLit = false;              // звезда: светится сама
    };

    struct Segment { float a[3], b[3]; float widthPx = 1; }; // чернильная линия (антенны)

    struct Frame
    {
        float eye[3] {}, target[3] {}, up[3] { 0, 1, 0 };
        float fovDeg = 30;
        std::vector<Body> bodies;
        std::vector<Segment> segments;
        float sunPos[3] {};                // солнце — точечный источник света, рисуется гравюрой
        float sunRadius = 2;
        bool sun = true;
        double clock = 0;                  // реальное время, с — кипение штриха и зерно бумаги
        float pxScale = 1;                 // пикселей кадра на точку экрана (HiDPI)
    };

    bool render (const Frame&, const EngraveLook&, juce::Image& frame);

    // перечитать .filamat из LAB_MAT_OUT (после matc); false — старые остаются
    bool reloadMaterials (juce::String& error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
