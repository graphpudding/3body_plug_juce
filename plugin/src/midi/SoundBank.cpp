#include "SoundBank.h"

#include <algorithm>

// Держатель скрытых параметров синта: APVTS нужен процессор-владелец. Хост его не видит —
// параметры живут здесь, а не у плагина (иначе сотни ручек в списке автоматизации DAW).
template <class Embedded>
struct SoundBank::Holder final : juce::AudioProcessor
{
    Holder (const char* stateType, const char* prefix) : state (*this, nullptr, stateType, layout (prefix)) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout (const char* prefix)
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        Embedded::addParameters (l, prefix);
        return l;
    }

    using AudioProcessor::processBlock;
    const juce::String getName() const override { return "Instrument"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    juce::AudioProcessorValueTreeState state;
};

// Синт одной пары: оба типа живут всегда (переключение без аллокаций в аудиопотоке), считается
// выбранный и тот, у кого ещё звучит хвост.
struct SoundBank::Slot
{
    Holder<space::va_plugin::SpaceVAEmbedded> vaParams { "SpaceVA", kVAPrefix };
    Holder<space::noise_plugin::SpaceNoiseEmbedded> noiseParams { "SpaceNoise", kNoisePrefix };
    space::va_plugin::SpaceVAEmbedded va;
    space::noise_plugin::SpaceNoiseEmbedded noise;
    int body = 0, field = 0;
    std::atomic<int> type { VA };
    std::atomic<int> preset[kNumTypes] {};
    int quiet[kNumTypes] { 1 << 30, 1 << 30 }; // сэмплов без голосов — после хвоста синт не считается
    int tailSamples[kNumTypes] {};
    int playing = VA;                           // аудиопоток: куда сейчас идут ноты
    double pending = 0;                         // аудиопоток: время без кадра (молчащий синт считается реже)
    bool configured[kNumTypes] {};              // аудиопоток: синт хоть раз получил настройки (до первой ноты)

    int voices (int t) noexcept { return t == VA ? va.engine().getNumActiveVoices() : noise.engine().getNumActiveVoices(); }
    bool silent (int t) noexcept { return voices (t) == 0 && quiet[t] > tailSamples[t]; }
};

namespace {
// по умолчанию — Space VA с чёткими нотами; у соседних пар разные: Orbit Lead, Drift Keys, Beacon,
// Supersaw Horizon, Init, Star Pluck; у пар со Space — Nebula Pad. Space Noise — свой набор.
constexpr int kClearVA[] { 4, 5, 7, 6, 2, 0 };
constexpr int kNoiseSet[] { 1, 6, 5, 12, 11, 14, 7, 13, 9, 8, 15, 3, 16, 2, 10, 17 };
constexpr int kMaxChunk = 64;

int defaultVA (int body, int field) { return field == SoundBank::kSpaceField ? 1 : kClearVA[(body + field) % 6]; }
int defaultNoise (int body, int field) { return kNoiseSet[(body * 3 + field) % 16]; }
} // namespace

SoundBank::SoundBank() = default;
SoundBank::~SoundBank() = default;

SoundBank::Slot* SoundBank::pairAt (int body, int field) const noexcept
{
    if (body < 0 || body >= tb::kMaxBodies || field < 0 || field >= kFields) return nullptr;
    return table[(size_t) key (body, field)].load (std::memory_order_acquire);
}

SoundBank::Slot& SoundBank::pair (int body, int field)
{
    body = juce::jlimit (0, tb::kMaxBodies - 1, body);
    field = juce::jlimit (0, kFields - 1, field);
    if (auto* s = pairAt (body, field)) return *s;
    const std::lock_guard<std::mutex> lock (createLock);
    if (auto* s = pairAt (body, field)) return *s;
    auto s = std::make_unique<Slot>();
    s->body = body;
    s->field = field;
    s->va.attach (s->vaParams.state, kVAPrefix);
    s->noise.attach (s->noiseParams.state, kNoisePrefix);
    s->va.applyPreset (defaultVA (body, field));
    s->noise.applyPreset (defaultNoise (body, field));
    s->preset[VA].store (defaultVA (body, field));
    s->preset[Noise].store (defaultNoise (body, field));
    // яркость / Intensity — от скорости и ускорения; сближения в звук не идут (у VA их нет вовсе)
    if (auto* close = s->noiseParams.state.getParameter ("sn_phys_close")) close->setValueNotifyingHost (0.0f);
    if (sampleRate > 0)
    {
        s->va.prepare (sampleRate, maxBlock);
        s->noise.prepare (sampleRate, maxBlock);
    }
    auto* raw = s.get();
    owned.push_back (std::move (s));
    table[(size_t) key (body, field)].store (raw, std::memory_order_release); // теперь видит аудиопоток
    return *raw;
}

void SoundBank::ensurePairs (const tb::BodySystem& sys)
{
    for (int i = 0; i < sys.count; ++i)
    {
        if (sys[i].role != tb::Role::Extractor) continue;
        for (int c = 0; c < sys.count; ++c)
            if (sys[c].role == tb::Role::Carrier) pair (i, c);
        pair (i, kSpaceField);
    }
}

void SoundBank::prepare (double sr, int block)
{
    const std::lock_guard<std::mutex> lock (createLock);
    sampleRate = sr;
    maxBlock = block;
    for (auto& s : owned)
    {
        s->va.prepare (sr, block);
        s->noise.prepare (sr, block);
        s->quiet[VA] = s->quiet[Noise] = 1 << 30;
        s->configured[VA] = s->configured[Noise] = false;
    }
}

bool SoundBank::beginBlock (const tb::BodySystem& sys, bool paused, double blockSeconds) noexcept
{
    using space::link::PhysicsFrame;
    frame.count = std::min (sys.count, PhysicsFrame::kMaxBodies);
    frame.paused = paused;
    frame.blockSeconds = blockSeconds;
    for (int i = 0; i < frame.count; ++i)
    {
        const auto& b = sys[i];
        auto& o = frame.bodies[(size_t) i];
        o.role = static_cast<PhysicsFrame::Role> (static_cast<int> (b.role)); // Carrier 0, Extractor 1, Mute 2
        o.mass = b.mass;
        o.position[0] = b.position.x;         o.position[1] = b.position.y;         o.position[2] = b.position.z;
        o.velocity[0] = b.velocity.x;         o.velocity[1] = b.velocity.y;         o.velocity[2] = b.velocity.z;
        o.acceleration[0] = b.acceleration.x; o.acceleration[1] = b.acceleration.y; o.acceleration[2] = b.acceleration.z;
    }
    bool switched = false;
    for (auto& cell : table)
    {
        auto* sp = cell.load (std::memory_order_acquire);
        if (sp == nullptr) continue;
        auto& s = *sp;
        const int want = s.type.load (std::memory_order_relaxed);
        if (want != s.playing)
        {
            // сменили синт: старый отпускает ноты (хвост доигрывает), новый получит их заново
            if (s.playing == VA) s.va.engine().allNotesOff(); else s.noise.engine().allNotesOff();
            s.playing = want;
            switched = true;
        }
        // пара этой сцены: извлекатель и его поле на месте
        const bool used = s.body < frame.count && sys[s.body].role == tb::Role::Extractor
                       && (s.field == kSpaceField || (s.field < frame.count && sys[s.field].role == tb::Role::Carrier));
        // молчащий синт своей пары — кадр раз в ~50 мс (анализатор копит «обычные» значения, чтобы первая нота
        // сразу звучала по физике); звучащий — каждый блок
        s.pending += blockSeconds;
        const bool idle = s.silent (s.playing);
        if (idle && s.pending < 0.05 && s.configured[s.playing]) continue;
        frame.blockSeconds = s.pending;
        s.pending = 0;
        for (int t = 0; t < kNumTypes; ++t)
        {
            if ((t != s.playing || ! used) && s.silent (t) && (t != s.playing || s.configured[t])) continue;
            s.configured[t] = true;
            // кадр — каждому звучащему синту: голос следует физике своего тела (близость — ко всем телам)
            if (t == VA)
            {
                s.va.beginBlock (&frame);
                s.tailSamples[t] = (int) (s.va.getTailSeconds() * sampleRate) + 1024;
            }
            else
            {
                s.noise.beginBlock (&frame);
                s.tailSamples[t] = (int) (s.noise.getTailSeconds() * sampleRate) + 1024;
            }
        }
    }
    return switched;
}

void SoundBank::event (const tb::MidiEvent& e, int bendRange) noexcept
{
    if (e.midi) return;
    auto* sp = pairAt (e.body, fieldOf (e.source));
    if (sp == nullptr || ! sp->configured[sp->playing]) return; // пары нет / ещё без настроек — нота не звучит
    auto& s = *sp;
    const float semis = (float) (e.data1 - 8192) / 8192.0f * (float) bendRange;
    auto send = [&] (auto& engine)
    {
        switch (e.type)
        {
            case tb::MidiEvent::NoteOn:     engine.noteOn (e.data1, (float) e.data2 / 127.0f, e.body); break;
            case tb::MidiEvent::NoteOff:    engine.noteOff (e.data1, e.body); break;
            case tb::MidiEvent::PitchBend:  engine.setBodyPitch (e.body, semis); break;
            case tb::MidiEvent::Controller: break;
        }
    };
    if (s.playing == VA) send (s.va.engine()); else send (s.noise.engine());
    if (e.type == tb::MidiEvent::NoteOn) s.quiet[s.playing] = 0;
}

void SoundBank::renderAdd (float* l, float* r, int n, float gain) noexcept
{
    float bl[kMaxChunk], br[kMaxChunk];
    for (auto& cell : table)
    {
        auto* sp = cell.load (std::memory_order_acquire);
        if (sp == nullptr) continue;
        auto& s = *sp;
        for (int t = 0; t < kNumTypes; ++t)
        {
            if (s.voices (t) > 0) s.quiet[t] = 0;
            else if (s.quiet[t] > s.tailSamples[t]) continue; // молчит и хвост доиграл — не считать
            for (int pos = 0; pos < n; pos += kMaxChunk)
            {
                const int m = std::min (kMaxChunk, n - pos);
                if (t == VA) s.va.render (bl, br, m); else s.noise.render (bl, br, m);
                if (r != nullptr)
                    for (int k = 0; k < m; ++k) { l[pos + k] += gain * bl[k]; r[pos + k] += gain * br[k]; }
                else
                    for (int k = 0; k < m; ++k) l[pos + k] += gain * 0.5f * (bl[k] + br[k]);
            }
            if (s.voices (t) == 0) s.quiet[t] += n;
        }
    }
}

void SoundBank::allNotesOff() noexcept
{
    for (auto& cell : table)
        if (auto* s = cell.load (std::memory_order_acquire)) { s->va.engine().allNotesOff(); s->noise.engine().allNotesOff(); }
}

void SoundBank::resetAll() noexcept
{
    for (auto& cell : table)
        if (auto* s = cell.load (std::memory_order_acquire)) { s->va.resetAll(); s->noise.resetAll(); }
}

double SoundBank::tailSeconds() const noexcept
{
    double t = 0;
    for (const auto& cell : table)
        if (auto* s = cell.load (std::memory_order_acquire)) t = std::max ({ t, s->va.getTailSeconds(), s->noise.getTailSeconds() });
    return t;
}

int SoundBank::activeVoices (int body, int field) const noexcept
{
    auto* s = pairAt (body, field);
    return s == nullptr ? 0 : s->voices (VA) + s->voices (Noise);
}

juce::AudioProcessorValueTreeState& SoundBank::params (int body, int field, int t)
{
    auto& s = pair (body, field);
    return t == VA ? s.vaParams.state : s.noiseParams.state;
}

int SoundBank::typeOf (int body, int field) { return pair (body, field).type.load(); }

void SoundBank::setType (int body, int field, int t)
{
    if (t >= 0 && t < kNumTypes) pair (body, field).type.store (t);
}

int SoundBank::numPresets (int t) const
{
    static const space::va_plugin::SpaceVAEmbedded va;
    static const space::noise_plugin::SpaceNoiseEmbedded noise;
    return t == VA ? va.getNumPresets() : noise.getNumPresets();
}

juce::String SoundBank::presetName (int t, int i) const
{
    static const space::va_plugin::SpaceVAEmbedded va;
    static const space::noise_plugin::SpaceNoiseEmbedded noise;
    return t == VA ? va.getPresetName (i) : noise.getPresetName (i);
}

int SoundBank::presetOf (int body, int field, int t) { return pair (body, field).preset[juce::jlimit (0, 1, t)].load(); }

void SoundBank::applyPreset (int body, int field, int t, int index)
{
    if (t < 0 || t >= kNumTypes) return;
    auto& s = pair (body, field);
    if (t == VA) s.va.applyPreset (index); else s.noise.applyPreset (index);
    s.preset[t].store (index);
}

juce::ValueTree SoundBank::saveState() const
{
    juce::ValueTree t ("Sound");
    for (const auto& s : owned)
    {
        juce::ValueTree b ("Pair");
        b.setProperty ("body", s->body, nullptr);
        b.setProperty ("field", s->field, nullptr);
        b.setProperty ("type", s->type.load(), nullptr);
        b.setProperty ("presetVA", s->preset[VA].load(), nullptr);
        b.setProperty ("presetNoise", s->preset[Noise].load(), nullptr);
        b.addChild (s->vaParams.state.copyState(), -1, nullptr);
        b.addChild (s->noiseParams.state.copyState(), -1, nullptr);
        t.addChild (b, -1, nullptr);
    }
    return t;
}

void SoundBank::loadState (const juce::ValueTree& t)
{
    for (int c = 0; c < t.getNumChildren(); ++c)
    {
        const auto b = t.getChild (c);
        if (! b.hasType ("Pair")) continue;
        const int body = b.getProperty ("body", -1), field = b.getProperty ("field", -1);
        if (body < 0 || body >= tb::kMaxBodies || field < 0 || field >= kFields) continue;
        auto& s = pair (body, field);
        for (auto* st : { &s.vaParams.state, &s.noiseParams.state })
        {
            const auto p = b.getChildWithName (st->state.getType());
            if (p.isValid()) st->replaceState (p.createCopy());
        }
        s.type.store (juce::jlimit (0, kNumTypes - 1, (int) b.getProperty ("type", VA)));
        s.preset[VA].store ((int) b.getProperty ("presetVA", defaultVA (body, field)));
        s.preset[Noise].store ((int) b.getProperty ("presetNoise", defaultNoise (body, field)));
    }
}
