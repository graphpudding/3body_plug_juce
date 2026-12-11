#include "Scene3D.h"

#include <backend/PixelBufferDescriptor.h>
#include <filament/Camera.h>
#include <filament/ColorGrading.h>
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
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>
#include <utils/NameComponentManager.h>
#include <ktxreader/Ktx1Reader.h>
#include <image/Ktx1Bundle.h>
#include <utils/EntityManager.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <type_traits>
#include <vector>

#include "Scene3DData.h"
#include "Celestial.h"

using namespace filament;
using namespace filament::math;

namespace {
constexpr int kMaxSlots = 32;
constexpr int kMaxStarLights = 4;
constexpr int kRingSegments = 128;
constexpr int kMaxRings = 640;
constexpr uint32_t kRingVerts = (uint32_t) kMaxRings * (kRingSegments + 1) * 2;
constexpr uint32_t kShellVerts = (uint32_t) kMaxRings * 4;
constexpr int kMaxTrail = 2048;     // точек следа корабля
constexpr int kMaxFlames = 4;       // сопел у корабля
constexpr float kShellRim = 0.94f;  // ободок оболочки — на 0.94 половины стороны плоскости (как у друга)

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
    // библиотека Celestial: звезда, корпус корабля, свечения, небо
    Material *libStarMat = nullptr, *libShipMat = nullptr, *glowMat = nullptr, *skyMat = nullptr;
    Material *shellMat = nullptr, *noteRingMat = nullptr, *trailMat = nullptr, *flameMat = nullptr, *softGlowMat = nullptr, *blackHoleMat = nullptr;
    Material* sunGlowMat = nullptr;
    // вид друга: тональная кривая ACES_LEGACY, световое окружение lighting_space_studio_ibl.ktx, свет корабля (канал 1)
    ColorGrading* aces = nullptr;
    float washApplied = 0.0f;
    IndirectLight* libIbl = nullptr;
    Texture* libIblTex = nullptr;
    bool libLook = false;            // сейчас стоит вид библиотеки (кривая, bloom, свет)
    utils::Entity shipKey, shipFill;
    bool shipKeyIn = false, shipFillIn = false;
    // оболочки нот — одна динамическая сетка из плоскостей
    utils::Entity shells;
    VertexBuffer* shellVb = nullptr;
    IndexBuffer* shellIb = nullptr;
    MaterialInstance* shellMi = nullptr;
    bool shellsIn = false;
    std::map<juce::String, Texture*> fileTex; // текстуры с диска (путь + sRGB / linear); nullptr — не загрузилась
    int libGen = -1;
    utils::Entity sky;
    MaterialInstance* skyMi = nullptr;
    // метеор на небе: откуда и куда летит (направления неба), когда начался; следующий — не раньше meteorNext
    float3 meteorS { 0, 1, 0 }, meteorE { 0, 1, 0 };
    double meteorT0 = -1, meteorDur = 0.8, meteorNext = 0;
    juce::Random meteorRng;
    bool skyIn = false;
    int envLoaded = -1;
    Texture* envTex = nullptr;
    double startTime = -1;
    // корабли: GLB через gltfio (свой экземпляр на каждое тело-корабль)
    gltfio::MaterialProvider* gltfMats = nullptr;
    gltfio::AssetLoader* gltfLoader = nullptr;
    gltfio::ResourceLoader* gltfRes = nullptr;
    gltfio::TextureProvider* stbProvider = nullptr;
    utils::NameComponentManager* names = nullptr;
    Mesh sphereMesh, saturnRingMesh, thinRingMesh, quadMesh;
    Texture* lookTex[kNumLooks] {};
    Texture* lookGlow[kNumLooks] {};   // что светится само (лава); у остальных — blackTex
    float3 holePos { 0, 0, 0 }, holeEye { 0, 0, 0 }; // чёрная дыра в этом кадре (для изгиба неба); holeHalf = 0 — нет
    float holeHalf = 0.0f;
    Texture* blackTex = nullptr;
    Texture* flatNormalTex = nullptr; // ровная нормаль и шероховатость камня — для моделей без своих карт (астероиды)
    Texture* roughTex = nullptr;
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
        utils::Entity ball, ring, thinRing, corona, atmo, glowQuad;
        MaterialInstance *planet = nullptr, *star = nullptr, *saturn = nullptr, *thin = nullptr, *coronaMi = nullptr, *atmoMi = nullptr;
        MaterialInstance *libStar = nullptr, *glowMi = nullptr;
        MaterialInstance* sunGlowMi = nullptr; // широкий мягкий ореол звезды (softglow) — на плоскости короны
        bool ballIn = false, ringIn = false, thinIn = false, coronaIn = false, atmoIn = false, glowIn = false;
        utils::Entity hole;                 // чёрная дыра: плоскость к камере
        MaterialInstance* holeMi = nullptr;
        bool holeIn = false;
        Kind kind = Kind::Planet;
        int look = -1;
        int asset = -2;                    // ассет библиотеки, с которым настроены материалы (−2 — ещё никак)
        struct Bill { utils::Entity e; float3 pivot; int kind = 0; float k = 1; MaterialInstance* mi = nullptr; float4 base { 1 }; };
        struct Ship
        {
            gltfio::FilamentAsset* model = nullptr;
            int asset = -1;
            MaterialInstance* hull = nullptr;
            std::vector<Bill> bills;
            std::vector<utils::Entity> rocks; // группа камней: узлы *_ROCK_* по порядку
            bool in = false;
            float3 heading { 0, 0, 1 };    // сглаженное направление полёта (мир Filament)
            float nozzle = 0.6f;           // от центра до сопел вдоль выхлопа (в осях модели)
            utils::Entity halo;            // мягкая подсветка сзади
            MaterialInstance* haloMi = nullptr;
            utils::Entity flames[kMaxFlames];
            MaterialInstance* flameMi[kMaxFlames] {};
            int flameCount = 0;
            utils::Entity trail;           // след: динамическая лента
            VertexBuffer* trailVb = nullptr;
            IndexBuffer* trailIb = nullptr;
            MaterialInstance* trailMi = nullptr;
            bool trailIn = false;
        } ship;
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
    Readback reads[3]; // один показывается, один-два в пути на GPU
    uint64_t frameSeq = 0;

    Material* loadMat (const char* data, int size) { return Material::Builder().package (data, (size_t) size).build (*engine); }

    bool init()
    {
        // macOS — Metal. Linux и Windows — Vulkan: ему не нужен ни X, ни Wayland. OpenGL Filament на Linux —
        // это GLX из своего потока, а в процессе движка DAW (Bitwig) Xlib не в многопоточном режиме → падает.
       #if JUCE_MAC
        engine = Engine::create (Engine::Backend::METAL);
       #else
        // THREEBODY_GL=1 — OpenGL для отладки (только Standalone: в DAW GLX падает, см. выше)
        engine = Engine::create (std::getenv ("THREEBODY_GL") != nullptr ? Engine::Backend::OPENGL
                                                                       : Engine::Backend::VULKAN);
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
        libStarMat = loadMat (S3DData::libstar_filamat, S3DData::libstar_filamatSize);
        libShipMat = loadMat (S3DData::libship_filamat, S3DData::libship_filamatSize);
        glowMat = loadMat (S3DData::glow_filamat, S3DData::glow_filamatSize);
        skyMat = loadMat (S3DData::sky_filamat, S3DData::sky_filamatSize);
        if (! libStarMat || ! libShipMat || ! glowMat || ! skyMat) return false;
        shellMat = loadMat (S3DData::shell_filamat, S3DData::shell_filamatSize);
        noteRingMat = loadMat (S3DData::notering_filamat, S3DData::notering_filamatSize);
        trailMat = loadMat (S3DData::trail_filamat, S3DData::trail_filamatSize);
        flameMat = loadMat (S3DData::flame_filamat, S3DData::flame_filamatSize);
        softGlowMat = loadMat (S3DData::softglow_filamat, S3DData::softglow_filamatSize);
        sunGlowMat = loadMat (S3DData::sunglow_filamat, S3DData::sunglow_filamatSize);
        blackHoleMat = loadMat (S3DData::blackhole_filamat, S3DData::blackhole_filamatSize);
        if (! shellMat || ! noteRingMat || ! trailMat || ! flameMat || ! softGlowMat || ! sunGlowMat || ! blackHoleMat) return false;
        aces = ColorGrading::Builder().toneMapping (ColorGrading::ToneMapping::ACES_LEGACY).build (*engine);

        sphereMesh.build (*engine, sphere (64));
        saturnRingMesh.build (*engine, annulus (1.25f, 2.3f, 128));
        thinRingMesh.build (*engine, annulus (1.55f, 1.85f, 128));
        quadMesh.build (*engine, quad());
        blackTex = makeTexture (*engine, new uint8_t[4] { 0, 0, 0, 255 }, 1, 1, false);
        flatNormalTex = makeTexture (*engine, new uint8_t[4] { 128, 128, 255, 255 }, 1, 1, false);
        roughTex = makeTexture (*engine, new uint8_t[4] { 235, 235, 235, 255 }, 1, 1, false);

        sunTex = loadTexture (*engine, S3DData::sun_jpg, S3DData::sun_jpgSize, true);
        saturnRingTex = loadTexture (*engine, S3DData::saturn_ring_png, S3DData::saturn_ring_pngSize, true);
        buildSky();

        for (auto& s : slots)
        {
            s.ball = em.create(); s.ring = em.create(); s.thinRing = em.create(); s.corona = em.create(); s.atmo = em.create();
            s.glowQuad = em.create();
            s.libStar = libStarMat->createInstance();
            s.glowMi = glowMat->createInstance();
            RenderableManager::Builder (1).boundingBox (quadMesh.box).material (0, s.glowMi)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
                .castShadows (false).receiveShadows (false).priority (6).build (*engine, s.glowQuad);
            s.coronaMi = coronaMat->createInstance();
            s.atmoMi = atmoMat->createInstance();
            s.sunGlowMi = sunGlowMat->createInstance();
            s.hole = em.create();
            s.holeMi = blackHoleMat->createInstance();
            s.holeMi->setParameter ("horizon", 0.14f);
            s.holeMi->setParameter ("intensity", 1.6f);
            s.holeMi->setParameter ("hotColor", float3 { 1.0f, 0.86f, 0.6f });
            s.holeMi->setParameter ("coolColor", float3 { 1.0f, 0.36f, 0.08f });
            RenderableManager::Builder (1).boundingBox (quadMesh.box).material (0, s.holeMi).culling (false)
                .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
                .castShadows (false).receiveShadows (false).priority (6).build (*engine, s.hole);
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

        // корабли: убершейдеры gltfio (для огней и сопел из GLB), корпус — свой материал libship
        names = new utils::NameComponentManager (em);
        gltfMats = gltfio::createUbershaderProvider (engine, UBERARCHIVE_DEFAULT_DATA, UBERARCHIVE_DEFAULT_SIZE);
        gltfLoader = gltfio::AssetLoader::create ({ engine, gltfMats, names });
        gltfRes = new gltfio::ResourceLoader ({ engine, nullptr, true });
        stbProvider = gltfio::createStbProvider (engine);
        gltfRes->addTextureProvider ("image/png", stbProvider);
        gltfRes->addTextureProvider ("image/jpeg", stbProvider);

        // небо библиотеки: плоскость на весь кадр (материал в координатах NDC), рисуется первой
        sky = em.create();
        skyMi = skyMat->createInstance();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, skyMi).culling (false).priority (0)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
            .castShadows (false).receiveShadows (false).build (*engine, sky);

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

        // кольца нот: лента (позиция, uv, uv1 = seed, цвет = tint + яркость), индексы — заранее на все кольца
        auto dynVb = [&] (uint32_t verts)
        {
            return VertexBuffer::Builder().vertexCount (verts).bufferCount (4)
                .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                .attribute (VertexAttribute::UV0, 1, VertexBuffer::AttributeType::FLOAT2)
                .attribute (VertexAttribute::UV1, 2, VertexBuffer::AttributeType::FLOAT2)
                .attribute (VertexAttribute::COLOR, 3, VertexBuffer::AttributeType::FLOAT4).build (*engine);
        };
        ringVb = dynVb (kRingVerts);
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
        ringMi = noteRingMat->createInstance();
        rings = em.create();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, ringMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, ringVb, ringIb, 0, 6)
            .castShadows (false).receiveShadows (false).build (*engine, rings);
        // оболочки: по плоскости (4 вершины) на кольцо
        shellVb = dynVb (kShellVerts);
        idx.clear();
        for (uint32_t r = 0; r < (uint32_t) kMaxRings; ++r)
            idx.insert (idx.end(), { r * 4, r * 4 + 1, r * 4 + 2, r * 4, r * 4 + 2, r * 4 + 3 });
        shellIb = IndexBuffer::Builder().indexCount ((uint32_t) idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (*engine);
        shellIb->setBuffer (*engine, copyOut (idx));
        shellMi = shellMat->createInstance();
        shellMi->setParameter ("rim", kShellRim);
        shells = em.create();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, shellMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, shellVb, shellIb, 0, 6)
            .castShadows (false).receiveShadows (false).build (*engine, shells);

        // свет корабля (канал 1, светит только кораблям): тёплый ключевой и холодный заполняющий
        shipKey = em.create();
        LightManager::Builder (LightManager::Type::DIRECTIONAL).color ({ 1.0f, 0.80f, 0.55f }).intensity (220000.0f)
            .direction ({ 0, -1, 0 }).castShadows (false).lightChannel (0, false).lightChannel (1, true).build (*engine, shipKey);
        shipFill = em.create();
        LightManager::Builder (LightManager::Type::DIRECTIONAL).color ({ 0.55f, 0.68f, 1.0f }).intensity (22000.0f)
            .direction ({ 0, 0, -1 }).castShadows (false).lightChannel (0, false).lightChannel (1, true).build (*engine, shipFill);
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
        for (auto& s : slots) unloadShip (s);
        delete gltfRes; gltfRes = nullptr;
        delete stbProvider; stbProvider = nullptr;
        if (gltfLoader) gltfio::AssetLoader::destroy (&gltfLoader);
        if (gltfMats) { gltfMats->destroyMaterials(); delete gltfMats; gltfMats = nullptr; }
        delete names; names = nullptr;
        for (auto& s : slots)
        {
            for (auto e : { s.ball, s.ring, s.thinRing, s.corona, s.atmo, s.glowQuad, s.hole }) { engine->destroy (e); em.destroy (e); }
            for (auto* mi : { s.planet, s.star, s.saturn, s.thin, s.coronaMi, s.atmoMi, s.libStar, s.glowMi, s.sunGlowMi, s.holeMi }) if (mi) engine->destroy (mi);
        }
        engine->destroy (rings); em.destroy (rings);
        if (ringMi) engine->destroy (ringMi);
        if (ringVb) engine->destroy (ringVb);
        if (ringIb) engine->destroy (ringIb);
        engine->destroy (shells); em.destroy (shells);
        if (shellMi) engine->destroy (shellMi);
        if (shellVb) engine->destroy (shellVb);
        if (shellIb) engine->destroy (shellIb);
        for (auto e : { shipKey, shipFill }) { engine->destroy (e); em.destroy (e); }

        engine->destroy (sky); em.destroy (sky);
        if (skyMi) engine->destroy (skyMi);
        if (envTex) engine->destroy (envTex);
        for (auto& [k, t] : fileTex) if (t) engine->destroy (t);
        fileTex.clear();
        engine->destroy (sun); em.destroy (sun);
        for (auto& l : starLights) { engine->destroy (l); em.destroy (l); }
        sphereMesh.destroy (*engine); saturnRingMesh.destroy (*engine); thinRingMesh.destroy (*engine); quadMesh.destroy (*engine);
        if (scene) { scene->setSkybox (nullptr); scene->setIndirectLight (nullptr); }
        if (view) view->setColorGrading (nullptr);
        if (libIbl) engine->destroy (libIbl);
        if (libIblTex) engine->destroy (libIblTex);
        if (aces) engine->destroy (aces);
        if (ibl) engine->destroy (ibl);
        if (skyWithSun) engine->destroy (skyWithSun);
        if (skyNoSun) engine->destroy (skyNoSun);
        for (auto* t : lookTex) if (t) engine->destroy (t);
        for (auto* t : lookGlow) if (t) engine->destroy (t);
        if (blackTex) engine->destroy (blackTex);
        if (flatNormalTex) engine->destroy (flatNormalTex);
        if (roughTex) engine->destroy (roughTex);
        for (auto* t : { sunTex, saturnRingTex, skyEquirect, skyCube, skyReflect }) if (t) engine->destroy (t);
        for (auto* m : { planetMat, starMat, ringMat, saturnRingMat, coronaMat, atmoMat, libStarMat, libShipMat, glowMat, skyMat,
                         shellMat, noteRingMat, trailMat, flameMat, softGlowMat, sunGlowMat, blackHoleMat })
            if (m) engine->destroy (m);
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

    // текстура из файла библиотеки (кэш на всё время жизни сцены)
    Texture* fileTexture (const juce::File& file, bool srgb)
    {
        if (file == juce::File()) return nullptr;
        const auto key = file.getFullPathName() + (srgb ? "|s" : "|l");
        if (auto it = fileTex.find (key); it != fileTex.end()) return it->second;
        juce::MemoryBlock mb;
        Texture* t = file.loadFileAsData (mb) ? loadTexture (*engine, mb.getData(), (int) mb.getSize(), srgb) : nullptr;
        fileTex[key] = t;
        return t;
    }

    // ── корабль: загрузить GLB, корпус — libship по картам из библиотеки, плоскости огней и сопел — из GLB ──
    void showShip (Slot& s, bool want)
    {
        if (s.ship.model == nullptr || want == s.ship.in) return;
        if (want) scene->addEntities (s.ship.model->getEntities(), s.ship.model->getEntityCount());
        else scene->removeEntities (s.ship.model->getEntities(), s.ship.model->getEntityCount());
        for (int k = 0; k < s.ship.flameCount; ++k) { if (want) scene->addEntity (s.ship.flames[k]); else scene->remove (s.ship.flames[k]); }
        if (want) scene->addEntity (s.ship.halo); else scene->remove (s.ship.halo);
        if (! want && s.ship.trailIn) { scene->remove (s.ship.trail); s.ship.trailIn = false; }
        s.ship.in = want;
    }

    void unloadShip (Slot& s)
    {
        if (s.ship.model == nullptr) return;
        showShip (s, false);
        gltfLoader->destroyAsset (s.ship.model);
        if (s.ship.hull) engine->destroy (s.ship.hull);
        auto& em = utils::EntityManager::get();
        for (int k = 0; k < s.ship.flameCount; ++k) { engine->destroy (s.ship.flames[k]); em.destroy (s.ship.flames[k]); engine->destroy (s.ship.flameMi[k]); }
        engine->destroy (s.ship.halo); em.destroy (s.ship.halo);
        if (s.ship.haloMi) engine->destroy (s.ship.haloMi);
        engine->destroy (s.ship.trail); em.destroy (s.ship.trail);
        if (s.ship.trailMi) engine->destroy (s.ship.trailMi);
        if (s.ship.trailVb) engine->destroy (s.ship.trailVb);
        if (s.ship.trailIb) engine->destroy (s.ship.trailIb);
        s.ship = {};
    }

    bool loadShip (Slot& s, int index, const celestial::Asset& a)
    {
        if (s.ship.model != nullptr && s.ship.asset == index) return true;
        unloadShip (s);
        juce::MemoryBlock mb;
        if (! a.glb.loadFileAsData (mb)) return false;
        auto* model = gltfLoader->createAsset (static_cast<const uint8_t*> (mb.getData()), (uint32_t) mb.getSize());
        if (model == nullptr) return false;
        gltfRes->loadResources (model);
        model->releaseSourceData();
        s.ship.model = model;
        s.ship.asset = index;
        auto& rm = engine->getRenderableManager();
        auto& tm = engine->getTransformManager();
        // корпус: узел *_BODY
        auto* hull = libShipMat->createInstance();
        auto tex = [&] (const juce::File& f, bool srgb, const char* name)
        {
            auto* t = f.existsAsFile() ? fileTexture (f, srgb) : nullptr;
            hull->setParameter (name, t != nullptr ? t : blackTex, repeatS);
        };
        tex (a.surface, true, "baseColorMap");
        tex (a.normal, false, "normalMap");
        tex (a.roughness, false, "roughnessMap");
        tex (a.metallic, false, "metallicMap");
        tex (a.emissive, true, "emissiveMap");
        if (a.rock) // у камня только карта цвета: нормаль — ровная, поверхность — матовая
        {
            hull->setParameter ("normalMap", flatNormalTex, repeatS);
            hull->setParameter ("roughnessMap", roughTex, repeatS);
        }
        hull->setParameter ("rimColor", float3 { a.rimColour[0], a.rimColour[1], a.rimColour[2] });
        s.ship.hull = hull;
        const auto* ents = model->getEntities();
        for (size_t k = 0; k < model->getEntityCount(); ++k)
        {
            const char* nm = model->getName (ents[k]);
            if (nm == nullptr || ! (juce::String (nm).endsWith ("_BODY") || juce::String (nm).contains ("_ROCK_"))) continue;
            if (juce::String (nm).contains ("_ROCK_")) s.ship.rocks.push_back (ents[k]);
            if (auto ri = rm.getInstance (ents[k]); ri.isValid())
            {
                for (size_t p = 0; p < rm.getPrimitiveCount (ri); ++p) rm.setMaterialInstanceAt (ri, p, hull);
                rm.setLightChannel (ri, 0, false); // корпус освещает свой свет (канал 1), как у друга
                rm.setLightChannel (ri, 1, true);
                rm.setCastShadows (ri, false);
            }
        }
        // огни и сопла: плоскости к камере вокруг своей точки (pivot — исходный перенос узла)
        for (const auto& b : a.billboards)
        {
            const auto e = model->getFirstEntityByName (b.node.toRawUTF8());
            if (e.isNull()) continue;
            Slot::Bill bill;
            bill.e = e;
            bill.kind = b.kind;
            bill.k = b.k;
            if (auto ti = tm.getInstance (e); ti.isValid())
            {
                const mat4f t = tm.getTransform (ti);
                bill.pivot = t[3].xyz;
            }
            if (auto ri = rm.getInstance (e); ri.isValid())
            {
                bill.mi = rm.getMaterialInstanceAt (ri, 0);
                bill.base = bill.mi->getParameter<float4> ("baseColorFactor");
            }
            s.ship.bills.push_back (bill);
        }
        // сопла: дальше всего вдоль выхлопа — оттуда начинается след; на каждое — факел
        const float3 back = a.hasBack ? float3 { a.back[0], a.back[1], a.back[2] } : float3 { 0, 0, -1 };
        auto& em = utils::EntityManager::get();
        float nozzle = -1e9f;
        for (const auto& bill : s.ship.bills)
            if (bill.kind == 0)
            {
                nozzle = std::max (nozzle, dot (bill.pivot, back));
                if (s.ship.flameCount < kMaxFlames)
                {
                    const int k = s.ship.flameCount++;
                    s.ship.flames[k] = em.create();
                    s.ship.flameMi[k] = flameMat->createInstance();
                    s.ship.flameMi[k]->setParameter ("tint", float3 { 0.12f, 0.72f, 1.0f });
                    s.ship.flameMi[k]->setParameter ("seed", 1.0f + (float) k * 2.3f);
                    RenderableManager::Builder (1).boundingBox (quadMesh.box).material (0, s.ship.flameMi[k]).culling (false)
                        .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
                        .castShadows (false).receiveShadows (false).build (*engine, s.ship.flames[k]);
                }
            }
        s.ship.nozzle = nozzle > -1e8f ? nozzle : 0.6f;
        s.ship.halo = em.create();
        s.ship.haloMi = softGlowMat->createInstance();
        s.ship.haloMi->setParameter ("tint", float3 { 0.72f, 0.86f, 1.0f });
        RenderableManager::Builder (1).boundingBox (quadMesh.box).material (0, s.ship.haloMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, quadMesh.vb, quadMesh.ib, 0, quadMesh.count)
            .castShadows (false).receiveShadows (false).priority (7).build (*engine, s.ship.halo);
        // след: лента до kMaxTrail точек (позиция, uv, цвет не нужен — материал свой)
        s.ship.trailVb = VertexBuffer::Builder().vertexCount ((uint32_t) kMaxTrail * 2).bufferCount (2)
            .attribute (VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
            .attribute (VertexAttribute::UV0, 1, VertexBuffer::AttributeType::FLOAT2).build (*engine);
        std::vector<uint32_t> idx;
        for (uint32_t k = 0; k + 1 < (uint32_t) kMaxTrail; ++k)
        {
            const uint32_t q = k * 2;
            idx.insert (idx.end(), { q, q + 2, q + 1, q + 1, q + 2, q + 3 });
        }
        s.ship.trailIb = IndexBuffer::Builder().indexCount ((uint32_t) idx.size()).bufferType (IndexBuffer::IndexType::UINT).build (*engine);
        s.ship.trailIb->setBuffer (*engine, copyOut (idx));
        s.ship.trailMi = trailMat->createInstance();
        s.ship.trailMi->setParameter ("hot", s.ship.flameCount > 0 ? 1.0f : 0.15f);
        s.ship.trail = em.create();
        RenderableManager::Builder (1).boundingBox ({ { -1e4f, -1e4f, -1e4f }, { 1e4f, 1e4f, 1e4f } })
            .material (0, s.ship.trailMi).culling (false)
            .geometry (0, RenderableManager::PrimitiveType::TRIANGLES, s.ship.trailVb, s.ship.trailIb, 0, 6)
            .castShadows (false).receiveShadows (false).build (*engine, s.ship.trail);
        return true;
    }

    // папку библиотеки сменили: всё, что настроено по ней, — заново
    void resetLibrary (int gen)
    {
        libGen = gen;
        for (auto& s : slots) { s.asset = -2; unloadShip (s); }
        engine->flushAndWait();
        for (auto& [k, t] : fileTex) if (t) engine->destroy (t);
        fileTex.clear();
        if (envTex) { engine->destroy (envTex); envTex = nullptr; }
        envLoaded = -1;
        if (skyIn) { scene->remove (sky); skyIn = false; }
        scene->setIndirectLight (ibl);
        if (libIbl) { engine->destroy (libIbl); libIbl = nullptr; }
        if (libIblTex) { engine->destroy (libIblTex); libIblTex = nullptr; }
    }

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
    const auto& lib = celestial::Library::get();
    const auto& tw = celestial::Visuals::get().tweaks;
    if (lib.generation() != d.libGen) d.resetLibrary (lib.generation());
    const bool libLook = lib.ok(); // есть библиотека — вид как в эталонной сцене друга
    if (libLook && d.libIbl == nullptr && d.libIblTex == nullptr)
    {
        // световое окружение друга (только освещает, на экране не видно)
        juce::MemoryBlock mb;
        if (lib.root().getChildFile ("exports/environments/lighting_space_studio_ibl.ktx").loadFileAsData (mb))
        {
            auto* bundle = new image::Ktx1Bundle (static_cast<const uint8_t*> (mb.getData()), (uint32_t) mb.getSize());
            float3 sh[9] {};
            const bool hasSh = bundle->getSphericalHarmonics (sh);
            d.libIblTex = ktxreader::Ktx1Reader::createTexture (d.engine, bundle, false); // bundle освободит сам
            if (d.libIblTex != nullptr)
            {
                auto ib = IndirectLight::Builder().reflections (d.libIblTex);
                if (hasSh) ib.irradiance (3, sh);
                d.libIbl = ib.intensity (5500.0f).build (*d.engine);
            }
        }
    }
    // общая тёмно-синяя заливка: сдвиг чёрного в синий в цветокоррекции (пересобирается, когда меняют ручку)
    if (std::abs (tw.wash - d.washApplied) > 1e-4f)
    {
        d.washApplied = tw.wash;
        const float k = juce::jlimit (0.0f, 1.0f, tw.wash);
        auto* cg = ColorGrading::Builder().toneMapping (ColorGrading::ToneMapping::ACES_LEGACY)
                       .slopeOffsetPower ({ 1.0f, 1.0f, 1.0f }, { 0.010f * k, 0.020f * k, 0.055f * k }, { 1.0f, 1.0f, 1.0f })
                       .build (*d.engine);
        if (cg != nullptr)
        {
            if (d.libLook) d.view->setColorGrading (cg);
            if (d.aces != nullptr) d.engine->destroy (d.aces);
            d.aces = cg;
        }
    }
    if (libLook != d.libLook)
    {
        d.libLook = libLook;
        d.view->setColorGrading (libLook ? d.aces : nullptr);
    }
    {
        View::BloomOptions bo;
        if (libLook)
        {
            bo.enabled = tw.bloom > 0.001f;
            bo.strength = tw.bloom;
            bo.levels = 7;
            bo.resolution = 512;
            bo.threshold = true;
            bo.highlight = 1000.0f;
            bo.blendMode = View::BloomOptions::BlendMode::ADD;
            bo.quality = View::QualityLevel::HIGH;
            // блики объектива (экранные): от ярких мест кадра — призраки и ореол
            const float fl = juce::jlimit (0.0f, 1.0f, tw.flare);
            bo.lensFlare = fl > 0.01f;
            bo.starburst = fl > 0.01f;
            bo.chromaticAberration = 0.01f;
            bo.ghostCount = 4;
            bo.ghostSpacing = 0.6f;
            bo.ghostThreshold = 10.0f - 9.3f * fl;
            bo.haloThreshold = 10.0f - 9.3f * fl;
            bo.haloThickness = 0.1f;
            bo.haloRadius = 0.4f;
            View::VignetteOptions vo;
            vo.enabled = tw.vignette > 0.01f;
            vo.midPoint = 1.0f - 0.6f * juce::jlimit (0.0f, 1.0f, tw.vignette);
            vo.roundness = 0.5f;
            vo.feather = 0.75f;
            d.view->setVignetteOptions (vo);
            // общий туман по глубине: холодная дымка, которая слегка съедает дальнее и собирает сцену в одно пространство
            View::FogOptions fo;
            fo.enabled = tw.fog > 0.001f;
            fo.distance = juce::jmax (0.0f, tw.fogStart);
            fo.density = 0.012f * tw.fog;
            fo.height = 0.0f;
            fo.heightFalloff = 0.0f;
            // яркость цвета — в единицах сцены (экспозиция — под свет звезды): иначе туман только затемняет
            fo.color = LinearColor { 0.10f, 0.14f, 0.24f } * (60.0f * juce::jmax (0.0f, tw.fogLum));
            fo.maximumOpacity = 0.75f;
            fo.cutOffDistance = 3000.0f; // небо туманом не закрывается
            d.view->setFogOptions (fo);
        }
        else
        {
            bo.enabled = L.bloom > 0.001f;
            bo.strength = L.bloom;
            bo.levels = (uint8_t) juce::jlimit (1, 11, juce::roundToInt (L.bloomLevels));
            bo.threshold = L.bloomThreshold;
            bo.lensFlare = L.lensFlare;
        }
        d.view->setBloomOptions (bo);
        d.camera->setExposure (16.0f, 1.0f / 125.0f, libLook ? 100.0f : juce::jlimit (10.0f, 3200.0f, L.iso));
        IndirectLight* want = libLook && d.libIbl != nullptr ? d.libIbl : d.ibl;
        if (d.scene->getIndirectLight() != want) d.scene->setIndirectLight (want);
        if (d.libIbl != nullptr) d.libIbl->setIntensity (tw.ibl * 1000.0f);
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
    d.holeHalf = 0.0f;
    // базис камеры в мире Filament: вправо, вверх, назад (от цели к камере)
    float3 camRight, camUp, camBack;
    {
        const mat4 cm = d.camera->getModelMatrix();
        camRight = normalize (float3 { (float) cm[0][0], (float) cm[0][1], (float) cm[0][2] });
        camUp = normalize (float3 { (float) cm[1][0], (float) cm[1][1], (float) cm[1][2] });
        camBack = normalize (float3 { (float) cm[2][0], (float) cm[2][1], (float) cm[2][2] });
    }

    // ── тела ──
    auto& tm = d.engine->getTransformManager();
    auto& rm = d.engine->getRenderableManager();
    auto& lm = d.engine->getLightManager();
    int stars = 0;

    // звёзды: яркость — чтобы самое дальнее тело было освещено как днём (110 000 лк). Ближние к звезде
    // планеты получили бы в (d_far / d)² раз больше и засветились ярче самой звезды — им albedo < 1.
    // вид друга: у планеты 1.4·10⁸ лм с 6.3 единиц ≈ 280 000 лк — столько у самого дальнего тела
    const double kDayLux = libLook ? 280000.0 * tw.starLight : L.dayLux;
    const double kLightMul = libLook ? 1.0 : L.lightMul;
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
            starCd[nStars++] = kDayLux * kLightMul * reach * reach;
        }
    auto albedoAt = [&] (float3 p)
    {
        double lux = 0;
        for (int k = 0; k < nStars; ++k)
        {
            const double dd = std::max (1e-3, (double) length (p - starPos[k]));
            lux += starCd[k] / (dd * dd);
        }
        return nStars > 0 && lux > kDayLux * kLightMul ? (float) (kDayLux * kLightMul / lux) : 1.0f;
    };

    if (d.startTime < 0) d.startTime = f.time;
    const float tAnim = (float) (f.time - d.startTime); // время анимации материалов: от создания сцены (точность float)

    // поворот плоскости лицом к камере (её +Z — на камеру)
    auto faceCamera = [&] (float3 pos)
    {
        float3 fwd = eye - pos;
        fwd = length (fwd) > 1e-5f ? normalize (fwd) : float3 { 0, 0, 1 };
        // опора — «верх» камеры: с мировой вертикалью при виде почти сверху плоскость перескакивала на четверть
        // оборота (ореол атмосферы «перещёлкивался»), когда взгляд проходил порог
        float3 upV = camUp;
        if (length (cross (upV, fwd)) < 1e-3f) upV = camRight;
        const float3 right = normalize (cross (upV, fwd)), up2 = cross (fwd, right);
        return mat4f { float4 { right, 0 }, float4 { up2, 0 }, float4 { fwd, 0 }, float4 { 0, 0, 0, 1 } };
    };

    bool shipLit = false; // свет корабля настроен (по первому кораблю)

    // атмосфера планеты внутри края диска: откуда свет (ближняя звезда или далёкое солнце) и цвет свечения
    // Направление от тела к свету звёзд. Не «ближайшая звезда»: когда тело проходит между звёздами, ближайшая меняется
    // скачком и блик/ореол атмосферы перещёлкивался. Смесь направлений с весом 1/d⁴ — почти та же ближайшая звезда,
    // но переход плавный.
    auto toStarLight = [&] (float3 pos, float3 fallback)
    {
        float3 sum { 0, 0, 0 };
        for (int k = 0; k < nStars; ++k)
        {
            const float3 v = starPos[k] - pos;
            const float d2 = dot (v, v);
            if (d2 < 1e-8f) continue;
            sum += v * (1.0f / (d2 * d2 * std::sqrt (d2)));
        }
        return length (sum) > 1e-12f ? normalize (sum) : fallback;
    };
    auto setPlanetAtmo = [&] (Impl::Slot& s, float3 pos, const celestial::Asset* A, float atmoK)
    {
        const float3 toL = toStarLight (pos, -normalize (mirror (f.sunDir)));
        s.planet->setParameter ("lightDir", toL);
        // контровой свет: камера смотрит на планету навстречу свету
        const float3 look = pos - eye;
        const float cb = length (look) > 1e-4f ? dot (normalize (look), toL) : 0.0f;
        const float bk = juce::jlimit (0.0f, 1.0f, (cb - 0.15f) / 0.75f);
        s.planet->setParameter ("back", bk * bk * (3.0f - 2.0f * bk) * juce::jlimit (0.0f, 1.0f, tw.atmoBack));
        s.planet->setParameter ("atmoInner", tw.atmoInner * atmoK);
        s.planet->setParameter ("termSoft", tw.termSoft);
        s.planet->setParameter ("night", tw.night);
        s.planet->setParameter ("atmoColor", A != nullptr ? float3 { A->glowColour[0], A->glowColour[1], A->glowColour[2] }
                                                          : float3 { 0.6f, 0.75f, 1.0f });
    };
    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto& s = d.slots[i];
        if (i >= f.bodyCount)
        {
            d.show (s.ball, s.ballIn, false); d.show (s.ring, s.ringIn, false); d.show (s.thinRing, s.thinIn, false);
            d.show (s.corona, s.coronaIn, false); d.show (s.atmo, s.atmoIn, false); d.show (s.glowQuad, s.glowIn, false);
            d.showShip (s, false);
            continue;
        }
        const auto& b = f.bodies[i];
        const float3 pos = mirror (b.pos);
        const float3 col { b.colour[0], b.colour[1], b.colour[2] };
        const auto ri = rm.getInstance (s.ball);
        const celestial::Asset* A = b.asset >= 0 && b.asset < (int) lib.assets.size() ? &lib.assets[(size_t) b.asset] : nullptr;
        const bool shipAsset = A != nullptr && A->cat == celestial::Cat::Ship && d.loadShip (s, b.asset, *A);
        if (A != nullptr && A->cat == celestial::Cat::Ship && ! shipAsset) A = nullptr; // не загрузился — прежний вид
        if (! shipAsset) d.showShip (s, false);
        const bool holeAsset = A != nullptr && A->hole;
        if (! holeAsset) d.show (s.hole, s.holeIn, false);
        const int asset = A != nullptr ? b.asset : -1;
        const bool reconfigure = s.asset != asset || ! s.ballIn;
        float3 lightCol = col * 0.4f + float3 { 0.6f, 0.56f, 0.5f };

        if (shipAsset)
        {
            // ── корабль (как в эталонной сцене друга): носом по ходу, верх довёрнут к камере на 35° ──
            auto& sh = s.ship;
            const float shipScale = b.radius;                   // модель: длина 2 → 2 радиуса тела
            const float k75 = shipScale / 0.75f;                // у друга корабль в масштабе 0.75 — его числа × k75
            const float3 want = mirror (b.dir);
            if (length (want) > 1e-6f)
            {
                // разворот — плавной дугой: при резкой смене курса (остриё траектории) нос доворачивается за ~полсекунды,
                // а при развороте «назад» идёт вбок по дуге, а не проскакивает через ноль
                float3 w = normalize (want);
                if (dot (w, sh.heading) < -0.6f)
                {
                    float3 side = cross (float3 { 0, 1, 0 }, sh.heading);
                    if (length (side) < 1e-4f) side = float3 { 1, 0, 0 };
                    w = normalize (w + normalize (side) * 1.2f);
                }
                sh.heading = normalize (sh.heading + (w - sh.heading) * 0.07f);
            }
            const float3 F = A->hasForward ? normalize (float3 { A->forward[0], A->forward[1], A->forward[2] })
                         : A->hasBack ? -normalize (float3 { A->back[0], A->back[1], A->back[2] }) : float3 { 0, 0, 1 };
            float3 Um = std::abs (F.y) > 0.9f ? float3 { 0, 0, 1 } : float3 { 0, 1, 0 };
            Um = normalize (Um - F * dot (Um, F));
            const float3 D = length (sh.heading) > 1e-4f ? normalize (sh.heading) : float3 { 1, 0, 0 };
            float3 U0 = std::abs (D.y) > 0.98f ? float3 { 1, 0, 0 } : float3 { 0, 1, 0 };
            U0 = normalize (U0 - D * dot (U0, D));
            float3 Bc = camBack - D * dot (camBack, D) - U0 * dot (camBack, U0);
            const float roll = 35.0f * juce::MathConstants<float>::pi / 180.0f;
            const float3 Uw = length (Bc) > 1e-4f ? normalize (U0 * std::cos (roll) + normalize (Bc) * std::sin (roll)) : U0;
            mat3f W { D, Uw, cross (D, Uw) };
            if (b.drift) // спутник: постоянный наклон и медленное вращение вокруг вертикали — без разворотов по ходу
            {
                const float ang = tAnim * 0.12f + (float) i * 1.7f;
                const float3 Dd { std::cos (ang), 0.0f, std::sin (ang) };
                const float3 Ud = normalize (float3 { -0.34f * std::sin (ang), 0.94f, 0.34f * std::cos (ang) });
                const float3 Dn = normalize (Dd - Ud * dot (Dd, Ud));
                W = mat3f { Dn, Ud, cross (Dn, Ud) };
            }
            if (A->rock) // камень: медленно кувыркается вокруг двух осей
                W = mat3f::rotation (tAnim * 0.33f + (float) i * 1.3f, normalize (float3 { 0.3f, 1.0f, 0.2f }))
                  * mat3f::rotation (tAnim * 0.19f, float3 { 1.0f, 0.0f, 0.0f });
            const mat3f M { F, Um, cross (F, Um) };
            const mat3f R3 = W * transpose (M);
            const mat4f R (R3);
            const mat4f Mship = mat4f::translation (pos) * R * mat4f::scaling (float3 { shipScale });
            if (sh.rocks.size() >= 2)
            {
                // пара камней: большой и малый кружат вокруг общего центра (на лету выходит спираль), каждый кувыркается;
                // остальные камни группы спрятаны. Те же числа — в SceneView::rockPair (вырезы в хвосте кометы).
                tm.setTransform (tm.getInstance (sh.model->getRoot()), mat4f::translation (pos) * mat4f::scaling (float3 { shipScale }));
                const float ca = std::cos (b.rockAngle), sa = std::sin (b.rockAngle);
                const float3 orbit { -ca, sa * 0.55f, sa * 0.835f }; // мир Filament — отражение по X
                const float orb[2] { 0.45f, -0.95f }, sc[2] { 0.62f, 0.42f };
                for (size_t k = 0; k < sh.rocks.size(); ++k)
                {
                    const auto ti = tm.getInstance (sh.rocks[k]);
                    if (! ti.isValid()) continue;
                    if (k >= 2) { tm.setTransform (ti, mat4f::translation (float3 { 0, 0, 0 }) * mat4f::scaling (float3 { 1e-4f })); continue; }
                    const mat3f tumble = mat3f::rotation (tAnim * (0.5f + 0.3f * (float) k) + (float) k * 2.0f, normalize (float3 { 0.3f, 1.0f, 0.2f + 0.5f * (float) k }))
                                       * mat3f::rotation (tAnim * 0.27f, float3 { 1.0f, 0.0f, 0.0f });
                    tm.setTransform (ti, mat4f::translation (orbit * orb[k]) * mat4f (tumble) * mat4f::scaling (float3 { sc[k] }));
                }
            }
            else
            tm.setTransform (tm.getInstance (sh.model->getRoot()), Mship);
            sh.hull->setParameter ("rimColor", A->rock ? float3 { A->rimColour[0], A->rimColour[1], A->rimColour[2] } : float3 { 0.62f, 0.86f, 1.0f });
            sh.hull->setParameter ("rimStrength", A->rimStrength * tw.rimK);
            sh.hull->setParameter ("rimPower", A->rimPower);
            sh.hull->setParameter ("selfIllum", tw.selfIllum);
            sh.hull->setParameter ("emissiveStrength", A->emissiveStrength);
            // огни: красный и зелёный «дышат» в противофазе, белый — мягкая двойная вспышка; плоскости растут, пока горят
            const float slowN = 0.5f + 0.5f * std::sin (tAnim * 1.9f);
            const float phN = std::fmod (tAnim * 0.62f, 1.0f);
            auto bump = [&] (float c0) { const float x = (phN - c0) / 0.055f; return std::exp (-x * x); };
            const float strobeN = std::min (1.0f, bump (0.14f) + 0.8f * bump (0.34f));
            const float navSize[3] { 1.0f + 1.2f * slowN * slowN, 1.0f + 1.2f * (1 - slowN) * (1 - slowN), 0.9f + 2.4f * strobeN };
            const float slow = 0.12f + 0.88f * slowN * slowN, slow2 = 0.12f + 0.88f * (1 - slowN) * (1 - slowN), strobe = 0.04f + 2.0f * strobeN;
            const float eg = tw.engine * (1.0f + 0.07f * std::sin (tAnim * 31.0f) + 0.05f * std::sin (tAnim * 17.3f));
            const mat4f faceLocal = transpose (R) * faceCamera (pos); // гасим поворот корабля, поворачиваем к камере
            for (auto& bill : sh.bills)
            {
                const float k = bill.kind == 0 ? 1.0f : navSize[(bill.kind - 1) % 3];
                tm.setTransform (tm.getInstance (bill.e), mat4f::translation (bill.pivot) * faceLocal * mat4f::scaling (float3 { k, k, 1 }));
                if (bill.mi == nullptr) continue;
                const float nv = tw.nav;
                float4 c4 { eg, eg, eg, 1 };
                if (bill.kind == 1) c4 = { nv * slow, 0.10f * nv * slow, 0.08f * nv * slow, 1 };
                if (bill.kind == 2) c4 = { 0.10f * nv * slow2, nv * slow2, 0.25f * nv * slow2, 1 };
                if (bill.kind == 3) c4 = { nv * strobe, nv * strobe, nv * strobe, 1 };
                bill.mi->setParameter ("baseColorFactor", RgbaType::LINEAR, c4);
            }
            // мягкая подсветка за кораблём: дальше от камеры, сторона 4.2 масштаба корабля
            {
                const float3 hp = pos - camBack * (1.5f * k75);
                tm.setTransform (tm.getInstance (sh.halo), mat4f::translation (hp) * faceCamera (hp)
                                                               * mat4f::scaling (float3 { 2.1f * shipScale, 2.1f * shipScale, 1 }));
                sh.haloMi->setParameter ("intensity", A->rock ? tw.halo * 0.25f : tw.halo);
            }
            // факелы: плоскости вдоль выхлопа от каждого сопла, развёрнуты к камере
            const float3 backM = A->hasBack ? float3 { A->back[0], A->back[1], A->back[2] } : -F;
            const float3 backW = normalize (R3 * backM);
            {
                const float fl = tw.flameLen * k75, fw = 0.50f * k75;
                int fi = 0;
                for (const auto& bill : sh.bills)
                {
                    if (bill.kind != 0 || fi >= sh.flameCount) continue;
                    const float3 p = (Mship * float4 { bill.pivot, 1 }).xyz;
                    float3 side = cross (normalize (eye - p), backW);
                    side = length (side) > 1e-5f ? normalize (side) : float3 { 0, 1, 0 };
                    const float3 nrm = cross (backW, side);
                    const float3 cc = p + backW * (fl / 2 - 0.05f * k75);
                    // наша плоскость — ±1 (у друга ±0.5): половина длины и ширины
                    const mat4f m { float4 { backW * (fl * 0.5f), 0 }, float4 { side * (fw * 0.5f), 0 }, float4 { nrm, 0 }, float4 { cc, 1 } };
                    tm.setTransform (tm.getInstance (sh.flames[fi]), m);
                    sh.flameMi[fi]->setParameter ("intensity", tw.flame);
                    sh.flameMi[fi]->setParameter ("time", tAnim);
                    ++fi;
                }
            }
            // след: лента по пройденному пути, от сопел назад; ширина и шаг узора — как у друга (в длинах корабля)
            {
                const float3 start = pos + backW * (sh.nozzle * shipScale - 0.04f * k75);
                const float Lref = 2.0f * juce::MathConstants<float>::pi * 9.6f * k75; // у друга — вся орбита радиуса 9.6
                std::vector<float3> pts;
                pts.reserve ((size_t) std::min (b.trailCount + 1, kMaxTrail));
                pts.push_back (start);
                const float skip = length (start - pos);
                float total = 0;
                for (int k = 0; k < b.trailCount && (int) pts.size() < kMaxTrail; ++k)
                {
                    const float3 q = mirror (b.trail[k].data());
                    if (length (q - pos) <= skip && total == 0) continue; // ещё за соплами
                    const float seg = length (q - pts.back());
                    if (seg < 1e-5f) continue;
                    if (total + seg > Lref) break;
                    total += seg;
                    pts.push_back (q);
                }
                const int n = (int) pts.size();
                if (n >= 2 && tw.trail > 0 && ! A->rock)
                {
                    auto* vp = new float3[(size_t) n * 2];
                    auto* vu = new float2[(size_t) n * 2];
                    float acc = 0;
                    for (int k = 0; k < n; ++k)
                    {
                        if (k > 0) acc += length (pts[(size_t) k] - pts[(size_t) k - 1]);
                        const float u = acc / Lref;
                        const float3 tg = normalize (k + 1 < n ? pts[(size_t) k + 1] - pts[(size_t) k] : pts[(size_t) k] - pts[(size_t) k - 1]);
                        float3 side = cross (tg, float3 { 0, 1, 0 });            // лента лежит в плоскости орбиты, как у друга
                        if (length (side) < 1e-3f) side = cross (tg, camBack);
                        side = normalize (side);
                        const float half = k75 * (0.0307f + 0.2496f * std::exp (-u / 0.0119f) + 0.0676f * std::exp (-u / 0.06f));
                        vp[k * 2] = pts[(size_t) k] - side * half;      vu[k * 2] = { u, 0 };
                        vp[k * 2 + 1] = pts[(size_t) k] + side * half;  vu[k * 2 + 1] = { u, 1 };
                    }
                    sh.trailVb->setBufferAt (*d.engine, 0, backend::BufferDescriptor (vp, (size_t) n * 2 * sizeof (float3),
                        [] (void* x, size_t, void*) { delete[] static_cast<float3*> (x); }));
                    sh.trailVb->setBufferAt (*d.engine, 1, backend::BufferDescriptor (vu, (size_t) n * 2 * sizeof (float2),
                        [] (void* x, size_t, void*) { delete[] static_cast<float2*> (x); }));
                    rm.setGeometryAt (rm.getInstance (sh.trail), 0, RenderableManager::PrimitiveType::TRIANGLES, sh.trailVb, sh.trailIb,
                                      0, (size_t) (n - 1) * 6);
                    sh.trailMi->setParameter ("intensity", tw.trail);
                    sh.trailMi->setParameter ("time", tAnim);
                    sh.trailMi->setParameter ("uEnd", std::min (0.97f, acc / Lref));
                    if (! sh.trailIn) { d.scene->addEntity (sh.trail); sh.trailIn = true; }
                }
                else if (sh.trailIn) { d.scene->remove (sh.trail); sh.trailIn = false; }
            }
            // свет корабля: ключевой — со стороны ближней звезды, но сверху; заполняющий — от камеры
            if (! shipLit)
            {
                shipLit = true;
                float3 toShip = -camBack;
                float best = 1e30f;
                for (int j = 0; j < f.bodyCount; ++j)
                    if (f.bodies[j].kind == Kind::Star)
                    {
                        const float3 q = mirror (f.bodies[j].pos);
                        const float dd = length (pos - q);
                        if (dd < best && dd > 1e-4f) { best = dd; toShip = pos - q; }
                    }
                toShip.y = 0;
                toShip = length (toShip) > 1e-4f ? normalize (toShip) : float3 { 1, 0, 0 };
                lm.setDirection (lm.getInstance (d.shipKey), normalize (float3 { toShip.x * 0.45f, -0.80f, toShip.z * 0.45f }));
                lm.setIntensity (lm.getInstance (d.shipKey), tw.shipKey * 1000.0f);
                lm.setDirection (lm.getInstance (d.shipFill), normalize (camRight * -0.25f + camUp * -0.25f + camBack * -0.93f));
                lm.setIntensity (lm.getInstance (d.shipFill), tw.shipFill * 1000.0f);
            }
            d.showShip (s, true);
            d.show (s.ball, s.ballIn, false);
            d.show (s.glowQuad, s.glowIn, false);
            d.show (s.corona, s.coronaIn, false);
            d.show (s.atmo, s.atmoIn, false);
            d.show (s.ring, s.ringIn, false);
            d.show (s.thinRing, s.thinIn, false);
        }
        else if (holeAsset)
        {
            // ── чёрная дыра: плоскость к камере; радиус тела — половина диска аккреции (тень — около трети радиуса) ──
            const float half = b.radius * 3.0f;
            const float3 hp = pos + camBack * (b.radius * 0.6f);
            // по вертикали плоскость перевёрнута: UV нашей плоскости идут снизу вверх, а материал ждёт сверху вниз —
            // иначе ближняя сторона диска ложилась поверх тени сверху, а не снизу
            tm.setTransform (tm.getInstance (s.hole), mat4f::translation (hp) * faceCamera (hp) * mat4f::scaling (float3 { half, -half, 1 }));
            if (half > d.holeHalf) { d.holeHalf = half; d.holePos = pos; d.holeEye = eye; }
            s.holeMi->setParameter ("time", tAnim);
            s.holeMi->setParameter ("tilt", std::max (0.10f, std::asin (juce::jlimit (0.0f, 1.0f, std::abs (camBack.y)))));
            d.show (s.hole, s.holeIn, true);
            d.show (s.ball, s.ballIn, false);
            d.show (s.glowQuad, s.glowIn, false);
            d.show (s.corona, s.coronaIn, false);
            d.show (s.atmo, s.atmoIn, false);
            d.show (s.ring, s.ringIn, false);
            d.show (s.thinRing, s.thinIn, false);
        }
        else if (A != nullptr)
        {
            // ── ассет библиотеки: звезда или планета + свечение на плоскости к камере ──
            const bool isStar = A->cat == celestial::Cat::Star;
            if (reconfigure)
            {
                rm.setMaterialInstanceAt (ri, 0, isStar ? s.libStar : s.planet);
                // тени от точечного света звезды резали планеты прямой границей (половина диска — чёрная): тел здесь
                // немного, затмения редки — планеты не отбрасывают и не принимают тени, день/ночь даёт сам свет
                rm.setCastShadows (ri, false);
                rm.setReceiveShadows (ri, false);
                if (auto* t = d.fileTexture (A->surface, true)) (isStar ? s.libStar : s.planet)->setParameter (isStar ? "surface" : "map", t, d.repeatS);
                if (! isStar)
                {
                    s.planet->setParameter ("wrapK", 0.0f);
                    s.planet->setParameter ("wrapDir", float3 { 0, -1, 0 });
                    s.planet->setParameter ("wrapColor", float3 { 0, 0, 0 });
                    s.planet->setParameter ("emissiveMap", d.blackTex, d.repeatS);
                    s.planet->setParameter ("emissiveStrength", 0.0f);
                    s.planet->setParameter ("roughness", 0.9f);
                }
                if (auto* t = d.fileTexture (A->glow, true)) s.glowMi->setParameter ("map", t, d.clampS);
            }
            if (isStar)
            {
                auto* mi = s.libStar;
                mi->setParameter ("time", tAnim + (float) i * 37.0f);
                mi->setParameter ("intensity", A->intensity * tw.starK);
                mi->setParameter ("flow", A->flow * juce::jmax (0.0f, tw.starFlow));
                mi->setParameter ("speed", A->speed);
                mi->setParameter ("limb", juce::jlimit (0.0f, 1.0f, A->limb * tw.starLimb));
                mi->setParameter ("inner", tw.starInner);
                mi->setParameter ("texMix", float3 { juce::jlimit (0.0f, 2.0f, tw.starTex), tw.starGain, juce::jmax (0.2f, tw.starGamma) });
                mi->setParameter ("warm", juce::jlimit (0.0f, 1.5f, tw.starWarm));
                mi->setParameter ("contrast", A->contrast * juce::jmax (0.05f, tw.starContrast));
                {
                    const float lift = juce::jlimit (0.0f, 1.0f, tw.starLift);
                    mi->setParameter ("rampDark", float3 { A->ramp[0][0] + (A->ramp[1][0] - A->ramp[0][0]) * lift,
                                                           A->ramp[0][1] + (A->ramp[1][1] - A->ramp[0][1]) * lift,
                                                           A->ramp[0][2] + (A->ramp[1][2] - A->ramp[0][2]) * lift });
                }
                mi->setParameter ("rampCell", float3 { A->ramp[1][0], A->ramp[1][1], A->ramp[1][2] });
                mi->setParameter ("rampBright", float3 { A->ramp[2][0], A->ramp[2][1], A->ramp[2][2] });
                mi->setParameter ("rampHot", float3 { A->ramp[3][0], A->ramp[3][1], A->ramp[3][2] });
                lightCol = float3 { 0.55f, 0.55f, 0.55f } + 0.45f * float3 { A->glowColour[0], A->glowColour[1], A->glowColour[2] };
            }
            else
            {
                s.planet->setParameter ("albedo", albedoAt (pos));
                s.planet->setParameter ("selfIllum", b.selfIllum);
                s.planet->setParameter ("desat", juce::jlimit (0.0f, 1.0f, tw.mono));
                s.planet->setParameter ("dim", juce::jmax (0.0f, tw.bodyDim));
                setPlanetAtmo (s, pos, A, b.atmo);
                s.planet->setParameter ("time", tAnim);
                // мягкий терминатор (у друга — свет «wrap»): направление от звезды, повёрнутое на ~50° к камере
                float3 sp { 1, 0, 0 };
                float best = 1e30f;
                for (int j = 0; j < f.bodyCount; ++j)
                    if (f.bodies[j].kind == Kind::Star)
                    {
                        const float3 q = mirror (f.bodies[j].pos);
                        const float dd = length (pos - q);
                        if (dd < best && dd > 1e-4f) { best = dd; sp = (pos - q) / dd; }
                    }
                float3 backH = camBack - float3 { 0, 1, 0 } * camBack.y;
                backH = length (backH) > 1e-4f ? normalize (backH) : float3 { 0, 0, 1 };
                sp = float3 { sp.x, 0, sp.z };
                sp = length (sp) > 1e-4f ? normalize (sp) : float3 { 1, 0, 0 };
                const float cw = std::cos (50.0f * juce::MathConstants<float>::pi / 180.0f), sw = std::sin (50.0f * juce::MathConstants<float>::pi / 180.0f);
                const float3 wd = normalize (sp * cw - backH * (sw + 0.35f) + float3 { 0, -0.15f, 0 });
                s.planet->setParameter ("wrapDir", wd);
                s.planet->setParameter ("wrapColor", float3 { 0.80f, 0.72f, 1.0f });
                // у друга 0.42 × 1.4·10⁸ / 400 лк; в экранных единицах при его экспозиции — ≈ 2.83 × term
                s.planet->setParameter ("wrapK", nStars > 0 ? 2.83f * tw.term : 0.0f);
            }
            const bool hasGlow = A->glow != juce::File() && (isStar ? tw.coronaK : tw.atmoK * b.atmo) > 0.001f;
            if (hasGlow)
            {
                const bool softHalo = ! isStar && tw.atmoSoft > 0.5f;
                s.glowMi->setParameter ("tint", softHalo ? float3 { A->glowColour[0], A->glowColour[1], A->glowColour[2] } : float3 { 1, 1, 1 });
                s.glowMi->setParameter ("soft", softHalo ? 1.0f : 0.0f);
                s.glowMi->setParameter ("edge", isStar ? 0.0f : tw.atmoEdge);
                // атмосфера планеты — только снаружи диска: текстура свечения не должна ложиться на саму планету
                s.glowMi->setParameter ("hole", isStar ? 0.0f : 0.5f / std::max (1.0f, A->glowScale));
                const mat4f face = faceCamera (pos);
                // ореол атмосферы ярче со стороны света (ближняя звезда или далёкое солнце), с теневой — гаснет
                float3 shade { 0.0f, 0.0f, 0.0f };
                if (! isStar && tw.atmoShade > 0.0f)
                {
                    const float3 toLight = toStarLight (pos, -normalize (mirror (f.sunDir)));
                    const float2 inPlane { dot (toLight, face[0].xyz), dot (toLight, face[1].xyz) };
                    const float len = length (inPlane);
                    if (len > 1e-3f) shade = float3 { inPlane.x / len, inPlane.y / len, tw.atmoShade * std::min (1.0f, len * 6.0f) };
                }
                // контровой свет (свет за планетой): ореол горит по всему ободу и ярче; свет со стороны камеры — слабее
                float glowBack = 0.0f, glowFront = 0.0f;
                if (! isStar)
                {
                    const float3 toL = toStarLight (pos, -normalize (mirror (f.sunDir)));
                    const float3 look = pos - eye;
                    const float cb = length (look) > 1e-4f ? dot (normalize (look), toL) : 0.0f;
                    const float bk = juce::jlimit (0.0f, 1.0f, (cb - 0.15f) / 0.75f);
                    glowBack = bk * bk * (3.0f - 2.0f * bk) * juce::jlimit (0.0f, 1.0f, tw.atmoBack);
                    glowFront = juce::jlimit (0.0f, 1.0f, (-cb - 0.3f) / 0.6f) * juce::jlimit (0.0f, 1.0f, tw.atmoBack);
                }
                s.glowMi->setParameter ("intensity", A->glowK * (isStar ? tw.coronaK : tw.atmoK * b.atmo) * (1.0f + 0.35f * glowBack) * (1.0f - 0.5f * glowFront));
                s.glowMi->setParameter ("shade", shade);
                s.glowMi->setParameter ("desat", isStar ? 0.0f : juce::jlimit (0.0f, 1.0f, tw.mono));
                tm.setTransform (tm.getInstance (s.glowQuad), mat4f::translation (pos) * face
                                                                  * mat4f::scaling (float3 { A->glowScale * b.radius }));
            }
            d.show (s.glowQuad, s.glowIn, hasGlow);
            // рассеянное свечение: у звезды — плотное ядро у диска и широкий ореол; у планеты — большой слабый ореол
            // её цвета. Рисуется поверх всего (как свечение в объективе): тела в него не «ныряют».
            const bool sunGlow = isStar ? tw.sunGlow > 0.001f : tw.planetHalo > 0.001f;
            if (sunGlow)
            {
                const float size = std::max (1.5f, isStar ? tw.sunGlowSize : tw.planetHaloSize);
                rm.setMaterialInstanceAt (rm.getInstance (s.corona), 0, s.sunGlowMi);
                s.sunGlowMi->setParameter ("tint", float3 { A->glowColour[0], A->glowColour[1], A->glowColour[2] });
                s.sunGlowMi->setParameter ("intensity", isStar ? tw.sunGlow : tw.planetHalo);
                s.sunGlowMi->setParameter ("tight", isStar ? tw.sunCore : 0.6f);
                // на сам диск свечение не ложится (иначе поверхность выцветает): у звезды — только на самый край
                s.sunGlowMi->setParameter ("hole", 1.0f / size);
                const mat4f gface = faceCamera (pos);
                // тела ближе к камере, чем источник, закрывают его свечение (до четырёх): диск тела — на плоскости
                // свечения, по лучу от камеры. Сила — плавно по мере выхода тела вперёд (на глубине его диаметра).
                {
                    const float3 nrm = gface[2].xyz; // на камеру
                    const float D = std::max (1e-3f, dot (eye - pos, nrm));
                    float4 occ[4] { { 0, 0, 1, 0 }, { 0, 0, 1, 0 }, { 0, 0, 1, 0 }, { 0, 0, 1, 0 } };
                    int no = 0;
                    for (int q = 0; q < f.bodyCount && no < 4; ++q)
                    {
                        if (q == i) continue;
                        if (const int qa = f.bodies[q].asset; qa >= 0 && qa < (int) lib.assets.size() && lib.assets[(size_t) qa].cat == celestial::Cat::Ship)
                            continue; // корабль — не шар: круглая «дыра» в свечении выглядела тёмной плашкой за ним
                        const float3 pq = mirror (f.bodies[q].pos);
                        const float rq = std::max (1e-3f, f.bodies[q].radius);
                        const float ahead = dot (pq - pos, nrm);               // > 0 — тело ближе к камере
                        const float k = juce::jlimit (0.0f, 1.0f, (ahead + rq) / (2.0f * rq));
                        if (k <= 0.0f) continue;
                        const float dq = dot (eye - pq, nrm);
                        if (dq < 1e-3f) continue;
                        const float3 onPlane = eye + (pq - eye) * (D / dq);
                        const float half = size * b.radius;
                        occ[no++] = float4 { dot (onPlane - pos, gface[0].xyz) / half, dot (onPlane - pos, gface[1].xyz) / half,
                                             rq * (D / dq) / half, k * k * (3.0f - 2.0f * k) };
                    }
                    s.sunGlowMi->setParameter ("occ0", occ[0]);
                    s.sunGlowMi->setParameter ("occ1", occ[1]);
                    s.sunGlowMi->setParameter ("occ2", occ[2]);
                    s.sunGlowMi->setParameter ("occ3", occ[3]);
                }
                tm.setTransform (tm.getInstance (s.corona), mat4f::translation (pos) * gface
                                                                * mat4f::scaling (float3 { size * b.radius }));
            }
            d.show (s.corona, s.coronaIn, sunGlow);
            // светящийся край планеты (оболочка чуть больше тела, френель): ярче со стороны света — даёт объём
            const bool rim = ! isStar && tw.atmoRim * b.atmo > 0.001f;
            if (rim)
            {
                const float3 travel = -toStarLight (pos, -normalize (mirror (f.sunDir))); // куда летит свет
                tm.setTransform (tm.getInstance (s.atmo), mat4f::translation (pos) * mat4f::scaling (float3 { 1.04f * b.radius }));
                const float mono = juce::jlimit (0.0f, 1.0f, tw.mono);
                const float3 cold { 0.72f, 0.84f, 1.0f };
                const float3 rimCol = float3 { A->glowColour[0], A->glowColour[1], A->glowColour[2] } * (1.0f - mono) + cold * mono;
                s.atmoMi->setParameter ("color", RgbType::sRGB, rimCol);
                s.atmoMi->setParameter ("lightDir", travel);
                s.atmoMi->setParameter ("centre", pos);
                s.atmoMi->setParameter ("strength", tw.atmoRim * b.atmo);
                {
                    const float3 look = pos - eye;
                    const float cb = length (look) > 1e-4f ? dot (normalize (look), -travel) : 0.0f;
                    const float bk = juce::jlimit (0.0f, 1.0f, (cb - 0.15f) / 0.75f);
                    s.atmoMi->setParameter ("back", bk * bk * (3.0f - 2.0f * bk) * juce::jlimit (0.0f, 1.0f, tw.atmoBack));
                    s.atmoMi->setParameter ("edge", tw.atmoEdge);
                }
            }
            d.show (s.atmo, s.atmoIn, rim);
            d.show (s.ring, s.ringIn, false);
            d.show (s.thinRing, s.thinIn, false);
        }
        else if (b.kind == Kind::Star)
        {
            if (s.kind != Kind::Star || reconfigure)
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
                const float kCorona = juce::jmax (1.05f, L.coronaSize);
                rm.setMaterialInstanceAt (rm.getInstance (s.corona), 0, s.coronaMi);
                tm.setTransform (tm.getInstance (s.corona), mat4f::translation (pos) * faceCamera (pos) * mat4f::scaling (float3 { kCorona * b.radius }));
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
            d.show (s.ring, s.ringIn, false);
            d.show (s.thinRing, s.thinIn, false);
            d.show (s.glowQuad, s.glowIn, false);
        }
        else
        {
            if (s.kind != Kind::Planet || reconfigure || s.look != b.look)
            {
                rm.setMaterialInstanceAt (ri, 0, s.planet);
                rm.setCastShadows (ri, true);
                rm.setReceiveShadows (ri, true);
                if (auto* t = d.look (b.look)) s.planet->setParameter ("map", t, d.repeatS);
                s.planet->setParameter ("emissiveMap", d.glowOf (b.look), d.repeatS);
                s.planet->setParameter ("emissiveStrength", 0.0f); // сами светятся только звёзды (лава — цветом, без свечения)
                s.planet->setParameter ("roughness", lookAsset (b.look).roughness);
                s.planet->setParameter ("wrapK", 0.0f);
                s.planet->setParameter ("wrapDir", float3 { 0, -1, 0 });
                s.planet->setParameter ("wrapColor", float3 { 0, 0, 0 });
            }
            s.planet->setParameter ("albedo", albedoAt (pos));
            s.planet->setParameter ("selfIllum", b.selfIllum);
            s.planet->setParameter ("desat", juce::jlimit (0.0f, 1.0f, tw.mono));
            s.planet->setParameter ("dim", juce::jmax (0.0f, tw.bodyDim));
            setPlanetAtmo (s, pos, A, b.atmo);
            s.planet->setParameter ("time", tAnim);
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
            d.show (s.glowQuad, s.glowIn, false);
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
        // свет звезды — у физической звезды, как бы она ни выглядела
        if (b.kind == Kind::Star && stars < kMaxStarLights)
        {
            auto li = lm.getInstance (d.starLights[stars]);
            lm.setPosition (li, pos);
            lm.setColor (li, LinearColor { lightCol });
            lm.setIntensityCandela (li, (float) starCd[stars]);
            d.show (d.starLights[stars], d.starLightIn[stars], true);
            ++stars;
        }
        s.kind = b.kind;
        s.look = b.look;
        s.asset = asset;
        // планеты и звёзды медленно вращаются — для живости
        const bool starLook = A != nullptr ? A->cat == celestial::Cat::Star : b.kind == Kind::Star;
        const bool libStarLook = A != nullptr && A->cat == celestial::Cat::Star;
        // звезда библиотеки — как у друга: медленно (0.02 рад/с), ось наклонена от камеры, чтобы не видеть полюс развёртки
        const double rate = libStarLook ? 0.02 : starLook ? (double) L.spin : 0.12;
        const float spin = (float) std::fmod (f.time * rate * (double) b.spin + i * 1.7, juce::MathConstants<double>::twoPi);
        if (shipAsset || holeAsset) continue;
        const mat4f tilt = libStarLook ? mat4f::rotation (-0.6f, camRight) : mat4f();
        tm.setTransform (tm.getInstance (s.ball), mat4f::translation (pos) * tilt * mat4f::rotation (spin, float3 { 0, 1, 0 })
                                                  * mat4f::scaling (float3 { b.radius }));
        d.show (s.ball, s.ballIn, true);
    }
    for (int k = stars; k < kMaxStarLights; ++k)
        d.show (d.starLights[k], d.starLightIn[k], false);
    // ── свет: свои звёзды или далёкое солнце (его диск — на прежнем небе) ──
    const bool sunOn = f.distantSun && stars == 0;
    // Filament учитывает один направленный свет. Без звёзд корабли освещает то же далёкое солнце: их собственный
    // направленный свет отнимал его у планет, и они становились чёрными.
    d.show (d.shipKey, d.shipKeyIn, shipLit && ! sunOn);
    d.show (d.shipFill, d.shipFillIn, shipLit && ! sunOn);
    lm.setLightChannel (lm.getInstance (d.sun), 1, sunOn && shipLit);
    if (sunOn) lm.setDirection (lm.getInstance (d.sun), normalize (mirror (f.sunDir)));
    d.show (d.sun, d.sunIn, sunOn);

    // ── небо: окружение библиотеки (туманность + звёзды шейдером) или прежний Млечный Путь ──
    const int env = f.env >= 0 && f.env < (int) lib.envs.size() ? f.env : -1;
    if (env >= 0 && env != d.envLoaded)
    {
        d.envLoaded = env;
        juce::MemoryBlock mb;
        Texture* t = lib.envs[(size_t) env].nebula.loadFileAsData (mb) ? loadTexture (*d.engine, mb.getData(), (int) mb.getSize(), true) : nullptr;
        if (t != nullptr) d.skyMi->setParameter ("sky", t, d.repeatS);
        if (d.envTex != nullptr) d.engine->destroy (d.envTex);
        d.envTex = t;
    }
    const bool libSky = env >= 0 && d.envTex != nullptr;
    if (libSky)
    {
        // луч в камере из NDC: обратная к нашей проекции (см. выше), в мир — поворотом камеры, затем поворот неба
        const mat4 cm = d.camera->getModelMatrix();
        mat3f rot;
        for (int col3 = 0; col3 < 3; ++col3)
            for (int row = 0; row < 3; ++row) rot[col3][row] = (float) cm[col3][row];
        const mat3f yaw = mat3f::rotation (f.skyYaw * juce::MathConstants<float>::pi / 180.0f, float3 { 0, 1, 0 });
        const mat3f pitch = mat3f::rotation (f.skyPitch * juce::MathConstants<float>::pi / 180.0f, float3 { 1, 0, 0 });
        const mat3f skyRot = pitch * yaw * rot;
        const float4 pj { (float) w / (2.0f * c.focal), (float) h / (2.0f * c.focal),
                          1.0f - 2.0f * c.cx / (float) w, -1.0f + 2.0f * c.cy / (float) h };
        d.skyMi->setParameter ("rot", skyRot);
        d.skyMi->setParameter ("proj", pj);
        {
            // чёрная дыра на сцене: небо вокруг неё изгибается (центр и радиус тени — на плоскости взгляда)
            float4 bh { 0, 0, 0, 0 };
            if (d.holeHalf > 0.0f)
            {
                const float3 v = d.holePos - d.holeEye;
                const float zc = -dot (v, camBack);
                if (zc > 1e-3f) bh = { dot (v, camRight) / zc, dot (v, camUp) / zc, 0.14f * d.holeHalf / zc, tw.bhLens };
            }
            d.skyMi->setParameter ("bh", bh);
            d.skyMi->setParameter ("bhTime", tAnim);
            d.skyMi->setParameter ("skySoft", juce::jlimit (0.0f, 6.0f, tw.skySoft));
        }
        d.skyMi->setParameter ("brightness", f.skyBrightness);
        // метеор: раз в несколько секунд — короткий штрих по небу. Путь — в направлениях неба: за камерой не едет.
        {
            auto& rng = d.meteorRng;
            if (d.meteorNext <= 0) d.meteorNext = f.time + 2.0;
            if (tw.meteorEvery > 0.05f && d.meteorT0 < 0 && f.time >= d.meteorNext)
            {
                auto dirAt = [&] (float nx, float ny)
                {
                    return normalize (skyRot * float3 { (nx + pj.z) * pj.x, (ny + pj.w) * pj.y, -1.0f });
                };
                const float x0 = rng.nextFloat() * 1.7f - 0.85f, y0 = rng.nextFloat() * 1.1f - 0.15f; // чаще — в верхней части
                const float ang = rng.nextFloat() * juce::MathConstants<float>::twoPi, len = 0.35f + 0.5f * rng.nextFloat();
                d.meteorS = dirAt (x0, y0);
                d.meteorE = dirAt (x0 + std::cos (ang) * len, y0 - 0.12f + std::sin (ang) * len * 0.6f);
                d.meteorT0 = f.time;
                d.meteorDur = 0.5 + 0.5 * rng.nextDouble();
            }
            float4 ma { 0.0f, 1.0f, 0.0f, 0.0f }, mb { 0.0f, 1.0f, 0.0f, 0.003f };
            if (d.meteorT0 >= 0)
            {
                const float u = (float) ((f.time - d.meteorT0) / d.meteorDur);
                if (u < 0.0f || u >= 1.0f)
                {
                    d.meteorT0 = -1;
                    d.meteorNext = f.time + (double) tw.meteorEvery * (0.6 + 0.8 * rng.nextDouble());
                }
                else
                {
                    const float3 head = normalize (d.meteorS + (d.meteorE - d.meteorS) * u);
                    const float3 tail = normalize (d.meteorS + (d.meteorE - d.meteorS) * std::max (0.0f, u - 0.4f));
                    ma = float4 { tail, 4.0f * tw.meteorK * std::sin (juce::MathConstants<float>::pi * u) };
                    mb = float4 { head, 0.0028f };
                }
            }
            d.skyMi->setParameter ("meteorA", ma);
            d.skyMi->setParameter ("meteorB", mb);
        }
        d.skyMi->setParameter ("starBrightness", tw.starBrightness);
        d.skyMi->setParameter ("starDensity", tw.starDensity);
        d.skyMi->setParameter ("starSize", tw.starSize);
    }
    d.show (d.sky, d.skyIn, libSky);
    Skybox* sky = libSky ? nullptr : sunOn ? d.skyWithSun : d.skyNoSun;
    if (sky != d.currentSky) { d.scene->setSkybox (sky); d.currentSky = sky; }

    // ── кольца нот, как орбиты у друга: оболочка (круг к камере, ободок на радиусе) + плоское кольцо того же радиуса ──
    const int nRings = std::min (f.ringCount, kMaxRings);
    if (nRings > 0)
    {
        const size_t rv = (size_t) nRings * (kRingSegments + 1) * 2;
        auto* rp = new float3[rv];
        auto* ru = new float2[rv];
        auto* ru1 = new float2[rv];
        auto* rc = new float4[rv];
        const size_t sv = (size_t) nRings * 4;
        auto* sp = new float3[sv];
        auto* su = new float2[sv];
        auto* su1 = new float2[sv];
        auto* sc = new float4[sv];
        size_t v = 0;
        const float ringSpread = tw.ringGlow > 0.001f ? 9.0f : 1.0f; // под свечение лента шире линии
        float shellPush = 1.0f;
        {
            float nearRing = 1e30f, farBody = 0.0f;
            for (int r = 0; r < nRings; ++r) nearRing = std::min (nearRing, length (mirror (f.rings[r].centre) - eye));
            for (int i = 0; i < f.bodyCount; ++i)
                farBody = std::max (farBody, length (mirror (f.bodies[i].pos) - eye) + 1.5f * f.bodies[i].radius);
            if (nearRing > 1e-3f && nearRing < 1e29f) shellPush = std::max (1.0f, farBody / nearRing);
        }
        // центры всех наборов колец: для мягкого стыка колец разных носителей (ringBlend)
        std::vector<float3> ringCentres;
        if (tw.ringBlend > 0.001f)
            for (int r = 0; r < nRings; ++r)
            {
                const float3 cc = mirror (f.rings[r].centre);
                bool known = false;
                for (const auto& o : ringCentres) known = known || length (o - cc) < 1e-3f;
                if (! known) ringCentres.push_back (cc);
            }
        for (int r = 0; r < nRings; ++r)
        {
            const auto& ring = f.rings[r];
            const float3 cc = mirror (ring.centre);
            const float3 tint { ring.tint[0], ring.tint[1], ring.tint[2] };
            const float4 ringColBase { tint, ring.ringK * tw.layers }, shellCol { tint, ring.shellK * tw.layers };
            const float halfPx = 1.5f * f.pxScale * std::max (0.1f, ring.width) * ringSpread; // лента кольца — 3 px × толщина (линия — 60 % ширины)
            for (int k = 0; k <= kRingSegments; ++k)
            {
                const float t = (float) k / (float) kRingSegments;
                const float a2 = juce::MathConstants<float>::twoPi * t;
                const float3 dir { std::cos (a2), 0, std::sin (a2) };
                const float3 at = cc + dir * ring.radius;
                const float half = halfPx * length (at - eye) / std::max (1.0f, c.focal);
                // стык с кольцами другого носителя: точка кольца, которая ближе к чужому центру, чем к своему, гаснет
                // (плавно, по обе стороны от «границы» между носителями) — два набора колец сливаются, а не наслаиваются
                float4 ringCol = ringColBase;
                if (ringCentres.size() > 1)
                {
                    float w = 1.0f;
                    for (const auto& o : ringCentres)
                    {
                        const float D = length (o - cc);
                        if (D < 1e-3f) continue;
                        const float x = juce::jlimit (0.0f, 1.0f, (length (at - o) - ring.radius) / (0.5f * D) * 0.5f + 0.5f);
                        w = std::min (w, x * x * (3.0f - 2.0f * x));
                    }
                    ringCol.w *= 1.0f - juce::jlimit (0.0f, 1.0f, tw.ringBlend) * (1.0f - w);
                }
                if (ring.inner >= 0.0f) // полоса-заливка между кольцами (uv1.x > 150)
                {
                    rp[v] = cc + dir * ring.inner;  ru[v] = { t, 0 }; ru1[v] = { ring.seed + 200.0f, ring.spin }; rc[v++] = ringCol;
                    rp[v] = cc + dir * ring.radius; ru[v] = { t, 1 }; ru1[v] = { ring.seed + 200.0f, ring.spin }; rc[v++] = ringCol;
                    continue;
                }
                if (ring.disc) // диск дымки: от центра до радиуса (uv1.x > 50 — признак для материала)
                {
                    rp[v] = cc;                     ru[v] = { t, 0 }; ru1[v] = { ring.seed + 100.0f, ring.spin }; rc[v++] = ringCol;
                    rp[v] = cc + dir * ring.radius; ru[v] = { t, 1 }; ru1[v] = { ring.seed + 100.0f, ring.spin }; rc[v++] = ringCol;
                    continue;
                }
                rp[v] = cc + dir * std::max (0.0f, ring.radius - half); ru[v] = { t, 0 }; ru1[v] = { ring.seed + 0.08f, ring.spin }; rc[v++] = ringCol;
                rp[v] = cc + dir * (ring.radius + half);                ru[v] = { t, 1 }; ru1[v] = { ring.seed + 0.08f, ring.spin }; rc[v++] = ringCol;
            }
            // оболочка: плоскость к камере, половина стороны R / rim
            const mat4f face = faceCamera (cc);
            const float3 rx = face[0].xyz, ry = face[1].xyz;
            const float h = ring.radius / kShellRim;
            const float pxWorld = length (cc - eye) / std::max (1.0f, c.focal);
            const float pxSize = pxWorld * kShellRim / std::max (1e-4f, ring.radius);
            const size_t q = (size_t) r * 4;
            float3 corner[4] { cc - rx * h - ry * h, cc + rx * h - ry * h, cc + rx * h + ry * h, cc - rx * h + ry * h };
            // оболочка — фон для тел: плоскость отодвинута от камеры за самое дальнее тело (и увеличена во столько же:
            // на экране — та же), иначе её дымка ложилась поверх тел за плоскостью, и они выглядели полупрозрачными
            for (auto& cr : corner) cr = eye + (cr - eye) * shellPush;
            const float2 uv[4] { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            for (int k = 0; k < 4; ++k) { sp[q + k] = corner[k]; su[q + k] = uv[k]; su1[q + k] = { ring.seed, pxSize }; sc[q + k] = shellCol; }
        }
        auto put = [&] (VertexBuffer* vb, int slot, auto* data, size_t count)
        {
            using T = std::remove_pointer_t<decltype (data)>;
            vb->setBufferAt (*d.engine, (uint8_t) slot, backend::BufferDescriptor (data, count * sizeof (T),
                [] (void* x, size_t, void*) { delete[] static_cast<T*> (x); }));
        };
        put (d.ringVb, 0, rp, rv); put (d.ringVb, 1, ru, rv); put (d.ringVb, 2, ru1, rv); put (d.ringVb, 3, rc, rv);
        put (d.shellVb, 0, sp, sv); put (d.shellVb, 1, su, sv); put (d.shellVb, 2, su1, sv); put (d.shellVb, 3, sc, sv);
        rm.setGeometryAt (rm.getInstance (d.rings), 0, RenderableManager::PrimitiveType::TRIANGLES, d.ringVb, d.ringIb,
                          0, (size_t) nRings * kRingSegments * 6);
        rm.setGeometryAt (rm.getInstance (d.shells), 0, RenderableManager::PrimitiveType::TRIANGLES, d.shellVb, d.shellIb,
                          0, (size_t) nRings * 6);
        d.ringMi->setParameter ("time", tAnim);
        d.ringMi->setParameter ("dash", tw.ringDash);
        d.ringMi->setParameter ("spread", ringSpread);
        d.ringMi->setParameter ("halo", tw.ringGlow);
        d.shellMi->setParameter ("time", tAnim);
        d.shellMi->setParameter ("fill", tw.shellFill);
    }
    d.show (d.rings, d.ringsIn, nRings > 0);
    d.show (d.shells, d.shellsIn, nRings > 0);

    // ── кадр и забор пикселей: колбэки готовых заборов приходят здесь ──
    d.engine->pumpMessageQueues();
    // под новый кадр — свободный буфер или самый старый готовый, но НЕ последний готовый:
    // его покажем, если новый не успеет (иначе приходится ждать GPU и fps падает вдвое)
    const Impl::Readback* keep = nullptr;
    for (const auto& r : d.reads)
        if (r.state == 2 && r.w == w && r.h == h && (keep == nullptr || r.seq > keep->seq)) keep = &r;
    Impl::Readback* slot = nullptr;
    for (auto& r : d.reads)
        if (r.state != 1 && &r != keep && (slot == nullptr || r.state == 0 || (slot->state != 0 && r.seq < slot->seq))) slot = &r;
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
