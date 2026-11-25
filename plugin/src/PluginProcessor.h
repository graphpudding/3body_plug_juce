#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <array>
#include <mutex>

// Real-time MIDI generator: the WebView UI pushes note-on/off events as bodies
// cross orbit rings; these are queued lock-free and drained into the outgoing
// MIDI buffer each audio block. No sequencing/looping — output is live.
class ThreeBodySynthProcessor : public juce::AudioProcessor
{
public:
    ThreeBodySynthProcessor();
    ~ThreeBodySynthProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    // Real-time MIDI push from the UI/message thread (lock-free, RT-safe).
    // Raw 3-byte channel-voice message (note on/off, pitch bend, ...).
    void pushRaw (int status, int data1, int data2);
    void panic(); // request all-notes-off

    // Opaque UI state persistence (JSON blob from JS).
    void setUIState (const juce::String& json);
    juce::String getUIState() const;

    // Transport snapshot (read by the Editor for the JS bridge).
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<bool>   hostIsPlaying { false };
    std::atomic<double> hostPpqPosition { 0.0 };

private:
    struct RawMidi { juce::uint8 status, d1, d2; };

    static constexpr int kFifoCapacity = 4096;
    juce::AbstractFifo midiFifo { kFifoCapacity };
    std::array<RawMidi, kFifoCapacity> midiRing {};

    // active[channel][note] — owned by audio thread, for panic note-offs.
    std::array<std::array<bool, 128>, 16> activeNotes {};
    std::atomic<bool> panicFlag { false };
    bool wasPlaying = false;

    mutable std::mutex stateMutex;
    juce::String uiStateJson;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodySynthProcessor)
};
