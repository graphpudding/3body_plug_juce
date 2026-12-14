#pragma once
#include <functional>

#include "SceneSource.h"
#include "Raster.h"
#include <memory>
#include <vector>

#if THREEBODY_FILAMENT
 #include "ui3d/Scene3D.h"
 #include "ui3d/Celestial.h"
#endif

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
    // (панель-док внизу окна — шире, чем выше: центр кадра поднимается над ней)
    void setPanelBounds (juce::Rectangle<int> r)
    {
        panelBounds = r;
        const bool docked = r.getWidth() > r.getHeight();
        leftInset = docked ? 0 : r.getRight();
        bottomInset = docked ? juce::jmax (0, getHeight() - r.getY()) : 0;
    }

private:
    struct V3 { float x = 0, y = 0, z = 0; };
public:
    // ассет библиотеки, которым тело i нарисовано в последнем 3D-кадре (для иконок в интерфейсе); −1 — нет
    int bodyAssetIndex (int i) const { return i >= 0 && i < tb::kMaxBodies ? visAsset[i] : -1; }
private:
    int visAsset[tb::kMaxBodies];
    struct Projected { float x = 0, y = 0, depth = 0, scale = 0; bool visible = false; };

    void timerCallback() override;
    void updateCamera();
    Projected project (V3 p) const;
    V3 toCamera (V3 p) const;
    Projected projectCam (V3 c) const;

    bool projectSegment (V3 a, V3 b, juce::Point<float>& pa, juce::Point<float>& pb) const;
    void drawGrid (const raster::Canvas&);
    void drawFieldEdges (const raster::Canvas&);
    void drawOrbits (const raster::Canvas&);
    void drawTrails (juce::Graphics&, float widthScale, float alphaScale);
    void drawBodies (juce::Graphics&, bool glowOnly);
    void drawBloom();
    void drawReadout (juce::Graphics&);
    void drawLabels (juce::Graphics&);
    void saveCamera();

    SceneSource& processor;
    SceneSnapshot snap;
    // 3Body MIDI: физика считается аудиоблоками — положения приходят рывками (по блоку DAW, неровно).
    // У картинки свои часы симуляции: идут с измеренной скоростью симуляции, ~1.5 блока позади
    // свежего снимка; положение — между двумя соседними снимками по этим часам → скорость ровная.
    struct Key { double sim = 0, at = 0; std::array<std::array<float, 3>, tb::kMaxBodies> pos {}; };
    static constexpr int kKeys = 8;
    std::array<Key, kKeys> keys {};
    int keyCount = 0;                        // keys[0] — самый старый
    std::uint32_t keyGeneration = 0xffffffff;
    int keyBodies = -1;
    double playSim = 0, playAt = 0, simRate = 0, blockMs = 16.0;
    void interpolateSnapshot();
    std::array<std::array<float, 3>, tb::kMaxBodies> heading {}; // куда летит тело (между соседними снимками) — нос корабля
    std::uint32_t lastGeneration = 0xffffffff;
    double lastSimTime = -1;

    // следы: кольцевые буферы позиций на тело
    std::vector<std::vector<V3>> trails;
    std::vector<int> trailHead;
    std::vector<int> trailSize;
    std::vector<std::vector<double>> trailTimes; // время симуляции каждой точки (режим по времени)
    std::vector<std::vector<double>> trailTurns; // накопленный поворот тела (рад) в каждой точке — от процессора
    int trailLength = 260;
    double lastTrailTime = -1e300;              // время симуляции последней точки хвоста (режим по времени)
    static constexpr int kTimedTrailPoints = 900;  // точек на trailSimTime
    static constexpr int kTimedTrailBuffer = 3600; // буфер — 4 × trailSimTime (хвост по оборотам бывает длиннее)
    double trailScale = 1.0;                    // длина хвоста × (ползунок Trail)

    // камера следит за телом: −2 — центр, −1 — самое тяжёлое, ≥ 0 — номер тела
    int follow = -2;
    int followIndex() const;
    V3 camTarget;
    void updateCamTarget();
    V3 camOffset;                               // затухающий сдвиг от цели — плавный переход при смене цели
    int camKey = -1000;
    double camAtMs = 0;
    juce::Point<float> downMouse;
    // призрак орбиты: показывается, пока идёт переход, и ещё пару секунд после поворота ручки
    double orbitShowUntil[tb::kMaxBodies] {};
    float lastTargetA[tb::kMaxBodies] {}, lastTargetE[tb::kMaxBodies] {};
    float bodyRadius (int i) const;
    int selectedIndex() const;  // 3Body MIDI: выделенное тело (вид "selected", −1 — самое тяжёлое)
    bool showTrails = true, showGrid = true, topView = false;
    bool showRings = true;      // 3Body MIDI: кольца нот (вид "rings") — кнопка в панели
    // подпись ноты у тела: когда сменилась (подпись «рождается» из вспышки)
    juce::String labelText[tb::kMaxBodies];
    float labelPop[tb::kMaxBodies] {}, labelPop0[tb::kMaxBodies] {}; // свечение за подписью: сейчас и в момент смены ноты
    double labelAt[tb::kMaxBodies] {};

    // камера
    float alpha = juce::MathConstants<float>::pi * 0.35f;
    float beta = juce::MathConstants<float>::pi * 0.38f;
    float radius = 70.0f;
    float fov = 0.8f;                           // вертикальный угол обзора, как у Babylon по умолчанию
    float panX = 0.0f, panY = 0.0f;             // сдвиг центра кадра, доли высоты окна (3D: композиция сцены)
    V3 camPos, right, up, fwd;
    float focal = 1.0f, cx = 0, cy = 0;
    float pxScale = 1.0f;                       // физических пикселей на логический (кадр сцены)
    int leftInset = 0, bottomInset = 0;
    juce::Rectangle<int> panelBounds;
    double paintMsSum = 0; int paintCount = 0; // замер paint (dev hooks); поля всегда — один layout класса
public:
    double sectionMs[6] {};                     // grid, fields, trails, bodies, bloom, readout (dev hooks)
private:
    juce::Point<float> lastMouse;

    std::unique_ptr<juce::VBlankAttachment> vblank; // 3Body MIDI: перерисовка в такт монитору
    // 3Body MIDI: честный замер — сколько раз в секунду рисуется окно и сколько стоит весь paint
    int paintsPerSec = 0, paintCounter = 0, reusedPerSec = 0, reusedCounter = 0;
    double lastTickRepaint = 0, lastFrameAt = 0; // ограничение частоты кадров сцены
    double procCpuLast = 0, procCpuAt = 0, procCores = 0; // замер: ядер процессора на всё приложение
    bool frameReady = false;                     // в frame лежит готовый кадр 3D — его можно показать ещё раз
    double frameInterval() const;                // мс между кадрами сцены (0 — без ограничения)
    double paintMsAvg = 0, paintAccum = 0, paintWindowStart = 0;
    juce::Image frame, bloomImage;
    juce::Rectangle<int> sceneArea;
    float swayOffset = 0.0f; // покачивание камеры: сдвиг азимута сейчас (без 3D — всегда 0)

#if THREEBODY_FILAMENT
    // ветка test_3d: фон и тела рисует Filament, поверх — кольца, хвосты и подписи (пока 2D)
    std::unique_ptr<Scene3D> scene3d;
    bool use3d = true;
    bool failed3d = false;      // движок не поднялся — дальше только 2D
    bool render3d();
    void drawSelection (juce::Graphics&);
    void drawPaths (juce::Graphics&);           // траектории тел: пройденный путь — тонкая линия с точками
    float visJet[tb::kMaxBodies] {};            // джеты тела: длина в радиусах (0 — нет)
    juce::Colour visTint[tb::kMaxBodies];        // цвет свечения тела (ассета) — для джетов
    void drawJets (juce::Graphics&);
    float visRockAngle[tb::kMaxBodies] {};      // фаза кружения пары камней (та же, что ушла в 3D-сцену)
    float visRockPair[tb::kMaxBodies] {};       // > 0 — пара камней, кружащих друг вокруг друга: радиус тела в мире
    std::array<double, tb::kMaxBodies> pathPeriod {}; // траектория: принятый период орбиты тела (см. pathTurns)
    float visHue[tb::kMaxBodies] {};            // свой оттенок свечения тела, град (< 0 — цвет ассета)
    std::array<float, tb::kMaxBodies> tailLen {};  // хвост кометы: текущая (сглаженная) длина по пути
    bool visHole[tb::kMaxBodies] {};            // тело — чёрная дыра
    bool visRock[tb::kMaxBodies] {};            // телу назначена модель астероида
    float visTail[tb::kMaxBodies] {};           // хвост кометы: длина в радиусах тела (0 — нет)
    void drawTails (juce::Graphics&);
    bool visStar[tb::kMaxBodies] {};            // тело в последнем 3D-кадре — звезда (от неё блики объектива)
    void drawLensFlare (juce::Graphics&);
    float visRadius[tb::kMaxBodies] {};         // видимые радиусы тел в последнем 3D-кадре (траектория за телом не рисуется)

    // живой режим (ui3d/Celestial.h): настройки перечитываются на ходу; камера сцены — из файла;
    // в папку пишутся status.json (что на экране) и frame.jpg (кадр по запросу "snap")
    void liveTick();
    void writeLiveStatus();
    void saveLiveFrame();
    bool liveInit = false, liveStatusDue = false;
public:
    std::function<juce::var()> liveExtra;       // добавка в status.json (редактор кладёт сюда проверку звука)
    std::function<void (int)> onLiveGoto;       // живой режим просит открыть систему (поле "goto" файла)
private:
    int liveGoto = -1;                          // последнее отработанное поле "goto"
    int liveSnapIn = 0;                         // кадр — через столько перерисовок (ассеты успевают загрузиться)
    float camSway = 0.0f, camSwayPeriod = 20.0f; // покачивание камеры по азимуту (сдвиг — swayOffset)
    int liveGen = 0, liveSnap = 0, liveScene = -2, liveCount = -1, liveTicks = 0;
    float liveTime = -1.0f; // «родная» скорость времени сцены, которую уже видели (−1 — не задана)
    juce::String liveBase, liveErr;             // опоры текущей сцены: изменились в файле — пересобрать систему
    celestial::SceneCam liveCam;
    float camSpin = 0.0f;                       // облёт, рад/с
    double liveLastMs = 0;
#endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SceneView)
};
