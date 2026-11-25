#include "PluginProcessor.h"
#include "PluginEditor.h"

ThreeBodySynthProcessor::ThreeBodySynthProcessor()
    : AudioProcessor (BusesProperties()
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

ThreeBodySynthProcessor::~ThreeBodySynthProcessor()
{
}

void ThreeBodySynthProcessor::prepareToPlay (double, int)
{
    midiFifo.reset();
    for (auto& ch : activeNotes) ch.fill (false);
    panicFlag.store (false);
    wasPlaying = false;
}

bool ThreeBodySynthProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    auto mainOutput = layouts.getMainOutputChannelSet();
    return mainOutput == juce::AudioChannelSet::mono()
        || mainOutput == juce::AudioChannelSet::stereo();
}

void ThreeBodySynthProcessor::pushRaw (int status, int data1, int data2)
{
    const RawMidi m {
        (juce::uint8) (status & 0xff),
        (juce::uint8) juce::jlimit (0, 127, data1),
        (juce::uint8) juce::jlimit (0, 127, data2)
    };

    int start1, size1, start2, size2;
    midiFifo.prepareToWrite (1, start1, size1, start2, size2);
    if (size1 > 0)
        midiRing[(size_t) start1] = m;
    else if (size2 > 0)
        midiRing[(size_t) start2] = m;
    midiFifo.finishedWrite ((size1 + size2) > 0 ? 1 : 0);
}

void ThreeBodySynthProcessor::panic()
{
    panicFlag.store (true, std::memory_order_relaxed);
}

void ThreeBodySynthProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                            juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    midi.clear();

    // Transport snapshot for the JS bridge; also panic on host stop.
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            hostBpm.store (pos->getBpm().orFallback (120.0), std::memory_order_relaxed);
            const bool playing = pos->getIsPlaying();
            hostIsPlaying.store (playing, std::memory_order_relaxed);
            hostPpqPosition.store (pos->getPpqPosition().orFallback (0.0), std::memory_order_relaxed);

            if (wasPlaying && ! playing)
                panicFlag.store (true, std::memory_order_relaxed);
            wasPlaying = playing;
        }
    }

    // Drain queued MIDI into this block (at sample offset 0).
    const int ready = midiFifo.getNumReady();
    if (ready > 0)
    {
        int s1, n1, s2, n2;
        midiFifo.prepareToRead (ready, s1, n1, s2, n2);

        auto emit = [&] (const RawMidi& e)
        {
            midi.addEvent (juce::MidiMessage (e.status, e.d1, e.d2), 0);

            // Track note on/off per channel for panic.
            const int type = e.status & 0xf0;
            const int ch = e.status & 0x0f;
            if (type == 0x90 && e.d2 > 0)
                activeNotes[(size_t) ch][(size_t) e.d1] = true;
            else if (type == 0x80 || (type == 0x90 && e.d2 == 0))
                activeNotes[(size_t) ch][(size_t) e.d1] = false;
        };

        for (int i = 0; i < n1; ++i) emit (midiRing[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) emit (midiRing[(size_t) (s2 + i)]);
        midiFifo.finishedRead (n1 + n2);
    }

    // All-notes-off request (UI reset / host stop): note-offs + centre bends.
    if (panicFlag.exchange (false, std::memory_order_relaxed))
    {
        for (int ch = 0; ch < 16; ++ch)
        {
            for (int m = 0; m < 128; ++m)
            {
                if (activeNotes[(size_t) ch][(size_t) m])
                {
                    midi.addEvent (juce::MidiMessage::noteOff (ch + 1, m), 0);
                    activeNotes[(size_t) ch][(size_t) m] = false;
                }
            }
            midi.addEvent (juce::MidiMessage::pitchWheel (ch + 1, 8192), 0);
        }
    }
}

void ThreeBodySynthProcessor::setUIState (const juce::String& json)
{
    std::lock_guard<std::mutex> lock (stateMutex);
    uiStateJson = json;
}

juce::String ThreeBodySynthProcessor::getUIState() const
{
    std::lock_guard<std::mutex> lock (stateMutex);
    return uiStateJson;
}

void ThreeBodySynthProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    std::lock_guard<std::mutex> lock (stateMutex);
    if (uiStateJson.isNotEmpty())
        destData.append (uiStateJson.toRawUTF8(), uiStateJson.getNumBytesAsUTF8());
}

void ThreeBodySynthProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    std::lock_guard<std::mutex> lock (stateMutex);
    uiStateJson = juce::String::fromUTF8 (static_cast<const char*> (data), sizeInBytes);
}

juce::AudioProcessorEditor* ThreeBodySynthProcessor::createEditor()
{
    return new ThreeBodySynthEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ThreeBodySynthProcessor();
}
