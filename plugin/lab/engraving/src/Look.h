#pragma once

// Ручки облика гравюры. Значения по умолчанию — стартовые; подбираются в dev-панели,
// «Copy values» кладёт в буфер строки для вставки сюда.

#include <vector>

struct EngraveLook
{
    // свет
    float wrap = 0.15f, ambient = 0.0f;
    // тон
    float texAmount = 0.6f, texContrast = 1.5f;
    float toneGamma = 1.3f, planetMap = 1.0f, moonMap = 1.0f;
    float levels = 5.0f, quantize = 0.3f;
    // штрих
    float spacingPx = 5.38f, slice = 0.75f, lineGain = 1.35f, darkest = 0.65f;
    float startA = 0.22f, startB = 0.5f, startC = 0.97f;
    float curve = 0.2f, angleA = 0.0f, angleB = 75.0f, angleC = -60.0f, axesYaw = 0.0f; // оси серий: наклон от Y вокруг Z
    float contourLevel = 0.0f, contourPx = 0.8f;
    float outlinePx = 1.6f;
    // цвет
    float washTone = 0.3f, inkOpacity = 0.92f, tintAmount = 0.35f;
    float paperH = 0.11f, paperS = 0.13f, paperV = 0.925f;
    float inkH = 0.08f, inkS = 0.30f, inkV = 0.17f;
    float planetH = 0.58f, planetS = 0.25f;
    float moonH = 0.08f, moonS = 0.20f;
    // рука гравёра и кипение
    float wobble = 0.35f, wobbleScale = 3.0f, pressure = 0.35f, breaks = 0.3f, lineJitter = 0.15f;
    float angleJitter = 1.5f, spacingJitter = 0.04f;
    float ragged = 0.12f, termWobble = 0.06f, warp = 0.5f, lineWobble = 0.2f, dash = 0.42f, dashLenPx = 14.0f;
    float coastWobble = 1.0f, contourBreaks = 0.18f;
    float boilFps = 8.0f, boil = 0.35f;
    // бумага
    float grain = 0.07f, grainPx = 1.2f, grainFps = 7.1f, fibers = 0.04f, stains = 0.12f, stainScale = 0.6f, inkGrain = 0.3f;
    // солнце (в центре системы, источник света)
    float sunRadius = 2.2f, starDay = 40.0f, limbPow = 1.0f, spots = 0.8f, spotLevel = -0.12f;
    float starNoise = 1.0f, starNoiseScale = 9.0f, starNoiseSpeed = 0.05f;
    float promCount = 0.0f, promHeight = 0.22f, promWave = 0.3f;
    float sunH = 0.11f, sunS = 0.45f, sunTint = 0.55f;
    // орбита планеты вокруг солнца
    float orbitA = 14.0f, orbitE = 0.3f, orbitPeriod = 120.0f;
    // спутник
    float antennaPx = 1.3f;
    // время
    float timeScale = 1.0f;
};

struct LookParam
{
    const char* id;
    const char* label;
    const char* group;
    float EngraveLook::* field;
    float lo, hi;
};

inline const std::vector<LookParam>& lookParams()
{
    static const std::vector<LookParam> v {
        { "wrap", "Terminator softness", "Light", &EngraveLook::wrap, 0.0f, 1.0f },
        { "ambient", "Night side light", "Light", &EngraveLook::ambient, 0.0f, 0.6f },

        { "texAmount", "Surface map → tone", "Tone", &EngraveLook::texAmount, 0.0f, 1.0f },
        { "texContrast", "Surface contrast", "Tone", &EngraveLook::texContrast, 0.2f, 10.0f },
        { "toneGamma", "Tone gamma (clean lights)", "Tone", &EngraveLook::toneGamma, 0.5f, 3.0f },
        { "planetMap", "Planet map sign", "Tone", &EngraveLook::planetMap, -1.0f, 1.0f },
        { "moonMap", "Moon map sign", "Tone", &EngraveLook::moonMap, -1.0f, 1.0f },
        { "levels", "Tone levels", "Tone", &EngraveLook::levels, 2.0f, 10.0f },
        { "quantize", "Quantize (steps)", "Tone", &EngraveLook::quantize, 0.0f, 1.0f },

        { "spacingPx", "Line spacing (px)", "Hatch", &EngraveLook::spacingPx, 2.0f, 16.0f },
        { "slice", "Parallels ↔ slices", "Hatch", &EngraveLook::slice, 0.0f, 1.0f },
        { "lineGain", "Line swell", "Hatch", &EngraveLook::lineGain, 0.3f, 3.0f },
        { "darkest", "Max ink in deep shade", "Hatch", &EngraveLook::darkest, 0.2f, 1.0f },
        { "startA", "Series A from tone", "Hatch", &EngraveLook::startA, 0.0f, 1.0f },
        { "startB", "Series B (cross) from", "Hatch", &EngraveLook::startB, 0.0f, 1.0f },
        { "startC", "Series C from", "Hatch", &EngraveLook::startC, 0.0f, 1.0f },
        { "curve", "Series A curvature", "Hatch", &EngraveLook::curve, 0.0f, 0.6f },
        { "angleA", "Map series tilt", "Hatch", &EngraveLook::angleA, -90.0f, 90.0f },
        { "angleB", "Series B angle (on screen)", "Hatch", &EngraveLook::angleB, -90.0f, 90.0f },
        { "angleC", "Series C angle (on screen)", "Hatch", &EngraveLook::angleC, -90.0f, 90.0f },
        { "axesYaw", "Map series yaw", "Hatch", &EngraveLook::axesYaw, -180.0f, 180.0f },
        { "contourLevel", "Coast contour level", "Hatch", &EngraveLook::contourLevel, -0.3f, 0.3f },
        { "contourPx", "Coast contour (px)", "Hatch", &EngraveLook::contourPx, 0.0f, 3.0f },
        { "outlinePx", "Outline (px)", "Hatch", &EngraveLook::outlinePx, 0.0f, 5.0f },

        { "washTone", "Grey wash in shade", "Colour", &EngraveLook::washTone, 0.0f, 0.8f },
        { "inkOpacity", "Ink opacity", "Colour", &EngraveLook::inkOpacity, 0.2f, 1.0f },
        { "tintAmount", "Watercolour tint", "Colour", &EngraveLook::tintAmount, 0.0f, 1.0f },
        { "paperH", "Paper hue", "Colour", &EngraveLook::paperH, 0.0f, 1.0f },
        { "paperS", "Paper saturation", "Colour", &EngraveLook::paperS, 0.0f, 0.6f },
        { "paperV", "Paper brightness", "Colour", &EngraveLook::paperV, 0.5f, 1.0f },
        { "inkH", "Ink hue", "Colour", &EngraveLook::inkH, 0.0f, 1.0f },
        { "inkS", "Ink saturation", "Colour", &EngraveLook::inkS, 0.0f, 1.0f },
        { "inkV", "Ink brightness", "Colour", &EngraveLook::inkV, 0.0f, 0.6f },
        { "planetH", "Planet tint hue", "Colour", &EngraveLook::planetH, 0.0f, 1.0f },
        { "planetS", "Planet tint sat", "Colour", &EngraveLook::planetS, 0.0f, 1.0f },
        { "moonH", "Moon tint hue", "Colour", &EngraveLook::moonH, 0.0f, 1.0f },
        { "moonS", "Moon tint sat", "Colour", &EngraveLook::moonS, 0.0f, 1.0f },

        { "wobble", "Line wobble (of spacing)", "Hand", &EngraveLook::wobble, 0.0f, 1.5f },
        { "wobbleScale", "Wobble waves", "Hand", &EngraveLook::wobbleScale, 0.5f, 12.0f },
        { "pressure", "Pressure (width varies)", "Hand", &EngraveLook::pressure, 0.0f, 1.0f },
        { "breaks", "Breaks in light", "Hand", &EngraveLook::breaks, 0.0f, 1.0f },
        { "lineJitter", "Per-line shift", "Hand", &EngraveLook::lineJitter, 0.0f, 0.5f },
        { "angleJitter", "Angle jitter per drawing (deg)", "Hand", &EngraveLook::angleJitter, 0.0f, 8.0f },
        { "spacingJitter", "Spacing jitter per drawing", "Hand", &EngraveLook::spacingJitter, 0.0f, 0.2f },
        { "ragged", "Ragged shadow edge", "Hand", &EngraveLook::ragged, 0.0f, 0.5f },
        { "termWobble", "Terminator wobble", "Hand", &EngraveLook::termWobble, 0.0f, 0.4f },
        { "warp", "Uneven spacing", "Hand", &EngraveLook::warp, 0.0f, 2.0f },
        { "lineWobble", "Per-line wobble", "Hand", &EngraveLook::lineWobble, 0.0f, 1.0f },
        { "dash", "Cross strokes: gaps", "Hand", &EngraveLook::dash, 0.0f, 0.8f },
        { "dashLenPx", "Cross stroke length (px)", "Hand", &EngraveLook::dashLenPx, 3.0f, 60.0f },
        { "coastWobble", "Coast line wobble", "Hand", &EngraveLook::coastWobble, 0.0f, 4.0f },
        { "contourBreaks", "Coast / outline breaks", "Hand", &EngraveLook::contourBreaks, 0.0f, 0.6f },
        { "boilFps", "Redraws per second (0 = still)", "Hand", &EngraveLook::boilFps, 0.0f, 24.0f },
        { "boil", "How different each redraw", "Hand", &EngraveLook::boil, 0.0f, 1.0f },

        { "grain", "Grain", "Paper", &EngraveLook::grain, 0.0f, 0.3f },
        { "grainPx", "Grain size (px)", "Paper", &EngraveLook::grainPx, 0.5f, 4.0f },
        { "grainFps", "Grain flicker per second", "Paper", &EngraveLook::grainFps, 0.0f, 30.0f },
        { "fibers", "Fibers", "Paper", &EngraveLook::fibers, 0.0f, 0.2f },
        { "stains", "Stains", "Paper", &EngraveLook::stains, 0.0f, 0.6f },
        { "stainScale", "Stain size", "Paper", &EngraveLook::stainScale, 0.1f, 2.0f },
        { "inkGrain", "Grain in ink", "Paper", &EngraveLook::inkGrain, 0.0f, 1.0f },

        { "sunRadius", "Sun size", "Sun", &EngraveLook::sunRadius, 0.5f, 5.0f },
        { "starDay", "Sun rotation (s per turn)", "Sun", &EngraveLook::starDay, 5.0f, 300.0f },
        { "limbPow", "Limb darkening", "Sun", &EngraveLook::limbPow, 0.1f, 3.0f },
        { "spots", "Sunspots", "Sun", &EngraveLook::spots, 0.0f, 2.0f },
        { "spotLevel", "Spot outline level", "Sun", &EngraveLook::spotLevel, -0.4f, 0.0f },
        { "starNoise", "Boiling surface", "Sun", &EngraveLook::starNoise, 0.0f, 1.5f },
        { "starNoiseScale", "Boiling cell size (waves)", "Sun", &EngraveLook::starNoiseScale, 1.0f, 20.0f },
        { "starNoiseSpeed", "Boiling speed", "Sun", &EngraveLook::starNoiseSpeed, 0.0f, 2.0f },
        { "promCount", "Prominences (count)", "Sun", &EngraveLook::promCount, 0.0f, 16.0f },
        { "promHeight", "Prominence height (of radius)", "Sun", &EngraveLook::promHeight, 0.03f, 0.6f },
        { "promWave", "Flame wave", "Sun", &EngraveLook::promWave, 0.0f, 1.0f },
        { "sunH", "Sun tint hue", "Sun", &EngraveLook::sunH, 0.0f, 1.0f },
        { "sunS", "Sun tint sat", "Sun", &EngraveLook::sunS, 0.0f, 1.0f },
        { "sunTint", "Sun watercolour", "Sun", &EngraveLook::sunTint, 0.0f, 1.0f },
        { "orbitA", "Planet orbit size", "Orbit", &EngraveLook::orbitA, 5.0f, 40.0f },
        { "orbitE", "Planet orbit eccentricity", "Orbit", &EngraveLook::orbitE, 0.0f, 0.8f },
        { "orbitPeriod", "Planet year (s)", "Orbit", &EngraveLook::orbitPeriod, 10.0f, 600.0f },

        { "antennaPx", "Antenna width (px)", "Satellite", &EngraveLook::antennaPx, 0.5f, 4.0f },
        { "timeScale", "Time speed", "Time", &EngraveLook::timeScale, 0.0f, 4.0f },
    };
    return v;
}
