#include "LabRenderer.h"

#include <backend/PixelBufferDescriptor.h>
#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/ToneMapper.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>

#include <cmath>
#include <cstring>

using namespace filament;
using namespace filament::math;

namespace {
constexpr int kMaxBodies = 8;
constexpr int kMaxSegments = 1024;

template <typename T>
backend::BufferDescriptor copyOut (const std::vector<T>& v)
{
    const size_t bytes = v.size() * sizeof (T);
    auto* mem = new uint8_t[bytes];
    std::memcpy (mem, v.data(), bytes);
    return backend::BufferDescriptor (mem, bytes, [] (void* p, size_t, void*) { delete[] static_cast<uint8_t*> (p); });
}

float toLinear (float c) { return c <= 0.04045f ? c / 12.92f : std::pow ((c + 0.055f) / 1.055f, 2.4f); }
float3 linearOf (juce::Colour c) { return { toLinear (c.getFloatRed()), toLinear (c.getFloatGreen()), toLinear (c.getFloatBlue()) }; }
float3 vec (const float* v) { return { v[0], v[1], v[2] }; }
constexpr float kDeg = juce::MathConstants<float>::pi / 180.0f;

// Ось серии штриха: наклон от Y вокруг Z на angle, потом поворот вокруг Y на yaw.
float3 hatchAxis (float angleDeg, float yawDeg)
{
    const float a = angleDeg * kDeg, y = yawDeg * kDeg;
    const float3 v { -std::sin (a), std::cos (a), 0 };
    return { v.x * std::cos (y), v.y, -v.x * std::sin (y) };
}

// Карта тона (серая, линейная — без sRGB): 0.5 — нейтрально, выше — светлее, ниже — темнее.
Texture* makeTexture (Engine& e, uint8_t* px, uint32_t w, uint32_t h)
{
    uint8_t levels = 1;
    for (uint32_t s = std::max (w, h); s > 1; s >>= 1) ++levels;
    auto* tex = Texture::Builder().width (w).height (h).levels (levels)
                    .format (Texture::InternalFormat::RGBA8)
                    .usage (Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE)
                    .sampler (Texture::Sampler::SAMPLER_2D).build (e);
    tex->setImage (e, 0, Texture::PixelBufferDescriptor (px, (size_t) w * h * 4, Texture::Format::RGBA, Texture::Type::UBYTE,
                                                         [] (void* p, size_t, void*) { delete[] static_cast<uint8_t*> (p); }));
    tex->generateMipmaps (e);
    return tex;
}

// Гравёрная карта тона из цветной текстуры. Земля: море — светлое ровное, суша — темнее
// (с рельефом), льды — белые. Остальные — яркость карты (sRGB, как видит глаз).
float engraveTone (int surface, float r, float g, float b)
{
    const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    if (surface != 0) return luma;
    const float mx = std::max ({ r, g, b }), mn = std::min ({ r, g, b });
    const float sat = mx > 1e-3f ? (mx - mn) / mx : 0.0f;
    if (luma > 0.62f && sat < 0.25f) return 0.9f;                       // лёд и снег
    if (b > r * 1.15f && b >= g * 0.9f && luma < 0.45f) return 0.62f;    // море
    return juce::jlimit (0.1f, 0.6f, 0.36f + 0.4f * (luma - 0.35f));     // суша
}

Texture* loadTexture (Engine& e, const juce::File& f, int surface, float& meanTone)
{
    auto img = juce::ImageFileFormat::loadFrom (f);
    if (! img.isValid()) return nullptr;
    img = img.convertedToFormat (juce::Image::ARGB);
    const auto w = (uint32_t) img.getWidth(), h = (uint32_t) img.getHeight();
    std::vector<float> tone ((size_t) w * h), tmp ((size_t) w * h);
    {
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        for (uint32_t y = 0; y < h; ++y)
        {
            const auto* src = bd.getLinePointer ((int) y);
            for (uint32_t x = 0; x < w; ++x, src += bd.pixelStride)
            {
                auto c = *reinterpret_cast<const juce::PixelARGB*> (src);
                c.unpremultiply();
                tone[(size_t) y * w + x] = engraveTone (surface, c.getRed() / 255.0f, c.getGreen() / 255.0f, c.getBlue() / 255.0f);
            }
        }
    }
    // размыть (2 прохода бокса): береговая изолиния — плавная, без ступенек пикселей
    const int r = (int) std::max (1u, w / 1024) * 2;
    for (int pass = 0; pass < 2; ++pass)
    {
        for (uint32_t y = 0; y < h; ++y) // по x — с переносом через шов
            for (uint32_t x = 0; x < w; ++x)
            {
                float acc = 0;
                for (int k = -r; k <= r; ++k) acc += tone[(size_t) y * w + (uint32_t) (((int) x + k + (int) w) % (int) w)];
                tmp[(size_t) y * w + x] = acc / (float) (2 * r + 1);
            }
        for (uint32_t y = 0; y < h; ++y) // по y — с упором в полюса
            for (uint32_t x = 0; x < w; ++x)
            {
                float acc = 0;
                for (int k = -r; k <= r; ++k) acc += tmp[(size_t) juce::jlimit (0, (int) h - 1, (int) y + k) * w + x];
                tone[(size_t) y * w + x] = acc / (float) (2 * r + 1);
            }
    }
    auto* px = new uint8_t[(size_t) w * h * 4];
    double sum = 0;
    for (size_t i = 0; i < (size_t) w * h; ++i)
    {
        const auto v = (uint8_t) juce::jlimit (0, 255, juce::roundToInt (tone[i] * 255.0f));
        px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = v; px[4 * i + 3] = 255;
        sum += tone[i];
    }
    meanTone = (float) (sum / ((double) w * h));
    return makeTexture (e, px, w, h);
}
// ── карта солнца: грануляция, пятна в поясах ±35°, светлые факелы вокруг пятен ──
float hashI (int x, int y, int z)
{
    uint32_t h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u + (uint32_t) z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float) ((h ^ (h >> 16)) & 0xffffff) / (float) 0xffffff;
}
float vnoise (float3 p)
{
    const float3 f = floor (p);
    const int x = (int) f.x, y = (int) f.y, z = (int) f.z;
    float3 t = p - f;
    t = t * t * (3.0f - 2.0f * t);
    auto lerp = [] (float a, float b, float k) { return a + (b - a) * k; };
    const float c00 = lerp (hashI (x, y, z), hashI (x + 1, y, z), t.x), c10 = lerp (hashI (x, y + 1, z), hashI (x + 1, y + 1, z), t.x);
    const float c01 = lerp (hashI (x, y, z + 1), hashI (x + 1, y, z + 1), t.x), c11 = lerp (hashI (x, y + 1, z + 1), hashI (x + 1, y + 1, z + 1), t.x);
    return lerp (lerp (c00, c10, t.y), lerp (c01, c11, t.y), t.z);
}
float fbm3 (float3 p, int oct)
{
    float s = 0, a = 0.5f, n = 0;
    for (int o = 0; o < oct; ++o) { s += a * vnoise (p); n += a; p = p * 2.03f + float3 { 17.1f, 3.7f, 9.2f }; a *= 0.5f; }
    return s / n;
}
Texture* makeSunMap (Engine& e, float& meanTone)
{
    const uint32_t w = 1024, h = 512;
    auto* px = new uint8_t[(size_t) w * h * 4];
    double sum = 0;
    for (uint32_t y = 0; y < h; ++y)
    {
        const float th = juce::MathConstants<float>::pi * ((float) y + 0.5f) / (float) h;
        for (uint32_t x = 0; x < w; ++x)
        {
            // та же параметризация, что у сферы: u = 1 − φ / 2π
            const float ph = juce::MathConstants<float>::twoPi * (1.0f - ((float) x + 0.5f) / (float) w);
            const float3 n { std::sin (th) * std::cos (ph), std::cos (th), std::sin (th) * std::sin (ph) };
            float t = 0.55f + (fbm3 (n * 14.0f, 3) - 0.5f) * 0.12f;                       // грануляция
            const float band = 1.0f - juce::jlimit (0.0f, 1.0f, (std::abs (n.y) - 0.15f) / 0.45f); // пояса пятен
            // мелкие круглые пятна: редкие пики шума в поясах
            const float sp = (0.65f * vnoise (n * 9.0f + float3 { 5, 1, 9 }) + 0.35f * vnoise (n * 19.0f + float3 { 2, 7, 3 })) * band;
            const float pen = juce::jlimit (0.0f, 1.0f, (sp - 0.68f) / 0.03f);           // полутень
            const float umb = juce::jlimit (0.0f, 1.0f, (sp - 0.73f) / 0.02f);           // тень пятна
            const float fac = juce::jlimit (0.0f, 1.0f, (sp - 0.6f) / 0.05f) * (1.0f - pen); // факелы вокруг
            t = t + fac * 0.12f - pen * 0.22f - umb * 0.18f;
            const auto v = (uint8_t) juce::jlimit (0, 255, juce::roundToInt (t * 255.0f));
            auto* d = px + ((size_t) y * w + x) * 4;
            d[0] = d[1] = d[2] = v; d[3] = 255;
            sum += t;
        }
    }
    meanTone = (float) (sum / ((double) w * h));
    return makeTexture (e, px, w, h);
}
} // namespace

struct LabRenderer::Impl
{
    Engine* engine = nullptr;
    SwapChain* swap = nullptr;
    Renderer* renderer = nullptr;
    Scene* scene = nullptr;
    View* view = nullptr;
    Camera* camera = nullptr;
    utils::Entity cameraEntity;
    Skybox* sky = nullptr;
    LinearToneMapper linearTm;
    ColorGrading* grading = nullptr;

    Material *engraveMat = nullptr, *inkMat = nullptr, *paperMat = nullptr;
    // лист бумаги: полноэкранный треугольник, рисуется первым
    utils::Entity paperEntity;
    VertexBuffer* paperVb = nullptr;
    IndexBuffer* paperIb = nullptr;
    MaterialInstance* paperMi = nullptr;
    VertexBuffer* sphereVb = nullptr;
    IndexBuffer* sphereIb = nullptr;
    uint32_t sphereCount = 0;
    Texture* surfaces[kNumSurfaces] {};
    float surfaceMid[kNumSurfaces] { 0.5f, 0.5f, 0.78f, 0.55f };
    TextureSampler repeatS { TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR,
                             TextureSampler::WrapMode::REPEAT };

    struct Slot { utils::Entity e; MaterialInstance* mi = nullptr; bool in = false; int surface = -1; };
    Slot slots[kMaxBodies];

    utils::Entity segEntity;
    VertexBuffer* segVb = nullptr;
    IndexBuffer* segIb = nullptr;
    MaterialInstance* segMi = nullptr;
    bool segIn = false;

    uint32_t width = 0, height = 0;
    std::vector<uint8_t> px;
    bool readDone = false;

    static juce::File matFile (const char* name) { return juce::File (LAB_MAT_OUT).getChildFile (juce::String (name) + ".filamat"); }

    Material* loadMat (const char* name)
    {
        juce::MemoryBlock mb;
        if (! matFile (name).loadFileAsData (mb) || mb.getSize() == 0) return nullptr;
        return Material::Builder().package (mb.getData(), mb.getSize()).build (*engine);
    }

    bool init()
    {
       #if JUCE_MAC
        engine = Engine::create (Engine::Backend::METAL);
       #else
        engine = Engine::create (std::getenv ("LAB_GL") != nullptr ? Engine::Backend::OPENGL : Engine::Backend::VULKAN);
       #endif
        if (engine == nullptr) return false;
        renderer = engine->createRenderer();
        renderer->setClearOptions ({ .clearColor = { 0, 0, 0, 1 }, .clear = true });
        scene = engine->createScene();
        view = engine->createView();
        auto& em = utils::EntityManager::get();
        cameraEntity = em.create();
        camera = engine->createCamera (cameraEntity);
        camera->setExposure (1.0f); // экспозиция 1: цвет из шейдера = цвет на экране
        view->setCamera (camera);
        view->setScene (scene);
        view->setPostProcessingEnabled (true); // нужен для MSAA и линейного тонмаппинга
        view->setAntiAliasing (View::AntiAliasing::NONE); // FXAA мылит штрих
        view->setMultiSampleAntiAliasingOptions ({ .enabled = true, .sampleCount = 4 });
        view->setBloomOptions ({ .enabled = false });
        view->setDithering (View::Dithering::NONE);
        view->setShadowingEnabled (false);
        grading = ColorGrading::Builder().toneMapper (&linearTm).build (*engine);
        view->setColorGrading (grading);

        engraveMat = loadMat ("engrave");
        inkMat = loadMat ("ink");
        paperMat = loadMat ("paper");
        if (engraveMat == nullptr || inkMat == nullptr || paperMat == nullptr) return false;


        {
            const std::vector<float3> tri { { -1, -1, 0 }, { 3, -1, 0 }, { -1, 3, 0 } };
            const std::vector<uint16_t> tidx { 0, 1, 2 };
            paperVb = VertexBuffer::Builder().vertexCount (3).bufferCount (1)
                          .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3).build (*engine);
            paperVb->setBufferAt (*engine, 0, copyOut (tri));
            paperIb = IndexBuffer::Builder().indexCount (3).bufferType (IndexBuffer::IndexType::USHORT).build (*engine);
            paperIb->setBuffer (*engine, copyOut (tidx));
            paperMi = paperMat->createInstance();
            paperEntity = em.create();
            RenderableManager::Builder (1).boundingBox ({ { -1, -1, -1 }, { 1, 1, 1 } }).material (0, paperMi)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, paperVb, paperIb, 0, 3)
                .culling (false).priority (0).castShadows (false).receiveShadows (false).build (*engine, paperEntity);
            scene->addEntity (paperEntity);
        }

        buildSphere (96);
        const juce::File assets (LAB_ASSETS);
        surfaces[Earth] = loadTexture (*engine, assets.getChildFile ("earth.jpg"), Earth, surfaceMid[Earth]);
        surfaces[Moon] = loadTexture (*engine, assets.getChildFile ("moon.jpg"), Moon, surfaceMid[Moon]);
        {
            float mid = 0.55f;
            surfaces[Sun] = makeSunMap (*engine, mid);
            surfaceMid[Sun] = mid;
        }
        surfaces[Metal] = makeTexture (*engine, new uint8_t[4] { 200, 200, 200, 255 }, 1, 1);
        for (auto*& t : surfaces)
            if (t == nullptr) t = makeTexture (*engine, new uint8_t[4] { 160, 160, 160, 255 }, 1, 1);

        for (auto& s : slots)
        {
            s.e = em.create();
            s.mi = engraveMat->createInstance();
            RenderableManager::Builder (1).boundingBox ({ { -1, -1, -1 }, { 1, 1, 1 } }).material (0, s.mi)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, sphereVb, sphereIb, 0, sphereCount)
                .castShadows (false).receiveShadows (false).build (*engine, s.e);
        }

        // чернильные линии: ленты к камере, 4 вершины на отрезок
        segVb = VertexBuffer::Builder().vertexCount (kMaxSegments * 4).bufferCount (1)
                    .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3).build (*engine);
        std::vector<uint32_t> idx;
        for (uint32_t k = 0; k < (uint32_t) kMaxSegments; ++k)
            idx.insert (idx.end(), { 4 * k, 4 * k + 1, 4 * k + 2, 4 * k + 1, 4 * k + 3, 4 * k + 2 });
        segIb = IndexBuffer::Builder().indexCount ((uint32_t) idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (*engine);
        segIb->setBuffer (*engine, copyOut (idx));
        segMi = inkMat->createInstance();
        segEntity = em.create();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, segMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, segVb, segIb, 0, 6)
            .castShadows (false).receiveShadows (false).build (*engine, segEntity);
        return true;
    }

    void buildSphere (int seg)
    {
        std::vector<float3> pos;
        std::vector<float2> uv;
        std::vector<uint32_t> idx;
        for (int y = 0; y <= seg; ++y)
            for (int x = 0; x <= seg; ++x)
            {
                const float th = juce::MathConstants<float>::pi * (float) y / (float) seg;
                const float ph = juce::MathConstants<float>::twoPi * (float) x / (float) seg;
                pos.push_back ({ std::sin (th) * std::cos (ph), std::cos (th), std::sin (th) * std::sin (ph) });
                uv.push_back ({ 1.0f - (float) x / (float) seg, (float) y / (float) seg });
            }
        for (int y = 0; y < seg; ++y)
            for (int x = 0; x < seg; ++x)
            {
                const uint32_t a = (uint32_t) (y * (seg + 1) + x), b = a + (uint32_t) seg + 1;
                idx.insert (idx.end(), { a, a + 1, b, a + 1, b + 1, b });
            }
        sphereVb = VertexBuffer::Builder().vertexCount ((uint32_t) pos.size()).bufferCount (2)
                       .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                       .attribute (VertexAttribute::UV0, 1, VertexBuffer::AttributeType::FLOAT2).build (*engine);
        sphereVb->setBufferAt (*engine, 0, copyOut (pos));
        sphereVb->setBufferAt (*engine, 1, copyOut (uv));
        sphereIb = IndexBuffer::Builder().indexCount ((uint32_t) idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (*engine);
        sphereIb->setBuffer (*engine, copyOut (idx));
        sphereCount = (uint32_t) idx.size();
    }

    bool reload (juce::String& error)
    {
        auto* e2 = loadMat ("engrave");
        auto* i2 = loadMat ("ink");
        auto* p2 = loadMat ("paper");
        if (e2 == nullptr || i2 == nullptr || p2 == nullptr)
        {
            if (e2) engine->destroy (e2);
            if (i2) engine->destroy (i2);
            if (p2) engine->destroy (p2);
            error = "material load failed";
            return false;
        }
        engine->flushAndWait();
        auto& rm = engine->getRenderableManager();
        for (auto& s : slots)
        {
            auto* old = s.mi;
            s.mi = e2->createInstance();
            s.surface = -1; // текстуру — заново
            rm.setMaterialInstanceAt (rm.getInstance (s.e), 0, s.mi);
            engine->destroy (old);
        }
        {
            auto* old = segMi;
            segMi = i2->createInstance();
            rm.setMaterialInstanceAt (rm.getInstance (segEntity), 0, segMi);
            engine->destroy (old);
        }
        {
            auto* old = paperMi;
            paperMi = p2->createInstance();
            rm.setMaterialInstanceAt (rm.getInstance (paperEntity), 0, paperMi);
            engine->destroy (old);
        }
        engine->destroy (engraveMat);
        engine->destroy (inkMat);
        engine->destroy (paperMat);
        engraveMat = e2;
        inkMat = i2;
        paperMat = p2;
        return true;
    }

    void destroy()
    {
        if (engine == nullptr) return;
        engine->flushAndWait();
        auto& em = utils::EntityManager::get();
        for (auto& s : slots) { engine->destroy (s.e); em.destroy (s.e); if (s.mi) engine->destroy (s.mi); }
        engine->destroy (segEntity); em.destroy (segEntity);
        engine->destroy (paperEntity); em.destroy (paperEntity);
        if (paperMi) engine->destroy (paperMi);
        if (paperVb) engine->destroy (paperVb);
        if (paperIb) engine->destroy (paperIb);
        if (paperMat) engine->destroy (paperMat);

        if (segMi) engine->destroy (segMi);
        if (segVb) engine->destroy (segVb);
        if (segIb) engine->destroy (segIb);
        if (sphereVb) engine->destroy (sphereVb);
        if (sphereIb) engine->destroy (sphereIb);
        for (auto* t : surfaces) if (t) engine->destroy (t);
        if (engraveMat) engine->destroy (engraveMat);
        if (inkMat) engine->destroy (inkMat);
        if (scene) scene->setSkybox (nullptr);
        if (sky) engine->destroy (sky);
        if (grading) engine->destroy (grading);
        if (swap) engine->destroy (swap);
        if (camera) engine->destroyCameraComponent (cameraEntity);
        em.destroy (cameraEntity);
        if (view) engine->destroy (view);
        if (scene) engine->destroy (scene);
        if (renderer) engine->destroy (renderer);
        Engine::destroy (&engine);
    }

    void ensureSize (uint32_t w, uint32_t h)
    {
        if (swap != nullptr && w == width && h == height) return;
        if (swap != nullptr) { engine->flushAndWait(); engine->destroy (swap); }
        swap = engine->createSwapChain (w, h, SwapChain::CONFIG_READABLE);
        width = w; height = h;
        view->setViewport ({ 0, 0, w, h });
    }

    void show (utils::Entity e, bool& in, bool want)
    {
        if (want && ! in) scene->addEntity (e);
        if (! want && in) scene->remove (e);
        in = want;
    }
};

LabRenderer::LabRenderer() : impl (std::make_unique<Impl>())
{
    if (! impl->init()) { impl->destroy(); impl.reset(); }
}

LabRenderer::~LabRenderer() { if (impl) impl->destroy(); }

juce::String LabRenderer::backendName() const
{
    if (! impl) return "none";
    switch (impl->engine->getBackend())
    {
        case Engine::Backend::VULKAN: return "Vulkan";
        case Engine::Backend::METAL:  return "Metal";
        default:                      return "OpenGL";
    }
}

bool LabRenderer::reloadMaterials (juce::String& error)
{
    if (! impl) { error = "no engine"; return false; }
    return impl->reload (error);
}

bool LabRenderer::render (const Frame& f, const EngraveLook& L, juce::Image& frame)
{
    if (! impl || ! frame.isValid()) return false;
    auto& d = *impl;
    const auto w = (uint32_t) frame.getWidth(), h = (uint32_t) frame.getHeight();
    d.ensureSize (w, h);

    const float3 paper = linearOf (juce::Colour::fromHSV (L.paperH, L.paperS, L.paperV, 1.0f));
    const float3 ink = linearOf (juce::Colour::fromHSV (L.inkH, L.inkS, L.inkV, 1.0f));
    // кипение: номер рисунка и кадр зерна — ступеньками по реальному времени
    const float drawing = L.boilFps > 0.01f ? (float) std::floor (f.clock * L.boilFps) : 0.0f;
    const float grainSeed = L.grainFps > 0.01f ? (float) std::floor (f.clock * L.grainFps) : 0.0f;
    auto hashf = [] (float x) { const float v = std::sin (x * 12.9898f + 78.233f) * 43758.5453f; return v - std::floor (v); };
    const float angleJ = (hashf (drawing) - 0.5f) * 2.0f * L.angleJitter;
    const float spacingJ = 1.0f + (hashf (drawing + 17.0f) - 0.5f) * 2.0f * L.spacingJitter;
    auto setPaper = [&] (MaterialInstance* m)
    {
        m->setParameter ("paper", paper);
        m->setParameter ("pxScale", f.pxScale);
        m->setParameter ("grain", L.grain);
        m->setParameter ("grainPx", L.grainPx);
        m->setParameter ("grainSeed", grainSeed);
        m->setParameter ("fibers", L.fibers);
        m->setParameter ("stains", L.stains);
        m->setParameter ("stainScale", L.stainScale);
    };
    setPaper (d.paperMi);

    // камера
    const float3 eye = vec (f.eye);
    d.camera->lookAt (double3 (eye), double3 (vec (f.target)), double3 (vec (f.up)));
    d.camera->setProjection (f.fovDeg, (double) w / (double) h, 0.05, 1000.0, Camera::Fov::VERTICAL);
    const float focalPx = 0.5f * (float) h / std::tan (0.5f * f.fovDeg * kDeg);

    const float3 sunPos = vec (f.sunPos);

    auto& tm = d.engine->getTransformManager();
    for (int i = 0; i < kMaxBodies; ++i)
    {
        auto& s = d.slots[i];
        if (i >= (int) f.bodies.size()) { d.show (s.e, s.in, false); continue; }
        const auto& b = f.bodies[(size_t) i];
        auto* mi = s.mi;
        if (s.surface != b.surface)
        {
            mi->setParameter ("map", d.surfaces[juce::jlimit (0, (int) kNumSurfaces - 1, b.surface)], d.repeatS);
            s.surface = b.surface;
        }
        const float3 pos = vec (b.pos);
        const float dist = std::max (1e-3f, length (pos - eye));
        // свет — точечный, от солнца: у каждого тела своё направление
        const float3 toSun = sunPos - pos;
        const float3 sunDir = length (toSun) > 1e-4f ? normalize (toSun) : float3 { 0, 1, 0 };
        mi->setParameter ("spin", b.spin);
        mi->setParameter ("sunDir", sunDir);
        mi->setParameter ("radiusPx", b.radius * focalPx / dist);
        mi->setParameter ("spacingPx", L.spacingPx * spacingJ);
        mi->setParameter ("slice", L.slice);
        // Оси серий формы — в плоскости экрана (перпендикулярно взгляду на тело): полюса срезов
        // лежат на краю силуэта и не видны ни с какого ракурса (иначе — «мишени» кругами).
        // A — направление на солнце, как его видно на экране; B и C — повёрнуты от A на угол в плоскости экрана.
        // curve — чуть наклонить к настоящему направлению на солнце: линии гнутся по форме шара.
        {
            const float3 vdir = normalize (eye - pos);
            auto onScreen = [&] (float3 x) { return x - vdir * dot (x, vdir); };
            float3 a = b.selfLit ? onScreen (float3 { 0, 1, 0 }) : onScreen (sunDir);
            if (length (a) < 0.05f) a = onScreen (float3 { 0, 1, 0 }); // солнце прямо за спиной или за телом
            if (length (a) < 0.05f) a = onScreen (float3 { 1, 0, 0 });
            a = normalize (a);
            {   // рисунок от рисунка — серии чуть повёрнуты, как будто заштриховано заново
                const float3 pp = cross (vdir, a);
                a = normalize (a * std::cos (angleJ * kDeg) + pp * std::sin (angleJ * kDeg));
            }
            const float3 perp = cross (vdir, a); // второй базисный вектор плоскости экрана
            auto turned = [&] (float deg) { return a * std::cos (deg * kDeg) + perp * std::sin (deg * kDeg); };
            const float3 aCurved = normalize (a * (1.0f - L.curve) + sunDir * L.curve);
            // звезда: ось A — на камеру, срезы — круги вокруг центра диска (центр чистый, полюс не виден)
            mi->setParameter ("axisA", b.selfLit ? vdir : (length (aCurved) > 1e-4f ? aCurved : a));
            mi->setParameter ("axisB", turned (L.angleB));
            mi->setParameter ("axisC", turned (L.angleC));
        }
        // тёмные места карты — по параллелям планеты (полюса — её полюса, как на глобусе)
        mi->setParameter ("axisMap", hatchAxis (L.angleA, L.axesYaw));
        mi->setParameter ("darkest", L.darkest);
        mi->setParameter ("startABC", float3 { L.startA, L.startB, L.startC });
        mi->setParameter ("lineGain", L.lineGain);
        mi->setParameter ("wrap", L.wrap);
        mi->setParameter ("ambient", L.ambient);
        const float mapSign = b.surface == Earth ? L.planetMap : b.surface == Moon ? L.moonMap : b.surface == Sun ? L.spots : 0.0f;
        mi->setParameter ("texAmount", L.texAmount * mapSign);
        mi->setParameter ("selfLit", b.selfLit ? 1.0f : 0.0f);
        mi->setParameter ("limbPow", L.limbPow);
        mi->setParameter ("starNoise", L.starNoise);
        mi->setParameter ("starNoiseScale", L.starNoiseScale);
        {   // время кипения — ступеньками по рисункам (рука), но смещение за шаг маленькое
            const double tq = L.boilFps > 0.01f ? std::floor (f.clock * L.boilFps) / L.boilFps : f.clock;
            mi->setParameter ("starTime", (float) std::fmod (tq * L.starNoiseSpeed, 1000.0));
        }
        mi->setParameter ("toneGamma", L.toneGamma);
        mi->setParameter ("texContrast", L.texContrast);
        mi->setParameter ("texMid", d.surfaceMid[juce::jlimit (0, (int) kNumSurfaces - 1, b.surface)]);
        mi->setParameter ("levels", L.levels);
        mi->setParameter ("quantize", L.quantize);
        mi->setParameter ("contourLevel", b.surface == Sun ? L.spotLevel : L.contourLevel);
        mi->setParameter ("contourPx", b.surface == Earth || b.surface == Sun ? L.contourPx : 0.0f);
        mi->setParameter ("outlinePx", L.outlinePx);
        mi->setParameter ("washTone", L.washTone);
        mi->setParameter ("tint", linearOf (b.tint));
        mi->setParameter ("tintAmount", b.selfLit ? L.sunTint : L.tintAmount);
        mi->setParameter ("paper", paper);
        mi->setParameter ("ink", ink);
        mi->setParameter ("inkOpacity", L.inkOpacity);
        mi->setParameter ("drawing", drawing + (float) i * 101.0f);
        mi->setParameter ("boil", L.boil);
        mi->setParameter ("wobble", L.wobble);
        mi->setParameter ("wobbleScale", L.wobbleScale);
        mi->setParameter ("pressure", L.pressure);
        mi->setParameter ("breaks", L.breaks);
        mi->setParameter ("lineJitter", L.lineJitter);
        mi->setParameter ("inkGrain", L.inkGrain);
        mi->setParameter ("ragged", L.ragged);
        mi->setParameter ("termWobble", L.termWobble);
        mi->setParameter ("warp", L.warp);
        mi->setParameter ("lineWobble", L.lineWobble);
        mi->setParameter ("dash", L.dash);
        mi->setParameter ("dashLenPx", L.dashLenPx * f.pxScale);
        mi->setParameter ("coastWobble", L.coastWobble);
        mi->setParameter ("contourBreaks", L.contourBreaks);
        setPaper (mi);
        tm.setTransform (tm.getInstance (s.e), mat4f::translation (pos) * mat4f::scaling (float3 { b.radius }));
        d.show (s.e, s.in, true);
    }


    // чернильные отрезки: лента шириной widthPx, развёрнута к камере
    const int nSeg = std::min ((int) f.segments.size(), kMaxSegments);
    if (nSeg > 0)
    {
        auto* p = new float3[(size_t) kMaxSegments * 4] {};
        for (int k = 0; k < nSeg; ++k)
        {
            const auto& sg = f.segments[(size_t) k];
            const float3 a = vec (sg.a), b = vec (sg.b);
            float3 dir = b - a;
            const float len = length (dir);
            dir = len > 1e-6f ? dir / len : float3 { 1, 0, 0 };
            auto halfAt = [&] (float3 q) { return 0.5f * sg.widthPx * length (q - eye) / focalPx; };
            auto side = [&] (float3 q)
            {
                float3 sd = cross (dir, q - eye);
                const float l = length (sd);
                return l > 1e-6f ? sd / l : float3 { 0, 1, 0 };
            };
            p[4 * k + 0] = a - side (a) * halfAt (a);
            p[4 * k + 1] = a + side (a) * halfAt (a);
            p[4 * k + 2] = b - side (b) * halfAt (b);
            p[4 * k + 3] = b + side (b) * halfAt (b);
        }
        d.segVb->setBufferAt (*d.engine, 0, backend::BufferDescriptor (p, (size_t) kMaxSegments * 4 * sizeof (float3),
            [] (void* q, size_t, void*) { delete[] static_cast<float3*> (q); }));
        auto& rm = d.engine->getRenderableManager();
        rm.setGeometryAt (rm.getInstance (d.segEntity), 0, RenderableManager::PrimitiveType::TRIANGLES, d.segVb, d.segIb,
                          0, (size_t) nSeg * 6);
        d.segMi->setParameter ("ink", ink);
    }
    d.show (d.segEntity, d.segIn, nSeg > 0);

    // кадр и синхронный забор пикселей
    if (! d.renderer->beginFrame (d.swap)) return false;
    d.renderer->render (d.view);
    d.px.resize ((size_t) w * h * 4);
    d.readDone = false;
    d.renderer->readPixels (0, 0, w, h, backend::PixelBufferDescriptor (d.px.data(), d.px.size(),
        backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
        [] (void*, size_t, void* user) { *static_cast<bool*> (user) = true; }, &d.readDone));
    d.renderer->endFrame();
    for (int k = 0; k < 50 && ! d.readDone; ++k)
    {
        d.engine->flushAndWait();
        d.engine->pumpMessageQueues();
    }
    if (! d.readDone) return false;

    juce::Image::BitmapData bd (frame, juce::Image::BitmapData::writeOnly);
    const bool rgb = bd.pixelFormat == juce::Image::RGB;
    const int ir = rgb ? juce::PixelRGB::indexR : juce::PixelARGB::indexR;
    const int ig = rgb ? juce::PixelRGB::indexG : juce::PixelARGB::indexG;
    const int ib = rgb ? juce::PixelRGB::indexB : juce::PixelARGB::indexB;
    for (uint32_t y = 0; y < h; ++y)
    {
        const uint8_t* src = d.px.data() + (size_t) y * w * 4;
        auto* dst = bd.getLinePointer ((int) y);
        for (uint32_t x = 0; x < w; ++x, src += 4, dst += bd.pixelStride)
        {
            dst[ir] = src[0]; dst[ig] = src[1]; dst[ib] = src[2];
            if (! rgb) dst[juce::PixelARGB::indexA] = 255;
        }
    }
    return true;
}
