#include "Celestial.h"
#include "core/Scenarios.h"

namespace celestial
{
namespace
{
// Вид по умолчанию (то, что «Copy values» в dev-панели Scene): вставить сюда целиком.
const char* const kDefaults = R"json({})json";

juce::File appDir()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("3BodyMIDI3D");
}

juce::File visualsFile() { return appDir().getChildFile ("visuals.json"); }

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

Visuals::Visuals()
{
    // умолчания из кода, поверх — правки этого компьютера (по сценариям и ручкам)
    fromJson (juce::JSON::parse (juce::String (kDefaults)));
    if (const auto f = visualsFile(); f.existsAsFile()) fromJson (juce::JSON::parse (f.loadFileAsString()));
}

void Visuals::resetToDefaults()
{
    const auto root = assetRoot;
    scenes.clear();
    tweaks = {};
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

#define TB_TWEAKS(X) X (bloom) X (ibl) X (starLight) X (term) X (shipKey) X (shipFill) X (halo) X (flame) X (flameLen) \
                     X (trail) X (trailLen) X (layers) \
                     X (starK) X (coronaK) X (atmoK) X (shipSize) X (rimK) X (selfIllum) X (nav) X (engine) \
                     X (skyBrightness) X (starBrightness) X (starDensity) X (starSize) X (skyYaw) X (skyPitch)

void Visuals::fromJson (const juce::var& v)
{
    if (! v.isObject()) return;
    if (v.hasProperty ("assetRoot")) assetRoot = v["assetRoot"].toString();
    const auto t = v["tweaks"];
#define TB_READ(name) tweaks.name = num (t, #name, tweaks.name); // нет в JSON — остаётся как было
    TB_TWEAKS (TB_READ)
#undef TB_READ
    if (auto* obj = v["scenes"].getDynamicObject())
        for (const auto& p : obj->getProperties())
        {
            SceneVis s;
            s.env = p.value["env"].toString();
            if (auto* bodies = p.value["bodies"].getArray())
                for (const auto& b : *bodies)
                    s.bodies.push_back ({ b["asset"].toString(), num (b, "size", 1.0f), num (b, "spin", 1.0f) });
            if (const int key = sceneFromName (p.name.toString()); key >= 0) scenes[key] = s;
        }
}

juce::String Visuals::toJson() const
{
    auto* t = new juce::DynamicObject();
#define TB_WRITE(name) t->setProperty (#name, (double) tweaks.name);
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
            bodies.add (juce::var (bo));
        }
        o->setProperty ("bodies", bodies);
        sc->setProperty (sceneName (key), juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("tweaks", juce::var (t));
    root->setProperty ("scenes", juce::var (sc));
    return juce::JSON::toString (juce::var (root), true);
}

void Visuals::save()
{
    auto v = juce::JSON::parse (toJson());
    if (auto* o = v.getDynamicObject()) o->setProperty ("assetRoot", assetRoot);
    visualsFile().getParentDirectory().createDirectory();
    visualsFile().replaceWithText (juce::JSON::toString (v, false));
}
#undef TB_TWEAKS
} // namespace celestial
