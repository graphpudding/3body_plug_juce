#include "Celestial.h"
#include "core/Scenarios.h"
#include "Scene3DData.h"

#include <algorithm>
#include <cstdint>

namespace celestial
{
namespace
{
// Вид по умолчанию (то, что «Copy values» в dev-панели Scene): вставить сюда целиком.
const char* const kDefaults = R"json({"tweaks":{"bloom":0.25,"ibl":5.5,"starLight":1.0,"term":0.419999986886978,"shipKey":220.0,"shipFill":22.0,"halo":0.119999997317791,"flame":2.400000095367432,"flameLen":0.699999988079071,"trail":3.200000047683716,"trailLen":1.0,"layers":1.0,"starK":1.0,"coronaK":1.0,"atmoK":0.0,"shipSize":2.5,"rimK":1.0,"selfIllum":0.100000001490116,"nav":9.0,"engine":1.600000023841858,"skyBrightness":1.5,"starBrightness":3.0,"starDensity":1.5,"starSize":0.070000000298023,"skyYaw":0.0,"skyPitch":0.0},"scenes":{"Figure-8 (3 equal)":{"env":"","bodies":[{"asset":"","size":2.654000043869019,"spin":1.0},{"asset":"","size":1.442999958992004,"spin":1.0},{"asset":"","size":1.189000010490417,"spin":1.0}]},"Butterfly I":{"env":"","bodies":[{"asset":"","size":3.29800009727478,"spin":1.0},{"asset":"","size":4.436999797821045,"spin":1.0},{"asset":"","size":25.0,"spin":1.0}]},"Moth I":{"env":"","bodies":[{"asset":"","size":2.292999982833862,"spin":1.0},{"asset":"","size":2.292999982833862,"spin":1.0},{"asset":"","size":4.025000095367432,"spin":1.0}]},"Moth III":{"env":"environment_03","bodies":[{"asset":"planet_11","size":1.644999980926514,"spin":1.0},{"asset":"planet_13","size":1.962000012397766,"spin":1.0},{"asset":"star_05","size":5.0,"spin":1.0}]}}})json";

juce::File appDir()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("3BodyMIDI3D");
}

juce::File homeVisualsFile() { return appDir().getChildFile ("visuals.json"); }

// живой режим: настройки — в папке проекта (её правят снаружи), иначе — файл этого компьютера
juce::File visualsFile()
{
    const auto live = Visuals::liveDir();
    return live != juce::File() ? live.getChildFile ("live.json") : homeVisualsFile();
}

// Вшитый пакет библиотеки (assets3d/celestial, tools/make_celestial_pack.py): то, что нужно текущему облику.
// BinaryData плоский; pack.txt — куда положить каждый файл. Раскладывается один раз в <app data>/3BodyMIDI3D/
// celestial-<хеш пакета> (новый пакет — новая папка), дальше библиотека читается оттуда, как с диска.
juce::File unpackEmbedded()
{
    const char* const kIndex = "pack.txt";
    int indexSize = 0;
    const char* index = nullptr;
    std::uint64_t h = 1469598103934665603ull; // FNV-1a по всем файлам пакета
    for (int i = 0; i < S3DData::namedResourceListSize; ++i)
    {
        int size = 0;
        const auto* data = S3DData::getNamedResource (S3DData::namedResourceList[i], size);
        if (juce::String (S3DData::originalFilenames[i]) == kIndex) { index = data; indexSize = size; }
        for (int k = 0; k < size; ++k) h = (h ^ (unsigned char) data[k]) * 1099511628211ull;
    }
    if (index == nullptr) return {};

    const auto dir = appDir().getChildFile ("celestial-" + juce::String::toHexString ((juce::int64) h));
    const auto done = dir.getChildFile (".complete");
    if (done.existsAsFile()) return dir;

    auto dataOf = [] (const juce::String& name, int& size) -> const char*
    {
        for (int i = 0; i < S3DData::namedResourceListSize; ++i)
            if (name == S3DData::originalFilenames[i]) return S3DData::getNamedResource (S3DData::namedResourceList[i], size);
        return nullptr;
    };
    // во временную папку, потом переименовать: другой экземпляр плагина не увидит полупустую
    const auto tmp = appDir().getNonexistentChildFile (dir.getFileName() + "-tmp", {}, false);
    juce::StringArray rels;
    rels.addLines (juce::String::fromUTF8 (index, indexSize));
    for (auto rel : rels)
    {
        rel = rel.trim();
        if (rel.isEmpty()) continue;
        int size = 0;
        const auto* data = dataOf (rel.fromLastOccurrenceOf ("/", false, false), size);
        const auto f = tmp.getChildFile (rel);
        if (data == nullptr || ! f.getParentDirectory().createDirectory() || ! f.replaceWithData (data, (size_t) size))
        {
            tmp.deleteRecursively();
            return {};
        }
    }
    tmp.getChildFile (".complete").create();
    if (! tmp.moveFileTo (dir)) tmp.deleteRecursively(); // не вышло — значит, уже разложил другой экземпляр
    return done.existsAsFile() ? dir : juce::File();
}

// сценарий в JSON — по имени (номера сдвинутся, если добавить сценарий), старые файлы — по номеру
juce::String sceneName (int key)
{
    return key >= 0 && key < tb::kNumScenarios ? juce::String (tb::scenarioLabel ((tb::Scenario) key)) : juce::String (key);
}

int sceneFromName (const juce::String& name)
{
    for (int k = 0; k < tb::kNumScenarios; ++k)
        if (name == tb::scenarioLabel ((tb::Scenario) k)) return k;
    return name.containsOnly ("0123456789") && name.isNotEmpty() ? name.getIntValue() : -1;
}

void hexColour (const juce::var& v, float* out)
{
    const auto s = v.toString().trim().removeCharacters ("#");
    if (s.length() != 6) return;
    const auto x = (juce::uint32) s.getHexValue32();
    out[0] = (float) ((x >> 16) & 0xff) / 255.0f;
    out[1] = (float) ((x >> 8) & 0xff) / 255.0f;
    out[2] = (float) (x & 0xff) / 255.0f;
}

void vec3 (const juce::var& v, float* out)
{
    if (auto* a = v.getArray(); a != nullptr && a->size() == 3)
        for (int k = 0; k < 3; ++k) out[k] = (float) (double) (*a)[k];
}

float num (const juce::var& o, const char* key, float def)
{
    const auto v = o.getProperty (key, juce::var());
    return v.isDouble() || v.isInt() || v.isInt64() ? (float) (double) v : def;
}

Opt opt (const juce::var& o, const char* key)
{
    const auto v = o.getProperty (key, juce::var());
    Opt r;
    r.set = v.isDouble() || v.isInt() || v.isInt64();
    if (r.set) r.v = (float) (double) v;
    return r;
}

// первый существующий из списка путей (у текстур в манифесте — 2048 и 1024: берём 1024)
juce::File pick (const juce::File& root, const juce::var& v)
{
    if (auto* a = v.getArray())
    {
        for (int k = a->size(); --k >= 0;)
            if (auto f = root.getChildFile ((*a)[k].toString()); f.existsAsFile()) return f;
        return {};
    }
    if (v.isString()) if (auto f = root.getChildFile (v.toString()); f.existsAsFile()) return f;
    return {};
}
} // namespace

// ── Library ──────────────────────────────────────────────────────────────────

Library& Library::get()
{
    static Library lib = []
    {
        Library l;
        if (const char* env = std::getenv ("THREEBODY_ASSETS"); env != nullptr && *env != 0)
            l.rootDir = juce::File (juce::String::fromUTF8 (env));
        else if (Visuals::get().assetRoot.isNotEmpty())
            l.rootDir = juce::File (Visuals::get().assetRoot);
        l.load();
        if (! l.ok())   // своей папки нет (или пуста) — вшитый пакет
        {
            l.rootDir = unpackEmbedded();
            l.load();
        }
        return l;
    }();
    return lib;
}

void Library::setRoot (const juce::File& dir)
{
    rootDir = dir;
    load();
    ++gen;
    Visuals::get().assetRoot = dir.getFullPathName();
    Visuals::get().save();
}

int Library::find (const juce::String& id) const
{
    for (int i = 0; i < (int) assets.size(); ++i)
        if (assets[(size_t) i].id == id) return i;
    return -1;
}

int Library::findEnv (const juce::String& id) const
{
    for (int i = 0; i < (int) envs.size(); ++i)
        if (envs[(size_t) i].id == id) return i;
    return -1;
}

int Library::count (Cat c) const
{
    int n = 0;
    for (const auto& a : assets) n += a.cat == c ? 1 : 0;
    return n;
}

int Library::nth (Cat c, int k) const
{
    const int n = count (c);
    if (n == 0) return -1;
    k = ((k % n) + n) % n;
    for (int i = 0; i < (int) assets.size(); ++i)
        if (assets[(size_t) i].cat == c && k-- == 0) return i;
    return -1;
}

void Library::load()
{
    assets.clear();
    envs.clear();
    const auto manifest = rootDir.getChildFile ("documentation/asset_manifest.json");
    if (rootDir == juce::File() || ! manifest.existsAsFile()) return;
    const auto m = juce::JSON::parse (manifest);
    if (! m.isObject()) return;
    const auto& root = rootDir;

    if (auto* stars = m["stars"].getArray())
        for (const auto& s : *stars)
        {
            Asset a;
            a.id = s["id"].toString(); a.name = s["display_name"].toString(); a.cat = Cat::Star;
            a.surface = pick (root, s["textures"]["emissive"]);
            a.glow = pick (root, s["textures"]["corona"]);
            hexColour (s["glow_color"], a.glowColour);
            const auto bb = s["billboard"];
            a.glowK = num (bb, "intensity", 0.75f);
            a.glowScale = num (bb, "scale_relative_to_radius", 2.4f);
            const auto sm = s["surface_material"];
            a.intensity = num (sm, "intensity", 2.0f); a.flow = num (sm, "flow", 0.07f); a.speed = num (sm, "speed", 0.1f);
            a.contrast = num (sm, "contrast", 1.3f); a.limb = num (sm, "limb", 0.5f);
            const char* rampKeys[] { "rampDark", "rampCell", "rampBright", "rampHot" };
            for (int k = 0; k < 4; ++k) vec3 (sm["ramp"][rampKeys[k]], a.ramp[k]);
            if (a.surface.existsAsFile()) assets.push_back (a);
        }
    if (auto* planets = m["planets"].getArray())
        for (const auto& p : *planets)
        {
            Asset a;
            a.id = p["id"].toString(); a.name = p["display_name"].toString(); a.cat = Cat::Planet;
            a.surface = pick (root, p["textures"]["basecolor"]);
            a.glow = pick (root, p["textures"]["atmosphere"]);
            hexColour (p["glow_color"], a.glowColour);
            const auto bb = p["billboard"];
            a.glowK = num (bb, "intensity", 0.8f);
            a.glowScale = num (bb, "scale_relative_to_radius", 1.5f);
            if (a.surface.existsAsFile()) assets.push_back (a);
        }
    if (auto* ships = m["spacecraft"].getArray())
        for (const auto& c : *ships)
        {
            Asset a;
            a.id = c["id"].toString(); a.name = c["display_name"].toString(); a.cat = Cat::Ship;
            a.glb = root.getChildFile (c["glb"].toString());
            // карты: у 01 — textures/spacecraft/…_1024.png, у остальных — tripo/spacecraft/<id>/textures/<id>_*.jpg
            auto map = [&] (const char* kind)
            {
                const auto t = root.getChildFile ("textures/spacecraft/" + a.id + "_" + kind + "_1024.png");
                if (t.existsAsFile()) return t;
                return root.getChildFile ("tripo/spacecraft/" + a.id + "/textures/" + a.id + "_" + kind + ".jpg");
            };
            a.surface = map ("basecolor"); a.normal = map ("normal"); a.roughness = map ("roughness");
            a.metallic = map ("metallic"); a.emissive = map ("emissive");
            hexColour (c["glow_color"], a.glowColour);
            if (auto* fw = c["forward_axis_model"].getArray(); fw != nullptr && fw->size() == 3)
            {
                a.hasForward = true;
                vec3 (c["forward_axis_model"], a.forward);
            }
            if (auto* bk = c["engine_back_axis"].getArray(); bk != nullptr && bk->size() == 3)
            {
                a.hasBack = true;
                vec3 (c["engine_back_axis"], a.back);
            }
            const auto sm = c["surface_material"];
            vec3 (sm["rimColor"], a.rimColour);
            a.rimStrength = num (sm, "rimStrength", 1.3f); a.rimPower = num (sm, "rimPower", 2.2f);
            a.selfIllum = num (sm, "selfIllum", 0.1f); a.emissiveStrength = num (sm, "emissiveStrength", 0.0f);
            if (auto* bbs = c["billboards"].getArray())
                for (const auto& b : *bbs)
                    a.billboards.push_back ({ b["node"].toString(), num (b, "quad_side", 0.5f), num (b, "intensity", 1.6f), 0 });
            if (auto* navs = c["nav_lights"].getArray())
                for (const auto& b : *navs)
                {
                    const auto pat = b["pattern"].toString();
                    const int kind = pat.startsWith ("red") ? 1 : pat.startsWith ("green") ? 2 : 3;
                    a.billboards.push_back ({ b["node"].toString(), num (b, "quad_side", 0.26f), num (b, "intensity", 9.0f), kind });
                }
            if (a.glb.existsAsFile() && a.surface.existsAsFile()) assets.push_back (a);
        }
    // чёрные дыры: целиком процедурные (материал blackhole) — файлов не нужно; светят как звезда (свет диска)
    if (auto* holes = m["black_holes"].getArray())
        for (const auto& c : *holes)
        {
            Asset a;
            a.id = c["id"].toString(); a.name = c["display_name"].toString(); a.cat = Cat::Star; a.hole = true;
            a.glowColour[0] = 1.0f; a.glowColour[1] = 0.55f; a.glowColour[2] = 0.22f;
            assets.push_back (a);
        }
    // астероиды: модель-камень с одной картой цвета; на сцене ведут себя как корабль без огней, сопел и следа
    if (auto* rocks = m["asteroids"].getArray())
        for (const auto& c : *rocks)
        {
            Asset a;
            a.id = c["id"].toString(); a.name = c["display_name"].toString(); a.cat = Cat::Ship; a.rock = true;
            if (auto* rn = c["rock_nodes"].getArray()) a.rocks = juce::jmax (1, rn->size());
            a.glb = root.getChildFile (c["glb"].toString());
            const auto sm = c["surface_material"];
            a.surface = root.getChildFile (sm["baseColorMap"].toString());
            vec3 (sm["rimColor"], a.rimColour);
            a.rimStrength = num (sm, "rimStrength", 0.45f); a.rimPower = num (sm, "rimPower", 2.4f);
            a.selfIllum = num (sm, "selfIllum", 0.08f);
            if (a.glb.existsAsFile() && a.surface.existsAsFile()) assets.push_back (a);
        }
    if (auto* list = m["environments"].getArray())
        for (const auto& e : *list)
        {
            Environment v;
            v.id = e["id"].toString(); v.name = e["display_name"].toString();
            v.nebula = root.getChildFile (e["nebula_equirect"].toString());
            if (v.nebula.existsAsFile()) envs.push_back (v);
        }
}

// ── Visuals ──────────────────────────────────────────────────────────────────

Visuals& Visuals::get()
{
    static Visuals v;
    return v;
}

juce::File Visuals::liveDir()
{
    static const juce::File dir = []
    {
        juce::String p;
        if (const char* env = std::getenv ("THREEBODY_LIVE"); env != nullptr && *env != 0)
            p = juce::String::fromUTF8 (env);
#ifdef THREEBODY_LIVE_DIR
        else
            p = juce::String::fromUTF8 (THREEBODY_LIVE_DIR);
#endif
        if (p.isEmpty() || ! juce::File::isAbsolutePath (p)) return juce::File();
        const juce::File d (p);
        return d.isDirectory() || d.createDirectory().wasOk() ? d : juce::File();
    }();
    return dir;
}

void Visuals::loadDefaults() { fromJson (juce::JSON::parse (juce::String (kDefaults))); }

Visuals::Visuals()
{
    // умолчания из кода, поверх — правки этого компьютера (по сценариям и ручкам)
    loadDefaults();
    const auto f = visualsFile();
    if (f.existsAsFile())
    {
        lastText = f.loadFileAsString();
        lastStamp = f.getLastModificationTime().toMilliseconds();
        lastSize = f.getSize();
        juce::var v;
        const auto res = juce::JSON::parse (lastText, v);
        if (res.failed() || ! v.isObject()) liveError = res.failed() ? res.getErrorMessage() : juce::String ("live.json: not an object");
        else fromJson (v);
    }
    else if (liveDir() != juce::File())
    {
        // живого файла ещё нет — начать с того, что настроено на этом компьютере
        if (const auto home = homeVisualsFile(); home.existsAsFile()) fromJson (juce::JSON::parse (home.loadFileAsString()));
        save();
    }
}

bool Visuals::pollLive()
{
    if (liveDir() == juce::File()) return false;
    const auto now = juce::Time::getMillisecondCounter();
    if (now - lastPoll < 150) return false;
    lastPoll = now;
    const auto f = visualsFile();
    if (! f.existsAsFile()) return false;
    const auto stamp = f.getLastModificationTime().toMilliseconds();
    const auto size = f.getSize();
    if (stamp == lastStamp && size == lastSize) return false;
    lastStamp = stamp;
    lastSize = size;
    const auto text = f.loadFileAsString();
    if (text == lastText) return false; // своя же запись
    lastText = text;
    juce::var v;
    const auto res = juce::JSON::parse (text, v);
    if (res.failed() || ! v.isObject())
    {
        // недописанный или битый файл: сцена остаётся как была, ошибка — в status.json
        liveError = res.failed() ? res.getErrorMessage() : juce::String ("live.json: not an object");
        return false;
    }
    liveError.clear();
    const auto root = assetRoot;
    scenes.clear();
    tweaks = {};
    base = {};
    planets.clear();
    math.clear();
    loadDefaults();
    fromJson (v);
    if (assetRoot.isEmpty()) assetRoot = root;
    ++gen;
    return true;
}

void Visuals::resetToDefaults()
{
    const auto root = assetRoot;
    scenes.clear();
    tweaks = {};
    base = {};
    planets.clear();
    math.clear();
    ++listsGen;
    fromJson (juce::JSON::parse (juce::String (kDefaults)));
    assetRoot = root;
    save();
}

const SceneVis* Visuals::find (int scene) const
{
    const auto it = scenes.find (scene);
    return it != scenes.end() ? &it->second : nullptr;
}

SceneVis& Visuals::edit (int scene, int bodies)
{
    auto& s = scenes[scene];
    if ((int) s.bodies.size() < bodies) s.bodies.resize ((size_t) bodies);
    return s;
}

SceneList Visuals::listOf (int scene) const
{
    if (std::find (planets.begin(), planets.end(), scene) != planets.end()) return SceneList::Planets;
    if (std::find (math.begin(), math.end(), scene) != math.end()) return SceneList::Math;
    return SceneList::None;
}

void Visuals::setList (int scene, SceneList to)
{
    if (listOf (scene) == to) return;
    for (auto* l : { &planets, &math }) l->erase (std::remove (l->begin(), l->end(), scene), l->end());
    if (to == SceneList::Planets) planets.push_back (scene);
    if (to == SceneList::Math) math.push_back (scene);
    ++listsGen;
    save();
}

#define TB_TWEAKS(X) X (bloom) X (ibl) X (starLight) X (term) X (shipKey) X (shipFill) X (halo) X (flame) X (flameLen) \
                     X (trail) X (trailLen) X (layers) \
                     X (starK) X (coronaK) X (atmoK) X (shipSize) X (rimK) X (selfIllum) X (nav) X (engine) \
                     X (skyBrightness) X (starBrightness) X (starDensity) X (starSize) X (skyYaw) X (skyPitch) \
                     X (fov) X (panX) X (panY) X (camSpin) X (bodyScale) X (meteorEvery) X (meteorK) \
                     X (ringFade) X (ringNear) X (ringFar) X (ringSpin) X (ringDash) \
                     X (pathLen) X (pathAlpha) X (pathWidth) X (pathDots) X (pathDotSize) X (planetGlow) X (pathFade) X (shellFill) X (pathClear) X (pathTurns) X (skySpin) X (coma) X (bhLens) X (skySoft) X (fpsCap) X (renderMP) X (sunSide) X (sunUp) X (sunFront) X (atmoShade) \
                     X (ringPulse) X (ringPulseRate) X (atmoRim) X (flare) X (vignette) X (mono) X (bodyDim) X (haze) X (ringTone) X (ringInner) X (shellLine) \
                     X (pathTone) X (pathChevron) X (pathHead) X (fog) X (fogStart) \
                     X (starContrast) X (starLift) X (pathDash) X (sunGlow) X (sunGlowSize) X (sunCore) \
                     X (atmoInner) X (atmoSoft) X (ringGlow) X (fogLum) X (wash) X (starInner) X (starLimb) X (ringBand) X (planetHalo) X (planetHaloSize) \
                     X (starTex) X (starGain) X (starGamma) X (termSoft) X (night) X (starFlow) X (starWarm) X (atmoBack) X (atmoEdge) X (lensFlare) X (ringBlend) X (jetK) X (jetWidth) \
                     X (noteTime) X (notePop) X (noteGlow) X (noteHeat)

void Visuals::fromJson (const juce::var& v)
{
    if (! v.isObject()) return;
    if (v.hasProperty ("assetRoot")) assetRoot = v["assetRoot"].toString();
    if (v.hasProperty ("snap")) snap = (int) v["snap"];
    gotoScene = v.hasProperty ("goto") ? (int) v["goto"] : -1;
    const auto t = v["tweaks"];
#define TB_READ(name) base.name = num (t, #name, base.name); // нет в JSON — остаётся как было
    TB_TWEAKS (TB_READ)
#undef TB_READ
    if (auto* obj = v["scenes"].getDynamicObject())
        for (const auto& p : obj->getProperties())
        {
            SceneVis s;
            s.env = p.value["env"].toString();
            if (auto* bodies = p.value["bodies"].getArray())
                for (const auto& b : *bodies)
                    s.bodies.push_back ({ b["asset"].toString(), num (b, "size", 1.0f), num (b, "spin", 1.0f),
                                          num (b, "field", 1.0f), num (b, "orbitSize", 1.0f), num (b, "orbitShape", -1.0f),
                                          num (b, "atmo", 1.0f), num (b, "glow", 0.0f), num (b, "drift", 0.0f), num (b, "tail", 0.0f), num (b, "tint", -1.0f), num (b, "jet", 0.0f) });
            s.space = num (p.value, "space", 1.0f);
            s.scale = num (p.value, "scale", 1.0f);
            if (const auto c = p.value["cam"]; c.isObject())
            {
                s.cam.alpha = opt (c, "alpha"); s.cam.beta = opt (c, "beta"); s.cam.radius = opt (c, "radius");
                s.cam.fov = opt (c, "fov"); s.cam.panX = opt (c, "panX"); s.cam.panY = opt (c, "panY");
                s.cam.spin = opt (c, "spin");
                s.cam.follow = opt (c, "follow"); s.cam.sway = opt (c, "sway"); s.cam.swayPeriod = opt (c, "swayPeriod");
            }
            s.skyYaw = opt (p.value, "skyYaw"); s.skyPitch = opt (p.value, "skyPitch");
            s.skyBrightness = opt (p.value, "skyBrightness");
            s.pathFrame = opt (p.value, "pathFrame"); s.pathLen = opt (p.value, "pathLen"); s.pathFade = opt (p.value, "pathFade");
            s.time = opt (p.value, "time");
            if (auto* tw = p.value["tweaks"].getDynamicObject())
                for (const auto& q : tw->getProperties())
                    if (q.value.isDouble() || q.value.isInt() || q.value.isInt64()) s.tweaks[q.name.toString()] = (float) (double) q.value;
            if (const int key = sceneFromName (p.name.toString()); key >= 0) scenes[key] = s;
        }
    // списки меню: есть в JSON — заменяют прежние целиком (файл этого компьютера — поверх kDefaults)
    const auto readList = [&v] (const char* name, std::vector<int>& to)
    {
        auto* arr = v[name].getArray();
        if (arr == nullptr) return;
        to.clear();
        for (const auto& n : *arr)
            if (const int key = sceneFromName (n.toString()); key >= 0 && std::find (to.begin(), to.end(), key) == to.end())
                to.push_back (key);
    };
    readList ("planets", planets);
    readList ("math", math);
    for (const int k : planets) math.erase (std::remove (math.begin(), math.end(), k), math.end()); // сцена — в одном списке
    ++listsGen;
    applyScene();
}

juce::String Visuals::toJson() const
{
    auto* t = new juce::DynamicObject();
#define TB_WRITE(name) t->setProperty (#name, (double) base.name);
    TB_TWEAKS (TB_WRITE)
#undef TB_WRITE
    auto* sc = new juce::DynamicObject();
    for (const auto& [key, s] : scenes)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("env", s.env);
        juce::Array<juce::var> bodies;
        for (const auto& b : s.bodies)
        {
            auto* bo = new juce::DynamicObject();
            bo->setProperty ("asset", b.asset);
            bo->setProperty ("size", (double) b.size);
            bo->setProperty ("spin", (double) b.spin);
            // опоры — только заданные (в JSON нет — как в сценарии)
            if (b.field != 1.0f) bo->setProperty ("field", (double) b.field);
            if (b.orbitSize != 1.0f) bo->setProperty ("orbitSize", (double) b.orbitSize);
            if (b.orbitShape >= 0.0f) bo->setProperty ("orbitShape", (double) b.orbitShape);
            if (b.atmo != 1.0f) bo->setProperty ("atmo", (double) b.atmo);
            if (b.glow != 0.0f) bo->setProperty ("glow", (double) b.glow);
            if (b.jet != 0.0f) bo->setProperty ("jet", (double) b.jet);
            if (b.drift != 0.0f) bo->setProperty ("drift", (double) b.drift);
            if (b.tail != 0.0f) bo->setProperty ("tail", (double) b.tail);
            if (b.tint >= 0.0f) bo->setProperty ("tint", (double) b.tint);
            bodies.add (juce::var (bo));
        }
        o->setProperty ("bodies", bodies);
        if (s.space != 1.0f) o->setProperty ("space", (double) s.space);
        if (s.scale != 1.0f) o->setProperty ("scale", (double) s.scale);
        {
            auto* c = new juce::DynamicObject();
            const juce::var keep (c);
            for (const auto& [name, value] : { std::pair { "alpha", s.cam.alpha }, std::pair { "beta", s.cam.beta },
                                               std::pair { "radius", s.cam.radius }, std::pair { "fov", s.cam.fov },
                                               std::pair { "panX", s.cam.panX }, std::pair { "panY", s.cam.panY },
                                               std::pair { "spin", s.cam.spin }, std::pair { "follow", s.cam.follow },
                                               std::pair { "sway", s.cam.sway }, std::pair { "swayPeriod", s.cam.swayPeriod } })
                if (value.set) c->setProperty (name, (double) value.v);
            if (c->getProperties().size() > 0) o->setProperty ("cam", keep);
            for (const auto& [name, value] : { std::pair { "skyYaw", s.skyYaw }, std::pair { "skyPitch", s.skyPitch },
                                               std::pair { "skyBrightness", s.skyBrightness }, std::pair { "pathFrame", s.pathFrame },
                                               std::pair { "pathLen", s.pathLen }, std::pair { "pathFade", s.pathFade }, std::pair { "time", s.time } })
                if (value.set) o->setProperty (name, (double) value.v);
        }
        if (! s.tweaks.empty())
        {
            auto* tw = new juce::DynamicObject();
            for (const auto& [name, value] : s.tweaks) tw->setProperty (name, (double) value);
            o->setProperty ("tweaks", juce::var (tw));
        }
        sc->setProperty (sceneName (key), juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("tweaks", juce::var (t));
    root->setProperty ("scenes", juce::var (sc));
    for (const auto& [name, l] : { std::pair { "planets", &planets }, std::pair { "math", &math } })
    {
        juce::Array<juce::var> names;
        for (const int k : *l) names.add (sceneName (k));
        root->setProperty (name, names);
    }
    return juce::JSON::toString (juce::var (root), true);
}

void Visuals::applyScene()
{
    tweaks = base;
    const auto it = scenes.find (activeScene);
    if (it == scenes.end()) return;
    const auto& over = it->second.tweaks;
#define TB_OVER(name) if (const auto f = over.find (#name); f != over.end()) tweaks.name = f->second;
    TB_TWEAKS (TB_OVER)
#undef TB_OVER
}

void Visuals::setActiveScene (int scene)
{
    if (scene == activeScene) return;
    reconcile();
    activeScene = scene;
    applyScene();
}

void Visuals::reconcile()
{
    const Tweaks now = tweaks;
    applyScene(); // tweaks = то, что следует из файла
    const auto it = scenes.find (activeScene);
#define TB_REC(name) if (now.name != tweaks.name) \
    { if (it != scenes.end() && it->second.tweaks.count (#name) > 0) it->second.tweaks[#name] = now.name; else base.name = now.name; }
    TB_TWEAKS (TB_REC)
#undef TB_REC
    applyScene();
}

void Visuals::save()
{
    reconcile();
    auto v = juce::JSON::parse (toJson());
    if (auto* o = v.getDynamicObject())
    {
        o->setProperty ("assetRoot", assetRoot);
        if (liveDir() != juce::File()) o->setProperty ("snap", snap);
    }
    const auto f = visualsFile();
    f.getParentDirectory().createDirectory();
    lastText = juce::JSON::toString (v, false);
    f.replaceWithText (lastText, false, false, "\n");
    lastStamp = f.getLastModificationTime().toMilliseconds();
    lastSize = f.getSize();
}
#undef TB_TWEAKS
} // namespace celestial
