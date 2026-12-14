#pragma once

// 3Body MIDI, ветка test_3d: 3D-сцена на Filament (PBR, тени, bloom), рендер вне экрана.
// Кадр рисуется в headless swap chain (Vulkan — без X и Wayland, безопасно внутри DAW) и
// забирается в juce::Image асинхронно; поверх SceneView рисует подписи, как в 2D.
// Заголовки Filament сюда не попадают (pimpl), SceneView собирается и без Filament.
//
// Камера — та же, что у 2D (SceneView::project). 2D-камера левосторонняя (как в Babylon),
// Filament — правосторонний: Filament получает мир, отражённый по X (тела, кольца, свет,
// камеру), и кадр совпадает с 2D-проекцией пиксель в пиксель.
//
// Сцена:
//   звёзды  — светятся сами (текстура Солнца × цвет тела) и освещают остальное;
//   планеты — гиганты (7 типов: Юпитер, Сатурн и Уран с кольцами, Нептун…), тени и затмения;
//   спутники — извлекатели: каменные планеты и луны (свои 13 типов);
//   кольца нот — ленты постоянной толщины в пикселях, светятся и прячутся за планетами;
//   небо — Млечный Путь; без своих звёзд — далёкое солнце, его диск виден на небе.
//
// Все вызовы — из одного потока (message thread), движок живёт, пока жива сцена.

#include <JuceHeader.h>
#include <array>
#include <memory>

class Scene3D
{
public:
    Scene3D();
    ~Scene3D();

    bool ok() const;              // движок поднялся; иначе — рисовать 2D
    juce::String backendName() const;

    struct Camera
    {
        float eye[3], target[3], up[3];
        float focal = 1, cx = 0, cy = 0; // в пикселях кадра
    };

    enum class Kind : std::uint8_t { Star, Planet };

    // 20 типов: 7 гигантов (носители) и 13 каменных планет и спутников (извлекатели).
    // Текстуры — Solar System Scope (CC BY 4.0) или сгенерированные шумом (Gen*).
    enum Look : int
    {
        Jupiter = 0, Saturn, Neptune, Uranus, GenHotJupiter, GenIceGiant, GenToxic,           // гиганты
        Earth, Mars, Moon, Venus, Mercury, Ceres, Eris, Haumea, Makemake,                      // каменные
        GenLava, GenOcean, GenDesert, GenIce,
        kNumLooks
    };
    static constexpr int kNumGiants = 7, kFirstRocky = Earth, kNumRocky = kNumLooks - Earth;

    struct Body
    {
        float pos[3] {};
        float radius = 1;                     // видимый радиус
        float colour[3] { 1, 1, 1 };          // sRGB
        Kind kind = Kind::Planet;
        int look = Jupiter;                   // планета: какая текстура
        // библиотека Celestial (ui3d/Celestial.h): номер ассета в Library::assets; −1 — прежний вид (look)
        int asset = -1;
        float spin = 1;                       // множитель скорости вращения
        float rockAngle = 0;                  // группа камней: фаза их кружения друг вокруг друга, рад
        bool drift = false;                   // корабль: не по ходу, а в одном положении с медленным вращением
        float atmo = 1;                       // планета: атмосфера × общие настройки (0 — без атмосферы)
        float selfIllum = 0;                  // планета: собственное свечение поверхности
        float dir[3] { 0, 0, 0 };             // куда летит (корабль — носом по ходу); 0 — не знаем
        // корабль: пройденный путь (след), от новых точек к старым, мир без отражения
        const std::array<float, 3>* trail = nullptr;
        int trailCount = 0;
    };

    // Кольцо ноты (как в эталонной сцене Celestial): оболочка — круг лицом к камере — и плоское кольцо того же радиуса.
    struct Ring
    {
        float centre[3] {};
        float radius = 1;
        float tint[3] { 1, 1, 1 };            // цвет (линейный)
        float shellK = 1, ringK = 1;          // яркость оболочки и кольца
        float seed = 0;                       // фаза бегущего блика
        float width = 1;                      // толщина ленты ×
        float spin = 0;                       // вращение рисунка кольца, рад/с
        bool disc = false;                    // не кольцо, а диск дымки от центра до radius (ringK — плотность)
        float inner = -1;                     // ≥ 0 — ровная полоса-заливка от inner до radius (ringK — плотность)
    };

    struct Frame
    {
        Camera camera;
        const Body* bodies = nullptr;
        int bodyCount = 0;
        const Ring* rings = nullptr;
        int ringCount = 0;
        bool distantSun = true;               // своих звёзд нет — светит далёкое солнце
        float sunDir[3] { 0.5f, 0.1f, 0.85f }; // куда светит далёкое солнце (его диск — в обратной стороне)
        double time = 0;                      // секунды — вращение планет
        int env = -1;                         // окружение библиотеки (Library::envs); −1 — прежнее небо (Млечный Путь)
        float pxScale = 1;                    // пикселей кадра на логический пиксель (толщина колец)
        float skyYaw = 0, skyPitch = 0, skyBrightness = 1.5f; // небо сцены (градусы; яркость туманности)
    };

    // Облик звезды и пост-обработки: значения по умолчанию (подобраны в dev-панели) — для DAW; в Standalone их крутит dev-панель
    // (DevStarWindow). Один на процесс: все сцены рисуются с ним.
    struct StarLook
    {
        // звезда
        float glow = 4.708f, tint = 0.65f, uvScale = 1.305f, spin = 0.05f;
        // её свет
        float lightMul = 0.7615f, dayLux = 184360.0f;
        // корона
        float coronaSize = 1.2392f, coronaGlow = 1.8f, halo = 0.0f;
        float tongueLen = 0.8137f, tongueFreq = 28.68f, tongueDetail = 118.96f, tongueSharp = 1.0f, tongueSpeed = 1.0f;
        // анимация пламени
        float flow = 0.6f, flare = 0.8f, flareRate = 0.15f, sectors = 9.0f, turbulence = 0.5f;
        // пост-обработка
        float bloom = 0.3f, bloomLevels = 6.0f, iso = 100.0f;
        bool bloomThreshold = true, lensFlare = false;
    };
    static StarLook& look();

    // Нарисовать кадр размером frame (RGB) — заменяет его содержимое.
    bool render (const Frame&, juce::Image& frame);

    double lastMs() const { return lastRenderMs; }

    // Счётчики за последнюю секунду: сколько кадров ушло на видеокарту, сколько новых пришло обратно,
    // сколько раз видеокарта не взяла кадр (занята), сколько раз ждали её на месте.
    struct Stats { int submitted = 0, shown = 0, skipped = 0, waited = 0; double renderMs = 0, copyMs = 0; };
    Stats stats() const { return lastStats; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    double lastRenderMs = 0;
    Stats acc, lastStats;
    double statsStart = 0;
    std::uint64_t lastShownSeq = 0;
};
