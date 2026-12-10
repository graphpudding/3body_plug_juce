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
};

struct SceneVis
{
    juce::String env;       // id окружения; пусто — по умолчанию
    std::vector<BodyVis> bodies; // по номеру тела в сценарии
    float space = 1.0f;     // опора: размер колец Space × авто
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
};

// Списки меню сцен (dev-панель Scene): сцена — в одном из них или ни в одном (тогда — в разделе Old).
enum class SceneList { None, Planets, Math };

class Visuals
{
public:
    static Visuals& get();

    std::map<int, SceneVis> scenes; // ключ — номер сценария
    Tweaks tweaks;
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

private:
    Visuals();
    void fromJson (const juce::var&);
    int listsGen = 0;
};
} // namespace celestial
