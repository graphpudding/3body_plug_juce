#pragma once

// 3Body MIDI 3D: библиотека ассетов Celestial (звёзды, планеты, корабли, окружения) и вид тел по сценариям.
//
// Library — что есть в папке библиотеки (documentation/asset_manifest.json): пути, имена, параметры.
//   Пока подбираем виды, ассеты читаются с диска (папка задаётся в dev-панели Scene или THREEBODY_ASSETS).
//   Папки нет — сцена рисуется прежними видами.
// Visuals — какой ассет у какого тела в каком сценарии, размер, вращение, окружение + общие ручки вида.
//   Правки dev-панели — в <app data>/3BodyMIDI3D/visuals.json; без файла — значения по умолчанию из кода.
//
// Всё — только из message thread.

#include <JuceHeader.h>
#include <map>
#include <vector>

namespace celestial
{
enum class Cat { Star, Planet, Ship };

struct Billboard
{
    juce::String node;      // узел GLB (плоскость свечения)
    float side = 0.5f;      // сторона плоскости в единицах модели
    float k = 1.0f;         // яркость
    int kind = 0;           // 0 — сопло, 1 — красный, 2 — зелёный, 3 — белый огонь
};

struct Asset
{
    juce::String id, name;
    Cat cat = Cat::Planet;
    juce::File glb;
    juce::File surface;     // звезда: поверхность; планета, корабль: base color
    juce::File glow;        // звезда: корона; планета: атмосфера
    juce::File normal, roughness, metallic, emissive; // корабль
    float glowColour[3] { 1, 1, 1 }; // sRGB 0…1
    float glowK = 1.0f;     // яркость короны / атмосферы
    float glowScale = 1.5f; // половина стороны плоскости свечения, в радиусах тела
    // звезда (star_surface)
    float intensity = 2.0f, flow = 0.07f, speed = 0.1f, contrast = 1.3f, limb = 0.5f;
    float ramp[4][3] {};
    // корабль (ship_surface)
    bool hole = false;            // чёрная дыра: вместо шара — плоскость к камере со своим материалом (горизонт, диск аккреции)
    int rocks = 1;                // астероид: сколько камней в модели (группа — пара кружит друг вокруг друга)
    bool rock = false;            // астероид: модель-камень из раздела asteroids (грузится как корабль, но без огней и следа)
    bool hasForward = false;
    float forward[3] { 0, 0, 1 }; // нос модели
    bool hasBack = false;
    float back[3] { 0, 0, -1 };   // куда уходит выхлоп (engine_back_axis), в осях модели
    float rimColour[3] { 0.55f, 0.8f, 1.0f };
    float rimStrength = 1.3f, rimPower = 2.2f, selfIllum = 0.1f, emissiveStrength = 0.0f;
    std::vector<Billboard> billboards;
};

struct Environment
{
    juce::String id, name;
    juce::File nebula;
};

class Library
{
public:
    static Library& get();

    // папка библиотеки: THREEBODY_ASSETS, иначе из visuals.json; пустая / без манифеста — библиотеки нет
    void setRoot (const juce::File&);
    const juce::File& root() const { return rootDir; }
    bool ok() const { return ! assets.empty(); }
    int generation() const { return gen; } // меняется при смене папки — сцены сбрасывают кэш текстур

    std::vector<Asset> assets;
    std::vector<Environment> envs;
    int find (const juce::String& id) const;     // −1 — нет
    int findEnv (const juce::String& id) const;  // −1 — нет
    int count (Cat) const;
    int nth (Cat, int k) const;                  // k-й ассет категории (по кругу), −1 — нет

private:
    void load();
    juce::File rootDir;
    int gen = 0;
};

struct BodyVis
{
    juce::String asset;     // id ассета; пусто — по умолчанию
    float size = 1.0f;      // множитель видимого размера (физика не меняется)
    float spin = 1.0f;      // множитель скорости вращения
    // опоры сцены (не вид: меняют ноты и физику) — ручки в карточке тела считаются от них
    float field = 1.0f;      // носитель: размер нотного поля × авто
    float orbitSize = 1.0f;  // полуось орбиты × сценарий
    float orbitShape = -1.0f; // e орбиты; < 0 — как в сценарии
    float atmo = 1.0f;       // планета: атмосфера (ореол, светящийся край) × общие настройки; 0 — тело без атмосферы
    float glow = 0.0f;       // планета: собственное свечение поверхности (живые полосы; видна и ночная сторона)
    float drift = 0.0f;      // корабль: 1 — не разворачивается по ходу, а висит в одном положении и медленно вращается (спутник)
    float tail = 0.0f;       // комета: светящийся газовый хвост от ближайшей звезды, длина в радиусах тела (0 — нет)
    float tint = -1.0f;      // свой цвет свечения тела (кольца нот, газовый хвост): оттенок в градусах 0–360; < 0 — цвет ассета
    float jet = 0.0f;        // звезда: два джета вверх и вниз от плоскости орбит, длина в радиусах звезды (0 — нет)
};

// Число, которого в JSON может не быть: нет — берётся общее (Tweaks) или текущее.
struct Opt
{
    bool set = false;
    float v = 0.0f;
    float or_ (float def) const { return set ? v : def; }
    bool operator== (const Opt& o) const { return set == o.set && (! set || v == o.v); }
    bool operator!= (const Opt& o) const { return ! (*this == o); }
};

// Камера сцены (композиция кадра). Положение задано — камера встаёт так при входе в сцену и при правке файла;
// мышь по-прежнему крутит (кнопка «Camera -> scene» dev-панели запоминает текущее положение).
struct SceneCam
{
    Opt alpha, beta, radius;        // орбитальная камера: азимут, угол от вертикали (рад), дистанция
    Opt fov, panX, panY, spin;      // поверх общих (Tweaks): угол обзора, сдвиг центра кадра, облёт
    Opt follow;                     // за чем смотрит: −2 центр сцены, −3 выделенное тело, −4 центр масс, ≥ 0 — тело
    Opt sway, swayPeriod;           // покачивание по азимуту: размах (рад) и период (с)
    bool operator== (const SceneCam& o) const
    {
        return alpha == o.alpha && beta == o.beta && radius == o.radius
            && fov == o.fov && panX == o.panX && panY == o.panY && spin == o.spin
            && follow == o.follow && sway == o.sway && swayPeriod == o.swayPeriod;
    }
    bool operator!= (const SceneCam& o) const { return ! (*this == o); }
};

struct SceneVis
{
    juce::String env;       // id окружения; пусто — по умолчанию
    std::vector<BodyVis> bodies; // по номеру тела в сценарии
    float space = 1.0f;     // опора: размер колец Space × авто
    float scale = 1.0f;     // видимый размер всех тел сцены × (физика не меняется)
    Opt skyYaw, skyPitch, skyBrightness; // небо этой сцены — поверх общих (Tweaks)
    // траектории этой сцены: pathFrame 0 — в мире (тела идут по общей неподвижной кривой), 1 — вокруг центра орбиты
    // тела (не задано — 1); длина и затухание — поверх общих
    Opt pathFrame, pathLen, pathFade;
    Opt time; // скорость времени, с которой система открывается (выбор системы ставит её; дальше ручка свободна)
    SceneCam cam;
    // общие ручки вида (Tweaks), переопределённые для этой сцены: имя ручки → значение. Действуют, пока сцена на экране.
    std::map<juce::String, float> tweaks;
};

// Общие ручки вида (все сценарии). Значения по умолчанию — из эталонной сцены друга (previews/filament_test/index.html).
struct Tweaks
{
    float bloom = 0.25f, ibl = 5.5f, starLight = 1.0f, term = 0.42f;      // bloom, IBL ×1000, свет звёзд ×, мягкость терминатора
    float starK = 1.0f, coronaK = 1.0f, atmoK = 1.0f;                     // множители к значениям из манифеста
    float shipSize = 2.5f, rimK = 1.0f, selfIllum = 0.1f, nav = 9.0f, engine = 1.6f;
    float shipKey = 220.0f, shipFill = 22.0f, halo = 0.12f;               // свет корабля (×1000 лк), подсветка сзади
    float flame = 2.4f, flameLen = 0.7f, trail = 3.2f, trailLen = 1.0f;   // пламя, след (длина ×)
    float layers = 1.0f;                                                  // оболочки и кольца нот: яркость
    float skyBrightness = 1.5f, starBrightness = 3.0f, starDensity = 1.5f, starSize = 0.07f, skyYaw = 0.0f, skyPitch = 0.0f;
    // композиция кадра: угол обзора (рад, по вертикали), сдвиг центра кадра (доли высоты окна: + вправо / вниз),
    // облёт камеры (рад/с), видимый размер всех тел ×
    float fov = 0.8f, panX = 0.0f, panY = 0.0f, camSpin = 0.0f, bodyScale = 1.0f;
    float meteorEvery = 5.0f, meteorK = 1.0f; // метеоры на небе: раз в сколько секунд (0 — нет), яркость
    // кольца нот: насколько гаснут дальние (0…1), толщина ближнего и дальнего (×), вращение рисунка (рад/с),
    // глубина тёмных дуг рисунка (0 — ровное кольцо)
    float ringFade = 0.8f, ringNear = 1.4f, ringFar = 0.7f, ringSpin = 0.12f, ringDash = 0.5f;
    // траектории тел (пройденный путь — тонкая линия с точками): длина (× виток), яркость, толщина линии (px),
    // число точек на длину, размер точки (px)
    float pathLen = 1.0f, pathAlpha = 0.85f, pathWidth = 1.2f, pathDots = 60.0f, pathDotSize = 2.0f;
    float pathFade = 0.6f;                    // траектория: 0 — ровная по всей длине, 1 — гаснет к хвосту
    float shellFill = 1.0f;                   // оболочки колец нот: дымка внутри (×)
    float fpsCap = 60.0f;                     // производительность: не больше стольких кадров сцены в секунду (0 — сколько даёт экран)
    float renderMP = 0.0f;                    // производительность: не больше стольких мегапикселей в кадре сцены (0 — все пиксели экрана)
    float skySoft = 3.0f;                     // сглаживание карты туманности (мип-уровень): прячет блоки сжатия на ярком фоне; 0 — как есть
    float bhLens = 3.0f;                      // чёрная дыра: сила изгиба неба вокруг (0 — выключено)
    float coma = 1.0f;                        // комета: размер светящегося облака вокруг ядра ×
    float skySpin = 0.0f;                     // небо медленно вращается вокруг вертикали само, град/с (камера при этом стоит)
    float pathTurns = 0.0f;                   // траектория: не длиннее стольких витков своей орбиты (0 — только по времени)
    float pathClear = 1.25f;                  // траектория не заходит на диск носителя: зазор в его радиусах (0 — выкл)
    // далёкое солнце (сцены без звёзд) — относительно камеры: вбок (на экране: − справа, + слева), вверх, к зрителю (меньше — глубже тень)
    float sunSide = -0.7f, sunUp = 0.55f, sunFront = 0.45f;
    float atmoShade = 0.8f;                   // ореол атмосферы: насколько гаснет с теневой стороны (0 — ровный)
    float ringPulse = 0.0f, ringPulseRate = 0.25f; // кольца нот: лёгкая волна яркости от центра (доля, Гц)
    float atmoRim = 0.0f;                     // планеты: светящийся край (френель) со стороны света — объём
    float flare = 0.0f, vignette = 0.0f;      // постобработка: блики объектива от ярких мест, затемнение краёв кадра (0…1)
    // стиль: mono — всё к одному холодному тону (текстуры тел теряют цвет; кольца, ореолы, траектории, подписи —
    // холодный белый), bodyDim — яркость поверхности тел (меньше — тёмные тела, читаются по светящемуся краю),
    // haze — дымка: светящийся диск пыли в плоскости орбит носителя
    float mono = 0.0f, bodyDim = 1.0f, haze = 0.0f;
    // поля нот как в «технической» схеме: ringTone — цвет колец и оболочек к нейтральному белому (0…1),
    // ringInner — яркость внутренних плоских колец (внешнее, край поля, — всегда полной), shellLine — контуры оболочек ×
    float ringTone = 0.0f, ringInner = 1.0f, shellLine = 1.0f;
    // траектория: pathTone — цвет к белому (0…1), pathChevron — стрелки направления вместо крупных точек (0 / 1),
    // pathHead — яркая цветная «голова» линии у тела (0…1)
    float pathTone = 0.0f, pathChevron = 0.0f, pathHead = 0.0f;
    float fog = 0.0f, fogStart = 10.0f;       // общий туман по глубине: плотность и с какого расстояния от камеры
    // поверхность звёзд библиотеки: контраст рисунка (× к значению ассета; меньше — мягче, ровнее светится),
    // starLift — тёмные прожилки подтягиваются к цвету ячеек (0…1)
    float starContrast = 1.0f, starLift = 0.0f;
    float pathDash = 0.0f;                    // траектория штрихами: доля разрыва в каждом шаге точек (0 — сплошная)
    // свечение звезды: широкий мягкий ореол без границы (яркость, размер в радиусах звезды, плотное ядро у диска)
    float sunGlow = 0.0f, sunGlowSize = 12.0f, sunCore = 1.0f;
    // атмосфера планет: atmoInner — свечение внутри края диска, сильнее на освещённой стороне;
    // atmoSoft — внешний ореол: 0 — текстура ассета, 1 — мягкий дымчатый, плавно в ноль
    float atmoInner = 0.0f, atmoSoft = 0.0f;
    float ringGlow = 0.0f;                    // кольца нот: мягкое свечение вокруг линии (объём)
    float fogLum = 1.0f;                      // туман: яркость его цвета (светящаяся дымка, а не только затемнение)
    float wash = 0.0f;                        // общая тёмно-синяя заливка поверх сцены (поднимает чёрное в синий), 0…1
    // звезда: starInner — свечение внутри края диска (яркий насыщенный ободок), starLimb — потемнение к краю (× к ассету)
    float starInner = 0.0f, starLimb = 1.0f;
    float ringBand = 0.0f;                    // поля нот — диск: полупрозрачная заливка полос между кольцами (разной плотности)
    float planetHalo = 0.0f, planetHaloSize = 7.0f; // планеты: большое рассеянное свечение (яркость, размер в радиусах)
    // starTex — поверхность звезды: 0 — цвета по шкале ассета, 1 — цвет самой текстуры (насыщенный, с тёмными
    // прожилками и яркими ядрами ячеек); starGain — её яркость, starGamma — контраст (больше — глубже прожилки)
    float starTex = 0.0f, starGain = 1.7f, starGamma = 1.25f;
    float starFlow = 1.0f;                    // течение рисунка звезды (× к ассету): меньше — рисунок чётче
    // атмосфера планет от света: atmoBack — в контровом свете (свет за планетой) загорается весь обод;
    // atmoEdge — тонкая яркая линия у самого края диска. lensFlare — блики объектива от звезды (0 — нет)
    float atmoBack = 0.0f, atmoEdge = 0.0f, lensFlare = 0.0f;
    // несколько носителей: кольца каждого мягко сходят на нет там, где ближе чужой носитель (0 — как раньше, наслаиваются)
    float ringBlend = 0.0f;
    float jetK = 1.0f, jetWidth = 1.0f; // джет системы: яркость ×, ширина ×
    float starWarm = 0.0f;                    // звезда цветом текстуры (starTex = 2): насыщеннее и рыжее (0…1)
    // планеты: termSoft — мягкая граница день/ночь (свет заходит за терминатор), night — подсветка ночной стороны
    float termSoft = 0.0f, night = 0.0f;
    float planetGlow = 0.0f;                  // собственное свечение всех планет (к BodyVis::glow)
    // смена ноты у тела: длительность (с), насколько подпись вырастает, свечение, сдвиг цвета к горячему (0…1)
    float noteTime = 1.6f, notePop = 0.22f, noteGlow = 0.35f, noteHeat = 0.8f;
};

// Списки меню сцен (dev-панель Scene): сцена — в одном из них или ни в одном (тогда — в разделе Old).
enum class SceneList { None, Planets, Math };

class Visuals
{
public:
    static Visuals& get();

    std::map<int, SceneVis> scenes; // ключ — номер сценария
    Tweaks tweaks;                  // действующие: общие + переопределения сцены, которая сейчас на экране
    Tweaks base;                    // общие (как в файле)
    void setActiveScene (int scene); // какая сцена на экране — её переопределения ложатся поверх общих
    juce::String assetRoot;         // папка библиотеки (только этот компьютер; в kDefaults не идёт)
    std::vector<int> planets, math; // номера сценариев в порядке добавления

    const SceneVis* find (int scene) const;
    SceneVis& edit (int scene, int bodies); // создать запись, если нет; не меньше bodies тел
    SceneList listOf (int scene) const;
    void setList (int scene, SceneList);    // убирает из другого списка; сохраняет файл
    int listsGeneration() const { return listsGen; } // меняется при правке списков — меню сцен перестраивается
    void save();                            // в visuals.json
    void resetToDefaults();
    juce::String toJson() const;            // как в файле — вставить в kDefaults (Celestial.cpp)

    // ── живой режим (dev) ──
    // Задана папка (переменная THREEBODY_LIVE или -DTHREEBODY_LIVE_DIR при сборке) — настройки лежат в
    // <папка>/live.json вместо visuals.json, и файл перечитывается на ходу: правка в нём сразу видна на сцене.
    // Рядом плагин пишет status.json (что сейчас на экране) и frame.jpg (кадр — когда в файле меняют "snap").
    static juce::File liveDir();            // пусто — живого режима нет
    bool pollLive();                        // файл изменился снаружи и перечитан (звать из message thread)
    int generation() const { return gen; }  // меняется при каждом перечитывании
    int gotoScene = -1;                     // поле "goto" файла: номер системы, которую открыть (−1 — не трогать)
    int snap = 0;                           // номер запрошенного кадра (поле "snap" файла)
    juce::String liveError;                 // файл не разобрался — что не так (уходит в status.json)

private:
    int activeScene = -1;
    void applyScene();  // tweaks = base + переопределения активной сцены
    void reconcile();   // ручки, изменённые в tweaks напрямую (dev-окна), разнести: в переопределение сцены или в общие
    Visuals();
    void fromJson (const juce::var&);
    void loadDefaults();
    int listsGen = 0, gen = 0;
    juce::String lastText;                  // что в файле (чтобы не перечитывать свою же запись)
    juce::int64 lastStamp = 0, lastSize = -1;
    juce::uint32 lastPoll = 0;
};
} // namespace celestial
