#include "Scene3D.h"

#include <backend/PixelBufferDescriptor.h>
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <filament-iblprefilter/IBLPrefilterContext.h>
#include <geometry/SurfaceOrientation.h>
#include <utils/EntityManager.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "Scene3DData.h"

using namespace filament;
using namespace filament::math;

namespace {
constexpr int kMaxSlots = 32;
constexpr int kMaxStarLights = 4;
constexpr int kRingSegments = 128;
constexpr int kMaxRings = 640;
constexpr uint32_t kRingVerts = (uint32_t) kMaxRings * (kRingSegments + 1) * 2;

// Мир Filament — отражение по X (см. Scene3D.h).
float3 mirror (const float* v) { return { -v[0], v[1], v[2] }; }
double3 mirrorD (const float* v) { return { -v[0], v[1], v[2] }; }

template <typename T>
backend::BufferDescriptor copyOut (const std::vector<T>& v)
{
    const size_t bytes = v.size() * sizeof (T);
    auto* mem = new uint8_t[bytes];
    std::memcpy (mem, v.data(), bytes);
    return backend::BufferDescriptor (mem, bytes, [] (void* p, size_t, void*) { delete[] static_cast<uint8_t*> (p); });
}

// Сетка: позиции, нормали (→ кватернионы ориентации) и, если надо, UV.
struct MeshData
{
    std::vector<float3> pos, nrm;
    std::vector<float2> uv;
    std::vector<uint32_t> idx;
};

struct Mesh
{
    VertexBuffer* vb = nullptr;
    IndexBuffer* ib = nullptr;
    uint32_t count = 0;
    Box box;

    void build (Engine& e, const MeshData& m)
    {
        std::vector<short4> tangents (m.pos.size());
        auto* so = geometry::SurfaceOrientation::Builder().vertexCount (m.pos.size()).normals (m.nrm.data()).build();
        so->getQuats (tangents.data(), tangents.size());
        delete so;
        const bool hasUv = ! m.uv.empty();
        auto b = VertexBuffer::Builder();
        b.vertexCount ((uint32_t) m.pos.size()).bufferCount (hasUv ? 3 : 2)
            .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
            .attribute (VertexAttribute::TANGENTS, 1, VertexBuffer::AttributeType::SHORT4)
            .normalized (VertexAttribute::TANGENTS);
        if (hasUv) b.attribute (VertexAttribute::UV0, 2, VertexBuffer::AttributeType::FLOAT2);
        vb = b.build (e);
        vb->setBufferAt (e, 0, copyOut (m.pos));
        vb->setBufferAt (e, 1, copyOut (tangents));
        if (hasUv) vb->setBufferAt (e, 2, copyOut (m.uv));
        ib = IndexBuffer::Builder().indexCount ((uint32_t) m.idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (e);
        ib->setBuffer (e, copyOut (m.idx));
        count = (uint32_t) m.idx.size();
        float3 lo { 1e30f }, hi { -1e30f };
        for (const auto& p : m.pos) { lo = min (lo, p); hi = max (hi, p); }
        box = Box().set (lo, hi);
    }
    void destroy (Engine& e) { if (vb) e.destroy (vb); if (ib) e.destroy (ib); vb = nullptr; ib = nullptr; }
};

MeshData sphere (int seg)
{
    MeshData m;
    for (int y = 0; y <= seg; ++y)
        for (int x = 0; x <= seg; ++x)
        {
            const float th = juce::MathConstants<float>::pi * (float) y / (float) seg;
            const float ph = juce::MathConstants<float>::twoPi * (float) x / (float) seg;
            const float3 n { std::sin (th) * std::cos (ph), std::cos (th), std::sin (th) * std::sin (ph) };
            m.pos.push_back (n);
            m.nrm.push_back (n);
            m.uv.push_back ({ 1.0f - (float) x / (float) seg, (float) y / (float) seg });
        }
    for (int y = 0; y < seg; ++y)
        for (int x = 0; x < seg; ++x)
        {
            const uint32_t a = (uint32_t) (y * (seg + 1) + x), b = a + (uint32_t) seg + 1;
            m.idx.insert (m.idx.end(), { a, a + 1, b, a + 1, b + 1, b });
        }
    return m;
}

// Плоскость 2×2 в XY, лицом к +Z, UV 0…1 — корона звезды (поворачивается к камере).
MeshData quad()
{
    MeshData m;
    const float3 n { 0, 0, 1 };
    m.pos = { { -1, -1, 0 }, { 1, -1, 0 }, { 1, 1, 0 }, { -1, 1, 0 } };
    m.nrm = { n, n, n, n };
    m.uv = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    m.idx = { 0, 1, 2, 0, 2, 3 };
    return m;
}

// Кольца Сатурна: плоское кольцо в XZ, u — по радиусу (текстура — полоса от внутреннего края к внешнему).
MeshData annulus (float inner, float outer, int seg)
{
    MeshData m;
    for (int k = 0; k <= seg; ++k)
    {
        const float a = juce::MathConstants<float>::twoPi * (float) k / (float) seg;
        const float c = std::cos (a), s = std::sin (a);
        m.pos.push_back ({ inner * c, 0, inner * s }); m.nrm.push_back ({ 0, 1, 0 }); m.uv.push_back ({ 0.0f, 0.5f });
        m.pos.push_back ({ outer * c, 0, outer * s }); m.nrm.push_back ({ 0, 1, 0 }); m.uv.push_back ({ 1.0f, 0.5f });
    }
    for (uint32_t k = 0; k < (uint32_t) seg; ++k)
    {
        const uint32_t a = 2 * k;
        m.idx.insert (m.idx.end(), { a, a + 2, a + 1, a + 1, a + 2, a + 3 });
    }
    return m;
}

// RGBA8 (владение px — у текстуры) → текстура с мип-уровнями.
Texture* makeTexture (Engine& e, uint8_t* px, uint32_t w, uint32_t h, bool srgb)
{
    uint8_t levels = 1;
    for (uint32_t s = std::max (w, h); s > 1; s >>= 1) ++levels;
    auto* tex = Texture::Builder().width (w).height (h).levels (levels)
                    .format (srgb ? Texture::InternalFormat::SRGB8_A8 : Texture::InternalFormat::RGBA8)
                    .usage (Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE)
                    .sampler (Texture::Sampler::SAMPLER_2D).build (e);
    tex->setImage (e, 0, Texture::PixelBufferDescriptor (px, (size_t) w * h * 4, Texture::Format::RGBA, Texture::Type::UBYTE,
                                                         [] (void* p, size_t, void*) { delete[] static_cast<uint8_t*> (p); }));
    tex->generateMipmaps (e);
    return tex;
}

// Картинка (JPG/PNG из ресурсов) → текстура RGBA8 с мип-уровнями.
Texture* loadTexture (Engine& e, const void* data, int size, bool srgb)
{
    auto img = juce::ImageFileFormat::loadFrom (data, (size_t) size);
    if (! img.isValid()) return nullptr;
    img = img.convertedToFormat (juce::Image::ARGB);
    const auto w = (uint32_t) img.getWidth(), h = (uint32_t) img.getHeight();
    auto* px = new uint8_t[(size_t) w * h * 4];
    {
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        for (uint32_t y = 0; y < h; ++y)
        {
            const auto* src = bd.getLinePointer ((int) y);
            auto* d = px + (size_t) y * w * 4;
            for (uint32_t x = 0; x < w; ++x, src += bd.pixelStride, d += 4)
            {
                auto c = *reinterpret_cast<const juce::PixelARGB*> (src);
                c.unpremultiply();
                d[0] = c.getRed(); d[1] = c.getGreen(); d[2] = c.getBlue(); d[3] = c.getAlpha();
            }
        }
    }
    return makeTexture (e, px, w, h, srgb);
}

// ── сгенерированные планеты: шум на сфере (без шва), раскраска по рецепту ──
float hash3 (int x, int y, int z)
{
    uint32_t h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u + (uint32_t) z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float) ((h ^ (h >> 16)) & 0xffffff) / (float) 0xffffff;
}

float valueNoise (float3 p)
{
    const float3 f = floor (p);
    const int x = (int) f.x, y = (int) f.y, z = (int) f.z;
    float3 t = p - f;
    t = t * t * (3.0f - 2.0f * t);
    auto lerp = [] (float a, float b, float k) { return a + (b - a) * k; };
    const float c00 = lerp (hash3 (x, y, z), hash3 (x + 1, y, z), t.x), c10 = lerp (hash3 (x, y + 1, z), hash3 (x + 1, y + 1, z), t.x);
    const float c01 = lerp (hash3 (x, y, z + 1), hash3 (x + 1, y, z + 1), t.x), c11 = lerp (hash3 (x, y + 1, z + 1), hash3 (x + 1, y + 1, z + 1), t.x);
    return lerp (lerp (c00, c10, t.y), lerp (c01, c11, t.y), t.z);
}

float fbm (float3 p, int octaves = 5)
{
    float sum = 0, amp = 0.5f, norm = 0;
    for (int o = 0; o < octaves; ++o) { sum += amp * valueNoise (p); norm += amp; p = p * 2.03f + float3 { 17.1f, 3.7f, 9.2f }; amp *= 0.5f; }
    return sum / norm;
}

float3 mix3 (float3 a, float3 b, float k) { k = std::clamp (k, 0.0f, 1.0f); return a + (b - a) * k; }

// Цвет (и свечение) точки сферы n для типа планеты; lat — широта −1…1.
void genColour (int look, float3 n, float3& col, float3& glow)
{
    glow = { 0, 0, 0 };
    const float lat = n.y;
    switch (look)
    {
        case Scene3D::GenHotJupiter:
        {
            const float band = 0.5f + 0.5f * std::sin (lat * 18.0f + 5.0f * fbm (n * 2.5f, 4));
            col = mix3 ({ 0.42f, 0.10f, 0.05f }, { 0.92f, 0.48f, 0.16f }, band);
            col = mix3 (col, { 0.97f, 0.82f, 0.62f }, std::pow (fbm (n * 6.0f, 3), 3.0f) * 1.6f);
            break;
        }
        case Scene3D::GenIceGiant:
        {
            const float band = 0.5f + 0.5f * std::sin (lat * 9.0f + 2.0f * fbm (n * 2.0f, 3));
            col = mix3 ({ 0.18f, 0.55f, 0.62f }, { 0.55f, 0.86f, 0.86f }, band * 0.7f + 0.3f * fbm (n * 5.0f, 3));
            break;
        }
        case Scene3D::GenToxic:
        {
            const float band = 0.5f + 0.5f * std::sin (lat * 14.0f + 4.0f * fbm (n * 3.0f, 4));
            col = mix3 ({ 0.30f, 0.34f, 0.08f }, { 0.80f, 0.78f, 0.28f }, band);
            col = mix3 (col, { 0.55f, 0.75f, 0.20f }, fbm (n * 7.0f, 3) * 0.6f);
            break;
        }
        case Scene3D::GenLava:
        {
            const float rock = fbm (n * 4.0f, 5);
            col = mix3 ({ 0.06f, 0.05f, 0.05f }, { 0.24f, 0.18f, 0.15f }, rock);
            const float crack = std::abs (fbm (n * 3.0f + float3 { 4, 1, 7 }, 5) - 0.5f);
            const float hot = std::clamp (1.0f - crack / 0.035f, 0.0f, 1.0f);
            glow = float3 { 1.0f, 0.38f, 0.06f } * hot;
            col = mix3 (col, { 0.9f, 0.3f, 0.05f }, hot * 0.6f);
            break;
        }
        case Scene3D::GenOcean:
        {
            const float land = fbm (n * 2.2f, 5);
            col = mix3 ({ 0.02f, 0.12f, 0.36f }, { 0.08f, 0.32f, 0.58f }, fbm (n * 6.0f, 3));
            if (land > 0.6f) col = mix3 ({ 0.25f, 0.42f, 0.18f }, { 0.55f, 0.48f, 0.32f }, (land - 0.6f) * 5.0f);
            col = mix3 (col, { 0.96f, 0.97f, 1.0f }, std::clamp ((fbm (n * 3.5f + float3 { 9, 2, 5 }, 5) - 0.55f) * 4.0f, 0.0f, 0.85f));
            col = mix3 (col, { 0.95f, 0.97f, 1.0f }, std::clamp ((std::abs (lat) - 0.85f) * 8.0f, 0.0f, 1.0f)); // полюса
            break;
        }
        case Scene3D::GenDesert:
        {
            const float dunes = 0.5f + 0.5f * std::sin ((n.x + n.z) * 40.0f + 8.0f * fbm (n * 3.0f, 4));
            col = mix3 ({ 0.55f, 0.34f, 0.18f }, { 0.86f, 0.66f, 0.40f }, 0.6f * fbm (n * 3.0f, 5) + 0.4f * dunes);
            break;
        }
        case Scene3D::GenIce:
        default:
        {
            col = mix3 ({ 0.70f, 0.80f, 0.90f }, { 0.95f, 0.97f, 1.0f }, fbm (n * 4.0f, 5));
            const float crack = std::abs (fbm (n * 5.0f + float3 { 3, 8, 1 }, 4) - 0.5f);
            col = mix3 (col, { 0.30f, 0.50f, 0.72f }, std::clamp (1.0f - crack / 0.02f, 0.0f, 1.0f) * 0.8f);
            break;
        }
    }
}

// Сгенерировать цвет и свечение (равнопромежуточная проекция, как у текстур Solar System Scope).
void genPlanet (int look, uint32_t w, uint32_t h, uint8_t*& colour, uint8_t*& glow)
{
    colour = new uint8_t[(size_t) w * h * 4];
    glow = new uint8_t[(size_t) w * h * 4];
    for (uint32_t y = 0; y < h; ++y)
    {
        const float th = juce::MathConstants<float>::pi * ((float) y + 0.5f) / (float) h;
        for (uint32_t x = 0; x < w; ++x)
        {
            // та же параметризация, что у сферы: u = 1 − φ / 2π
            const float ph = juce::MathConstants<float>::twoPi * (1.0f - ((float) x + 0.5f) / (float) w);
            const float3 n { std::sin (th) * std::cos (ph), std::cos (th), std::sin (th) * std::sin (ph) };
            float3 c, g;
            genColour (look, n, c, g);
            auto* dc = colour + ((size_t) y * w + x) * 4;
            auto* dg = glow + ((size_t) y * w + x) * 4;
            for (int k = 0; k < 3; ++k)
            {
                dc[k] = (uint8_t) std::clamp ((int) std::lround (std::pow (std::clamp (c[k], 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f), 0, 255);
                dg[k] = (uint8_t) std::clamp ((int) std::lround (std::clamp (g[k], 0.0f, 1.0f) * 255.0f), 0, 255);
            }
            dc[3] = dg[3] = 255;
        }
    }
}

struct LookAsset { const char* data; int size; float roughness; int ring; float atmo[3]; float atmoStrength; }; // ring: 0 нет, 1 Сатурн, 2 тонкие (Уран); атмосфера — цвет и сила свечения края
const LookAsset& lookAsset (int look)
{
    static const LookAsset looks[] {
        { S3DData::jupiter_jpg,  S3DData::jupiter_jpgSize,  0.8f, 0, { 0.95f, 0.8f, 0.6f }, 0.21f },
        { S3DData::saturn_jpg,   S3DData::saturn_jpgSize,   0.8f, 1, { 0.95f, 0.85f, 0.6f }, 0.17f },
        { S3DData::neptune_jpg,  S3DData::neptune_jpgSize,  0.6f, 0, { 0.35f, 0.55f, 1.0f }, 0.39f },
        { S3DData::uranus_jpg,   S3DData::uranus_jpgSize,   0.6f, 2, { 0.5f, 0.9f, 0.95f }, 0.32f },
        { nullptr, 0, 0.75f, 0, { 1.0f, 0.45f, 0.15f }, 0.39f }, // горячий юпитер
        { nullptr, 0, 0.6f, 0, { 0.45f, 0.95f, 0.9f }, 0.32f }, // ледяной гигант
        { nullptr, 0, 0.8f, 0, { 0.75f, 0.95f, 0.3f }, 0.32f }, // «ядовитый»
        { S3DData::earth_jpg,    S3DData::earth_jpgSize,    0.7f, 0, { 0.35f, 0.6f, 1.0f }, 0.45f },
        { S3DData::mars_jpg,     S3DData::mars_jpgSize,     0.9f, 0, { 1.0f, 0.6f, 0.4f }, 0.12f },
        { S3DData::moon_jpg,     S3DData::moon_jpgSize,     0.95f, 0, { 0, 0, 0 }, 0.0f },
        { S3DData::venus_jpg,    S3DData::venus_jpgSize,    0.85f, 0, { 1.0f, 0.75f, 0.4f }, 0.42f },
        { S3DData::mercury_jpg,  S3DData::mercury_jpgSize,  0.95f, 0, { 0, 0, 0 }, 0.0f },
        { S3DData::ceres_jpg,    S3DData::ceres_jpgSize,    0.95f, 0, { 0, 0, 0 }, 0.0f },
        { S3DData::eris_jpg,     S3DData::eris_jpgSize,     0.9f, 0, { 0.7f, 0.8f, 1.0f }, 0.10f },
        { S3DData::haumea_jpg,   S3DData::haumea_jpgSize,   0.9f, 0, { 0, 0, 0 }, 0.0f },
        { S3DData::makemake_jpg, S3DData::makemake_jpgSize, 0.9f, 0, { 1.0f, 0.7f, 0.55f }, 0.10f },
        { nullptr, 0, 0.85f, 0, { 1.0f, 0.35f, 0.1f }, 0.32f }, // лавовая
        { nullptr, 0, 0.35f, 0, { 0.3f, 0.6f, 1.0f }, 0.49f }, // океаническая
        { nullptr, 0, 0.95f, 0, { 1.0f, 0.75f, 0.45f }, 0.21f }, // пустынная
        { nullptr, 0, 0.5f, 0, { 0.7f, 0.85f, 1.0f }, 0.17f }, // ледяная
    };
    static_assert (sizeof (looks) / sizeof (looks[0]) == (size_t) Scene3D::kNumLooks, "every look needs an asset");
    return looks[juce::jlimit (0, (int) Scene3D::kNumLooks - 1, look)];
}
} // namespace

struct Scene3D::Impl
{
    Engine* engine = nullptr;
    SwapChain* swap = nullptr;
    Renderer* renderer = nullptr;
    Scene* scene = nullptr;
    View* view = nullptr;
    filament::Camera* camera = nullptr;
    utils::Entity cameraEntity;

    Material *planetMat = nullptr, *starMat = nullptr, *ringMat = nullptr, *saturnRingMat = nullptr,
             *coronaMat = nullptr, *atmoMat = nullptr;
    Mesh sphereMesh, saturnRingMesh, thinRingMesh, quadMesh;
    Texture* lookTex[kNumLooks] {};
    Texture* lookGlow[kNumLooks] {};   // что светится само (лава); у остальных — blackTex
    Texture* blackTex = nullptr;
    Texture *sunTex = nullptr, *saturnRingTex = nullptr, *skyEquirect = nullptr, *skyCube = nullptr, *skyReflect = nullptr;
    Skybox *skyWithSun = nullptr, *skyNoSun = nullptr;
    IndirectLight* ibl = nullptr;
    TextureSampler repeatS { TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR,
                             TextureSampler::WrapMode::REPEAT };
    TextureSampler clampS { TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR,
                            TextureSampler::WrapMode::CLAMP_TO_EDGE };

    // тело: шар (звезда / планета) и, у Сатурна и Урана, кольца
    struct Slot
    {
        utils::Entity ball, ring, thinRing, corona, atmo;
        MaterialInstance *planet = nullptr, *star = nullptr, *saturn = nullptr, *thin = nullptr, *coronaMi = nullptr, *atmoMi = nullptr;
        bool ballIn = false, ringIn = false, thinIn = false, coronaIn = false, atmoIn = false;
        Kind kind = Kind::Planet;
        int look = -1;
    };
    Slot slots[kMaxSlots];

    utils::Entity sun, starLights[kMaxStarLights];
    bool sunIn = false, starLightIn[kMaxStarLights] {};
    Skybox* currentSky = nullptr;

    // кольца нот: одна динамическая лента на все кольца
    utils::Entity rings;
    VertexBuffer* ringVb = nullptr;
    IndexBuffer* ringIb = nullptr;
    MaterialInstance* ringMi = nullptr;
    bool ringsIn = false;

    uint32_t width = 0, height = 0;
    // забор кадра — асинхронно, двумя буферами: показываем последний готовый кадр, видеокарту не ждём
    struct Readback { std::vector<uint8_t> px; uint32_t w = 0, h = 0; int state = 0; uint64_t seq = 0; }; // state: 0 свободен, 1 ждёт, 2 готов
    Readback reads[2];
    uint64_t frameSeq = 0;

    Material* loadMat (const char* data, int size) { return Material::Builder().package (data, (size_t) size).build (*engine); }

    bool init()
    {
        // macOS — Metal. Linux и Windows — Vulkan: ему не нужен ни X, ни Wayland. OpenGL Filament на Linux —
        // это GLX из своего потока, а в процессе движка DAW (Bitwig) Xlib не в многопоточном режиме → падает.
       #if JUCE_MAC
        engine = Engine::create (Engine::Backend::METAL);
       #else
        engine = Engine::create (Engine::Backend::VULKAN);
       #endif
        if (engine == nullptr) return false;
        renderer = engine->createRenderer();
        renderer->setClearOptions ({ .clearColor = { 0, 0, 0, 1 }, .clear = true });
        scene = engine->createScene();
        view = engine->createView();
        auto& em = utils::EntityManager::get();
        cameraEntity = em.create();
        camera = engine->createCamera (cameraEntity);
        camera->setExposure (16.0f, 1.0f / 125.0f, 100.0f);
        view->setCamera (camera);
        view->setScene (scene);
        view->setPostProcessingEnabled (true);
        view->setAntiAliasing (View::AntiAliasing::FXAA);
        view->setMultiSampleAntiAliasingOptions ({ .enabled = true, .sampleCount = 4 });
        view->setBloomOptions ({ .strength = 0.3f, .enabled = true }); // свечение звёзд и атмосфер, детали не размывает
        // точечный свет звёзд по умолчанию считается только до 100 единиц от камеры — системы больше
        view->setDynamicLightingOptions (1.0f, 5000.0f);
        view->setShadowType (View::ShadowType::PCF);

        planetMat = loadMat (S3DData::planet_filamat, S3DData::planet_filamatSize);
        starMat = loadMat (S3DData::star_filamat, S3DData::star_filamatSize);
        ringMat = loadMat (S3DData::ring_filamat, S3DData::ring_filamatSize);
        saturnRingMat = loadMat (S3DData::saturnring_filamat, S3DData::saturnring_filamatSize);
        coronaMat = loadMat (S3DData::corona_filamat, S3DData::corona_filamatSize);
        atmoMat = loadMat (S3DData::atmo_filamat, S3DData::atmo_filamatSize);
        if (! planetMat || ! starMat || ! ringMat || ! saturnRingMat || ! coronaMat || ! atmoMat) return false;

        sphereMesh.build (*engine, sphere (64));
        saturnRingMesh.build (*engine, annulus (1.25f, 2.3f, 128));
        thinRingMesh.build (*engine, annulus (1.55f, 1.85f, 128));
        quadMesh.build (*engine, quad());
        blackTex = makeTexture (*engine, new uint8_t[4] { 0, 0, 0, 255 }, 1, 1, false);

        sunTex = loadTexture (*engine, S3DData::sun_jpg, S3DData::sun_jpgSize, true);
        saturnRingTex = loadTexture (*engine, S3DData::saturn_ring_png, S3DData::saturn_ring_pngSize, true);
        buildSky();

        for (auto& s : slots)
        {
            s.ball = em.create(); s.ring = em.create(); s.thinRing = em.create(); s.corona = em.create(); s.atmo = em.create();
            s.coronaMi = coronaMat->createInstance();
            s.atmoMi = atmoMat->createInstance();
            RenderableManager::Builder (1).boundingBox (quadMesh.box).material (0, s.coronaMi)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
                .castShadows (false).receiveShadows (false).priority (6).build (*engine, s.corona);
            RenderableManager::Builder (1).boundingBox (sphereMesh.box).material (0, s.atmoMi)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, sphereMesh.vb, sphereMesh.ib, 0, sphereMesh.count)
                .castShadows (false).receiveShadows (false).priority (5).build (*engine, s.atmo);
            s.planet = planetMat->createInstance();
            s.star = starMat->createInstance();
            s.saturn = saturnRingMat->createInstance();
            s.thin = saturnRingMat->createInstance();
            if (sunTex) s.star->setParameter ("map", sunTex, repeatS);
            if (saturnRingTex) { s.saturn->setParameter ("map", saturnRingTex, clampS); s.thin->setParameter ("map", saturnRingTex, clampS); }
            RenderableManager::Builder (1).boundingBox (sphereMesh.box).material (0, s.planet)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, sphereMesh.vb, sphereMesh.ib, 0, sphereMesh.count)
                .castShadows (true).receiveShadows (true).build (*engine, s.ball);
            RenderableManager::Builder (1).boundingBox (saturnRingMesh.box).material (0, s.saturn)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, saturnRingMesh.vb, saturnRingMesh.ib, 0, saturnRingMesh.count)
                .castShadows (true).receiveShadows (true).build (*engine, s.ring);
            RenderableManager::Builder (1).boundingBox (thinRingMesh.box).material (0, s.thin)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, thinRingMesh.vb, thinRingMesh.ib, 0, thinRingMesh.count)
                .castShadows (true).receiveShadows (true).build (*engine, s.thinRing);
        }

        // далёкое солнце
        sun = em.create();
        LightManager::ShadowOptions so;
        so.mapSize = 2048;
        so.shadowCascades = 3;
        LightManager::Builder (LightManager::Type::SUN)
            .color ({ 1.0f, 0.96f, 0.9f }).intensity (110000.0f)
            .direction ({ 0.5f, 0.1f, 0.85f })
            .castShadows (true).shadowOptions (so)
            .sunAngularRadius (0.7f).sunHaloSize (3.0f).sunHaloFalloff (120.0f) // маленький резкий диск — звезда далеко
            .build (*engine, sun);
        for (auto& l : starLights)
        {
            l = em.create();
            LightManager::Builder (LightManager::Type::POINT)
                .color ({ 1.0f, 0.93f, 0.85f }).intensityCandela (1.0e7f).falloff (1.0e4f)
                .build (*engine, l);
        }

        // кольца нот: вершины — позиция + цвет, индексы — заранее на все кольца
        ringVb = VertexBuffer::Builder().vertexCount (kRingVerts).bufferCount (2)
                     .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                     .attribute (VertexAttribute::COLOR, 1, VertexBuffer::AttributeType::UBYTE4)
                     .normalized (VertexAttribute::COLOR).build (*engine);
        std::vector<uint32_t> idx;
        idx.reserve ((size_t) kMaxRings * kRingSegments * 6);
        for (uint32_t r = 0; r < (uint32_t) kMaxRings; ++r)
            for (uint32_t k = 0; k < (uint32_t) kRingSegments; ++k)
            {
                const uint32_t a = (r * (kRingSegments + 1) + k) * 2;
                idx.insert (idx.end(), { a, a + 2, a + 1, a + 1, a + 2, a + 3 });
            }
        ringIb = IndexBuffer::Builder().indexCount ((uint32_t) idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (*engine);
        ringIb->setBuffer (*engine, copyOut (idx));
        ringMi = ringMat->createInstance();
        ringMi->setParameter ("glow", 0.55f); // кольцо — цветное, а не выгоревшее в белое
        rings = em.create();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, ringMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, ringVb, ringIb, 0, 6)
            .castShadows (false).receiveShadows (false).build (*engine, rings);
        return true;
    }

    // Небо: Млечный Путь (равнопромежуточная проекция) → кубическая карта на видеокарте → отражения.
    void buildSky()
    {
        skyEquirect = loadTexture (*engine, S3DData::sky_jpg, S3DData::sky_jpgSize, true);
        if (skyEquirect == nullptr) return;
        {
            IBLPrefilterContext ctx (*engine);
            IBLPrefilterContext::EquirectangularToCubemap toCube (ctx);
            skyCube = Texture::Builder().width (1024).height (1024).levels (11)
                          .format (Texture::InternalFormat::R11F_G11F_B10F)
                          .usage (Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::GEN_MIPMAPPABLE)
                          .sampler (Texture::Sampler::SAMPLER_CUBEMAP).build (*engine);
            toCube (skyEquirect, skyCube);
            IBLPrefilterContext::SpecularFilter specular (ctx);
            skyReflect = specular (skyCube);
        }
        skyWithSun = Skybox::Builder().environment (skyCube).showSun (true).intensity (12000.0f).build (*engine);
        skyNoSun = Skybox::Builder().environment (skyCube).showSun (false).intensity (12000.0f).build (*engine);
        // рассеянный свет: отражения неба + немного ровной подсветки, чтобы ночная сторона не была чёрной
        const float3 sh[1] { { 0.35f, 0.37f, 0.45f } };
        ibl = IndirectLight::Builder().reflections (skyReflect).irradiance (1, sh).intensity (14000.0f).build (*engine);
        scene->setIndirectLight (ibl);
    }

    void destroy()
    {
        if (engine == nullptr) return;
        engine->flushAndWait();      // дождаться заборов кадра: их колбэки пишут в reads
        engine->pumpMessageQueues();
        auto& em = utils::EntityManager::get();
        for (auto& s : slots)
        {
            for (auto e : { s.ball, s.ring, s.thinRing, s.corona, s.atmo }) { engine->destroy (e); em.destroy (e); }
            for (auto* mi : { s.planet, s.star, s.saturn, s.thin, s.coronaMi, s.atmoMi }) if (mi) engine->destroy (mi);
        }
        engine->destroy (rings); em.destroy (rings);
        if (ringMi) engine->destroy (ringMi);
        if (ringVb) engine->destroy (ringVb);
        if (ringIb) engine->destroy (ringIb);
        engine->destroy (sun); em.destroy (sun);
        for (auto& l : starLights) { engine->destroy (l); em.destroy (l); }
        sphereMesh.destroy (*engine); saturnRingMesh.destroy (*engine); thinRingMesh.destroy (*engine); quadMesh.destroy (*engine);
        if (scene) { scene->setSkybox (nullptr); scene->setIndirectLight (nullptr); }
        if (ibl) engine->destroy (ibl);
        if (skyWithSun) engine->destroy (skyWithSun);
        if (skyNoSun) engine->destroy (skyNoSun);
        for (auto* t : lookTex) if (t) engine->destroy (t);
        for (auto* t : lookGlow) if (t) engine->destroy (t);
        if (blackTex) engine->destroy (blackTex);
        for (auto* t : { sunTex, saturnRingTex, skyEquirect, skyCube, skyReflect }) if (t) engine->destroy (t);
        for (auto* m : { planetMat, starMat, ringMat, saturnRingMat, coronaMat, atmoMat }) if (m) engine->destroy (m);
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
        if (swap != nullptr)
        {
            engine->flushAndWait();
            engine->pumpMessageQueues();
            engine->destroy (swap);
        }
        swap = engine->createSwapChain (w, h, SwapChain::CONFIG_READABLE);
        width = w; height = h;
        view->setViewport ({ 0, 0, w, h });
    }

    Texture* look (int i)
    {
        i = juce::jlimit (0, (int) kNumLooks - 1, i);
        if (lookTex[i] == nullptr)
        {
            const auto& a = lookAsset (i);
            if (a.data != nullptr)
                lookTex[i] = loadTexture (*engine, a.data, a.size, true);
            else // сгенерировать шумом: цвет и свечение
            {
                uint8_t *colour = nullptr, *glow = nullptr;
                genPlanet (i, 512, 256, colour, glow);
                lookTex[i] = makeTexture (*engine, colour, 512, 256, true);
                if (i == GenLava) lookGlow[i] = makeTexture (*engine, glow, 512, 256, false);
                else delete[] glow;
            }
        }
        return lookTex[i];
    }
    Texture* glowOf (int i) { i = juce::jlimit (0, (int) kNumLooks - 1, i); return lookGlow[i] != nullptr ? lookGlow[i] : blackTex; }

    void show (utils::Entity e, bool& in, bool want)
    {
        if (want && ! in) scene->addEntity (e);
        if (! want && in) scene->remove (e);
        in = want;
    }
};

Scene3D::StarLook& Scene3D::look()
{
    static StarLook l;
    return l;
}

Scene3D::Scene3D() : impl (std::make_unique<Impl>())
{
    if (! impl->init())
    {
        impl->destroy();
        impl.reset();
    }
}

Scene3D::~Scene3D()
{
    if (impl != nullptr) impl->destroy();
}

bool Scene3D::ok() const { return impl != nullptr; }

juce::String Scene3D::backendName() const
{
    if (impl == nullptr) return "none";
    switch (impl->engine->getBackend())
    {
        case Engine::Backend::VULKAN: return "Vulkan";
        case Engine::Backend::METAL:  return "Metal";
        default:                      return "OpenGL";
    }
}

bool Scene3D::render (const Frame& f, juce::Image& frame)
{
    if (impl == nullptr || ! frame.isValid()) return false;
    auto& d = *impl;
    const auto t0 = std::chrono::steady_clock::now();
    const auto w = (uint32_t) frame.getWidth(), h = (uint32_t) frame.getHeight();
    d.ensureSize (w, h);

    const auto& L = look();
    {
        View::BloomOptions bo;
        bo.enabled = L.bloom > 0.001f;
        bo.strength = L.bloom;
        bo.levels = (uint8_t) juce::jlimit (1, 11, juce::roundToInt (L.bloomLevels));
        bo.threshold = L.bloomThreshold;
        bo.lensFlare = L.lensFlare;
        d.view->setBloomOptions (bo);
        d.camera->setExposure (16.0f, 1.0f / 125.0f, juce::jlimit (10.0f, 3200.0f, L.iso));
    }

    // ── камера: та же точка и взгляд, проекция — со сдвигом центра кадра ──
    const auto& c = f.camera;
    d.camera->lookAt (mirrorD (c.eye), mirrorD (c.target), mirrorD (c.up));
    const double nearP = 0.1, farP = 20000.0;
    mat4 p {};
    p[0][0] = 2.0 * c.focal / w;
    p[1][1] = 2.0 * c.focal / h;
    p[2][0] = -(2.0 * c.cx / w - 1.0);
    p[2][1] = -(1.0 - 2.0 * c.cy / h);
    p[2][2] = -(farP + nearP) / (farP - nearP);
    p[2][3] = -1.0;
    p[3][2] = -2.0 * farP * nearP / (farP - nearP);
    p[3][3] = 0.0; // mat4 {} — единичная
    d.camera->setCustomProjection (p, nearP, farP);
    const float3 eye = mirror (c.eye);

    // ── тела ──
    auto& tm = d.engine->getTransformManager();
    auto& rm = d.engine->getRenderableManager();
    auto& lm = d.engine->getLightManager();
    int stars = 0;

    // звёзды: яркость — чтобы самое дальнее тело было освещено как днём (110 000 лк). Ближние к звезде
    // планеты получили бы в (d_far / d)² раз больше и засветились ярче самой звезды — им albedo < 1.
    const double kDayLux = L.dayLux;
    float3 starPos[kMaxStarLights];
    double starCd[kMaxStarLights] {};
    int nStars = 0;
    for (int j = 0; j < f.bodyCount && nStars < kMaxStarLights; ++j)
        if (f.bodies[j].kind == Kind::Star)
        {
            starPos[nStars] = mirror (f.bodies[j].pos);
            double reach = 1.0;
            for (int q = 0; q < f.bodyCount; ++q)
                if (f.bodies[q].kind != Kind::Star)
                    reach = std::max (reach, (double) length (mirror (f.bodies[q].pos) - starPos[nStars]));
            starCd[nStars++] = kDayLux * L.lightMul * reach * reach;
        }
    auto albedoAt = [&] (float3 p)
    {
        double lux = 0;
        for (int k = 0; k < nStars; ++k)
        {
            const double dd = std::max (1e-3, (double) length (p - starPos[k]));
            lux += starCd[k] / (dd * dd);
        }
        return nStars > 0 && lux > kDayLux * L.lightMul ? (float) (kDayLux * L.lightMul / lux) : 1.0f;
    };

    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto& s = d.slots[i];
        if (i >= f.bodyCount)
        {
            d.show (s.ball, s.ballIn, false); d.show (s.ring, s.ringIn, false); d.show (s.thinRing, s.thinIn, false);
            d.show (s.corona, s.coronaIn, false); d.show (s.atmo, s.atmoIn, false);
            continue;
        }
        const auto& b = f.bodies[i];
        const float3 pos = mirror (b.pos);
        const float3 col { b.colour[0], b.colour[1], b.colour[2] };
        const auto ri = rm.getInstance (s.ball);
        if (b.kind == Kind::Star)
        {
            if (s.kind != Kind::Star || ! s.ballIn)
            {
                rm.setMaterialInstanceAt (ri, 0, s.star);
                rm.setCastShadows (ri, false);
                rm.setReceiveShadows (ri, false);
            }
            // цвет тела, но звезда остаётся звездой (не пересвечивается в белое)
            s.star->setParameter ("tint", RgbType::sRGB, col * L.tint + float3 { 0.35f, 0.3f, 0.2f } * ((1.0f - L.tint) / 0.35f));
            s.star->setParameter ("glow", L.glow);
            s.star->setParameter ("uvScale", L.uvScale);
            // корона: плоскость к камере, в 1.8 радиуса, с мелкими языками пламени
            {
                float3 fwd = eye - pos;
                fwd = length (fwd) > 1e-5f ? normalize (fwd) : float3 { 0, 0, 1 };
                float3 upV = std::abs (fwd.y) > 0.98f ? float3 { 1, 0, 0 } : float3 { 0, 1, 0 };
                const float3 right = normalize (cross (upV, fwd)), up2 = cross (fwd, right);
                const mat4f rot { float4 { right, 0 }, float4 { up2, 0 }, float4 { fwd, 0 }, float4 { 0, 0, 0, 1 } };
                const float kCorona = juce::jmax (1.05f, L.coronaSize);
                tm.setTransform (tm.getInstance (s.corona), mat4f::translation (pos) * rot * mat4f::scaling (float3 { kCorona * b.radius }));
                s.coronaMi->setParameter ("color", RgbType::sRGB, col * 0.55f + float3 { 0.45f, 0.32f, 0.12f });
                s.coronaMi->setParameter ("time", (float) std::fmod (f.time + i * 13.0, 1000.0));
                s.coronaMi->setParameter ("glow", L.coronaGlow);
                s.coronaMi->setParameter ("core", 1.0f / kCorona);
                // длина языков — в радиусах звезды, не зависит от размера плоскости короны
                s.coronaMi->setParameter ("len", L.tongueLen * 0.8f / (kCorona - 1.0f));
                s.coronaMi->setParameter ("freq", L.tongueFreq);
                s.coronaMi->setParameter ("detail", L.tongueDetail);
                s.coronaMi->setParameter ("sharp", juce::jlimit (0.0f, 1.0f, L.tongueSharp));
                s.coronaMi->setParameter ("speed", L.tongueSpeed);
                s.coronaMi->setParameter ("halo", L.halo);
                s.coronaMi->setParameter ("flow", L.flow);
                s.coronaMi->setParameter ("flare", L.flare);
                s.coronaMi->setParameter ("flareRate", L.flareRate);
                s.coronaMi->setParameter ("sectors", juce::jmax (2.0f, std::round (L.sectors)));
                s.coronaMi->setParameter ("turb", L.turbulence);
                s.coronaMi->setParameter ("seed", (float) i * 3.17f);
                d.show (s.corona, s.coronaIn, true);
            }
            d.show (s.atmo, s.atmoIn, false);
            if (stars < kMaxStarLights)
            {
                auto li = lm.getInstance (d.starLights[stars]);
                lm.setPosition (li, pos);
                lm.setColor (li, LinearColor { col * 0.4f + float3 { 0.6f, 0.56f, 0.5f } });
                lm.setIntensityCandela (li, (float) starCd[stars]);
                d.show (d.starLights[stars], d.starLightIn[stars], true);
                ++stars;
            }
            d.show (s.ring, s.ringIn, false);
            d.show (s.thinRing, s.thinIn, false);
        }
        else
        {
            if (s.kind != Kind::Planet || ! s.ballIn || s.look != b.look)
            {
                rm.setMaterialInstanceAt (ri, 0, s.planet);
                rm.setCastShadows (ri, true);
                rm.setReceiveShadows (ri, true);
                if (auto* t = d.look (b.look)) s.planet->setParameter ("map", t, d.repeatS);
                s.planet->setParameter ("emissiveMap", d.glowOf (b.look), d.repeatS);
                s.planet->setParameter ("emissiveStrength", 0.0f); // сами светятся только звёзды (лава — цветом, без свечения)
                s.planet->setParameter ("roughness", lookAsset (b.look).roughness);
            }
            s.planet->setParameter ("albedo", albedoAt (pos));
            const int ringType = lookAsset (b.look).ring;
            if (ringType == 1) // Сатурн: широкие, слегка наклонены
                tm.setTransform (tm.getInstance (s.ring), mat4f::translation (pos) * mat4f::rotation (0.42f, float3 { 1, 0, 0.3f })
                                                          * mat4f::scaling (float3 { b.radius }));
            if (ringType == 2) // Уран: тонкие, почти на ребре
                tm.setTransform (tm.getInstance (s.thinRing), mat4f::translation (pos) * mat4f::rotation (1.35f, float3 { 0, 0, 1 })
                                                              * mat4f::scaling (float3 { b.radius }));
            d.show (s.ring, s.ringIn, ringType == 1);
            d.show (s.thinRing, s.thinIn, ringType == 2);
            d.show (s.corona, s.coronaIn, false);
            // атмосфера: свет — от далёкого солнца или от ближней звезды сцены
            const auto& la = lookAsset (b.look);
            if (la.atmoStrength > 0)
            {
                float3 lightDir = normalize (mirror (f.sunDir));
                float best = 1e30f;
                for (int j = 0; j < f.bodyCount; ++j)
                    if (f.bodies[j].kind == Kind::Star)
                    {
                        const float3 sp = mirror (f.bodies[j].pos);
                        const float dd = length (pos - sp);
                        if (dd < best && dd > 1e-4f) { best = dd; lightDir = (pos - sp) / dd; }
                    }
                tm.setTransform (tm.getInstance (s.atmo), mat4f::translation (pos) * mat4f::scaling (float3 { 1.035f * b.radius }));
                s.atmoMi->setParameter ("color", RgbType::sRGB, float3 { la.atmo[0], la.atmo[1], la.atmo[2] });
                s.atmoMi->setParameter ("lightDir", lightDir);
                s.atmoMi->setParameter ("centre", pos);
                s.atmoMi->setParameter ("strength", la.atmoStrength);
            }
            d.show (s.atmo, s.atmoIn, la.atmoStrength > 0);
        }
        s.kind = b.kind;
        s.look = b.look;
        // планеты и звёзды медленно вращаются — для живости
        const float spin = (float) std::fmod (f.time * (b.kind == Kind::Star ? (double) L.spin : 0.12) + i * 1.7, juce::MathConstants<double>::twoPi);
        tm.setTransform (tm.getInstance (s.ball), mat4f::translation (pos) * mat4f::rotation (spin, float3 { 0, 1, 0 })
                                                  * mat4f::scaling (float3 { b.radius }));
        d.show (s.ball, s.ballIn, true);
    }
    for (int k = stars; k < kMaxStarLights; ++k)
        d.show (d.starLights[k], d.starLightIn[k], false);

    // ── свет: свои звёзды или далёкое солнце (его диск — на небе) ──
    const bool sunOn = f.distantSun && stars == 0;
    if (sunOn) lm.setDirection (lm.getInstance (d.sun), normalize (mirror (f.sunDir)));
    d.show (d.sun, d.sunIn, sunOn);
    Skybox* sky = sunOn ? d.skyWithSun : d.skyNoSun;
    if (sky != d.currentSky) { d.scene->setSkybox (sky); d.currentSky = sky; }

    // ── кольца нот: ленты толщиной widthPx пикселей на своём расстоянии от камеры ──
    const int nRings = std::min (f.ringCount, kMaxRings);
    if (nRings > 0)
    {
        const size_t verts = (size_t) nRings * (kRingSegments + 1) * 2;
        auto* pos = new float3[verts];
        auto* col = new uint32_t[verts];
        size_t v = 0;
        for (int r = 0; r < nRings; ++r)
        {
            const auto& ring = f.rings[r];
            const float3 cc = mirror (ring.centre);
            const auto colour = juce::Colour::fromFloatRGBA (ring.colour[0], ring.colour[1], ring.colour[2], ring.colour[3]);
            const uint32_t packed = (uint32_t) colour.getRed() | ((uint32_t) colour.getGreen() << 8)
                                  | ((uint32_t) colour.getBlue() << 16) | ((uint32_t) colour.getAlpha() << 24);
            for (int k = 0; k <= kRingSegments; ++k)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) k / (float) kRingSegments;
                const float3 dir { std::cos (a), 0, std::sin (a) };
                const float3 at = cc + dir * ring.radius;
                const float half = 0.5f * ring.widthPx * length (at - eye) / std::max (1.0f, c.focal);
                pos[v] = cc + dir * std::max (0.0f, ring.radius - half); col[v++] = packed;
                pos[v] = cc + dir * (ring.radius + half);                col[v++] = packed;
            }
        }
        d.ringVb->setBufferAt (*d.engine, 0, backend::BufferDescriptor (pos, verts * sizeof (float3),
            [] (void* b, size_t, void*) { delete[] static_cast<float3*> (b); }));
        d.ringVb->setBufferAt (*d.engine, 1, backend::BufferDescriptor (col, verts * sizeof (uint32_t),
            [] (void* b, size_t, void*) { delete[] static_cast<uint32_t*> (b); }));
        rm.setGeometryAt (rm.getInstance (d.rings), 0, RenderableManager::PrimitiveType::TRIANGLES, d.ringVb, d.ringIb,
                          0, (size_t) nRings * kRingSegments * 6);
    }
    d.show (d.rings, d.ringsIn, nRings > 0);

    // ── кадр и забор пикселей: колбэки готовых заборов приходят здесь ──
    d.engine->pumpMessageQueues();
    Impl::Readback* slot = nullptr;
    for (auto& r : d.reads)
        if (r.state != 1 && (slot == nullptr || r.state == 0 || r.seq < slot->seq)) slot = &r;
    bool submitted = false;
    if (slot != nullptr && d.renderer->beginFrame (d.swap))
    {
        submitted = true;
        d.renderer->render (d.view);
        slot->w = w; slot->h = h;
        slot->px.resize ((size_t) w * h * 4);
        slot->state = 1;
        slot->seq = ++d.frameSeq;
        d.renderer->readPixels (0, 0, w, h, backend::PixelBufferDescriptor (slot->px.data(), slot->px.size(),
            backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
            [] (void*, size_t, void* user) { static_cast<Impl::Readback*> (user)->state = 2; }, slot));
        d.renderer->endFrame();
        d.engine->flush();
    }
    auto newest = [&]
    {
        const Impl::Readback* best = nullptr;
        for (const auto& r : d.reads)
            if (r.state == 2 && r.w == w && r.h == h && (best == nullptr || r.seq > best->seq)) best = &r;
        return best;
    };
    if (submitted) ++acc.submitted; else ++acc.skipped;
    const Impl::Readback* shown = newest();
    if (shown == nullptr) // первый кадр или новый размер — дождаться один раз
    {
        ++acc.waited;
        for (int k = 0; k < 20 && shown == nullptr; ++k)
        {
            d.engine->flushAndWait();
            d.engine->pumpMessageQueues();
            shown = newest();
        }
        if (shown == nullptr) return false;
    }

    if (shown->seq != lastShownSeq) { ++acc.shown; lastShownSeq = shown->seq; }
    const auto tCopy = std::chrono::steady_clock::now();
    acc.renderMs += std::chrono::duration<double, std::milli> (tCopy - t0).count();
    // RGBA сверху вниз (проверено на OpenGL и Vulkan, с пост-обработкой и без) → RGB-картинка JUCE
    {
        juce::Image::BitmapData bd (frame, juce::Image::BitmapData::writeOnly);
        const bool rgb = bd.pixelFormat == juce::Image::RGB;
        const int ir = rgb ? juce::PixelRGB::indexR : juce::PixelARGB::indexR;
        const int ig = rgb ? juce::PixelRGB::indexG : juce::PixelARGB::indexG;
        const int ib = rgb ? juce::PixelRGB::indexB : juce::PixelARGB::indexB;
        for (uint32_t y = 0; y < h; ++y)
        {
            const uint8_t* src = shown->px.data() + (size_t) y * w * 4;
            auto* dst = bd.getLinePointer ((int) y);
            for (uint32_t x = 0; x < w; ++x, src += 4, dst += bd.pixelStride)
            {
                dst[ir] = src[0]; dst[ig] = src[1]; dst[ib] = src[2];
                if (! rgb) dst[juce::PixelARGB::indexA] = 255;
            }
        }
    }
    const auto tEnd = std::chrono::steady_clock::now();
    acc.copyMs += std::chrono::duration<double, std::milli> (tEnd - tCopy).count();
    lastRenderMs = std::chrono::duration<double, std::milli> (tEnd - t0).count();
    const double now = std::chrono::duration<double> (tEnd.time_since_epoch()).count();
    if (now - statsStart >= 1.0)
    {
        const int calls = std::max (1, acc.submitted + acc.skipped);
        lastStats = acc;
        lastStats.renderMs = acc.renderMs / calls;
        lastStats.copyMs = acc.copyMs / calls;
        acc = {};
        statsStart = now;
    }
    return true;
}
