// Записывает состояния 0.3.1 для тестов совместимости (не коммитится).
#include <JuceHeader.h>
#include "../src/midi/MidiProcessor.h"
#include "../src/midi/MidiParams.h"
#if THREEBODY_SOUND
 #include "../src/midi/SoundBank.h"
#endif

static std::unique_ptr<ThreeBodyMidiProcessor> make()
{
    std::unique_ptr<ThreeBodyMidiProcessor> p (dynamic_cast<ThreeBodyMidiProcessor*> (createPluginFilter()));
    p->setRateAndBufferSizeDetails (48000, 256);
    p->prepareToPlay (48000, 256);
    return p;
}
static void setParam (ThreeBodyMidiProcessor& p, const char* id, float v)
{
    auto* prm = p.getAPVTS().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}
static void save (ThreeBodyMidiProcessor& p, const juce::String& dir, const char* name)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    juce::File (dir).getChildFile (name).replaceWithData (mb.getData(), mb.getSize());
    std::printf ("%s: %d bytes\n", name, (int) mb.getSize());
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::String dir = argc > 1 ? argv[1] : ".";
    { auto p = make(); save (*p, dir, "v031_default.bin"); }
    {
        auto a = make();
        a->loadScenario (tb::Scenario::DoubleBinary, false);
        a->setBodyRole (1, tb::Role::Carrier);
        a->setBodyScale (1, 2);
        a->setBodyMass (0, 3.5);
        a->setBodySplit (3, true);
        a->setBodyMute (3, true);
        a->setBodyFieldScale (0, 2.0);
        setParam (*a, mid::timeSpeed, 3.0f);
        setParam (*a, mid::root, 50.0f);
        setParam (*a, mid::outMode, 1.0f);
        save (*a, dir, "v031_edits.bin");
    }
    {
        auto a = make();
        a->loadScenario (tb::Scenario::MusComet, false);
        tb::FieldNotes n;
        n.octaves = 2; n.shift = -1; n.root = 50; n.inverted = true; n.customMask = 0x0091; n.curve[1] = 0.1f;
        a->setBodyNotes (0, n);
        a->setBodyScale (0, tb::kCustomScale);
        a->setSpaceMode (tb::SpaceMode::Sequence);
        a->setSpaceOver (true);
        a->setBodyScale (ThreeBodyMidiProcessor::kSpace, 2);
        a->setBodyOrbit (0, -0.4, 1.2);
        save (*a, dir, "v031_notes_space.bin");
    }
#if THREEBODY_SOUND
    {
        using SB = SoundBank;
        auto a = make();
        a->loadScenario (tb::Scenario::MusCanon, false);
        setParam (*a, mid::sound, 1.0f);
        auto& bank = a->soundBank();
        bank.setType (1, 0, SB::Noise);
        bank.applyPreset (1, 0, SB::Noise, 10);
        bank.params (1, 0, SB::Noise).getParameter ("sn_macro")->setValueNotifyingHost (0.9f);
        save (*a, dir, "v031_sound.bin");
    }
#endif
    return 0;
}
