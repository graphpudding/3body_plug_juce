#pragma once

#include "SceneSource.h"
#include "Raster.h"
#include <vector>

// 3D-сцена на juce::Graphics: своя перспективная проекция и орбитальная камера
// (как ArcRotateCamera в Babylon: alpha — азимут, beta — от вертикали).
// Слои: фон → сетка → границы полей → следы → тела → bloom (размытая уменьшенная копия
// ярких элементов поверх кадра).
class SceneView : public juce::Component, private juce::Timer
{
public:
    explicit SceneView (SceneSource&);
    ~SceneView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // настройки вида (читаются из View-state процессора)
    void syncFromViewState();
    void clearTrails();

    // прямоугольник непрозрачной панели: под ней сцену не перерисовываем,
    // а центр кадра смещается вправо от неё
    void setPanelBounds (juce::Rectangle<int> r) { panelBounds = r; leftInset = r.getRight(); }

private:
    struct V3 { float x = 0, y = 0, z = 0; };
    struct Projected { float x = 0, y = 0, depth = 0, scale = 0; bool visible = false; };

    void timerCallback() override;
    void updateCamera();
    Projected project (V3 p) const;
    V3 toCamera (V3 p) const;
    Projected projectCam (V3 c) const;

    bool projectSegment (V3 a, V3 b, juce::Point<float>& pa, juce::Point<float>& pb) const;
    void drawGrid (const raster::Canvas&);
    void drawFieldEdges (const raster::Canvas&);
    void drawTrails (juce::Graphics&, float widthScale, float alphaScale);
    void drawBodies (juce::Graphics&, bool glowOnly);
    void drawBloom();
    void drawReadout (juce::Graphics&);
    void drawLabels (juce::Graphics&);
    void saveCamera();

    SceneSource& processor;
    SceneSnapshot snap;
    std::uint32_t lastGeneration = 0xffffffff;
    double lastSimTime = -1;

    // следы: кольцевые буферы позиций на тело
    std::vector<std::vector<V3>> trails;
    std::vector<int> trailHead;
    std::vector<int> trailSize;
    int trailLength = 260;
    bool showTrails = true, showGrid = true, topView = false;

    // камера
    float alpha = juce::MathConstants<float>::pi * 0.35f;
    float beta = juce::MathConstants<float>::pi * 0.38f;
    float radius = 70.0f;
    V3 camPos, right, up, fwd;
    float focal = 1.0f, cx = 0, cy = 0;
    int leftInset = 0;
    juce::Rectangle<int> panelBounds;
    double paintMsSum = 0; int paintCount = 0; // замер paint (dev hooks); поля всегда — один layout класса
public:
    double sectionMs[6] {};                     // grid, fields, trails, bodies, bloom, readout (dev hooks)
private:
    juce::Point<float> lastMouse;

    juce::Image frame, bloomImage;
    juce::Rectangle<int> sceneArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SceneView)
};
