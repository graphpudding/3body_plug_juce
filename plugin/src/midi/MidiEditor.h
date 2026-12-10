#pragma once

#include "MidiProcessor.h"
#include "MidiPanel.h"
#include "BodyStrip.h"
#include "ui/Theme.h"
#include "ui/SceneView.h"

class ThreeBodyMidiEditor : public juce::AudioProcessorEditor
{
public:
    explicit ThreeBodyMidiEditor (ThreeBodyMidiProcessor&);
    ~ThreeBodyMidiEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    void setGpu (bool on);

    ThreeBodyMidiProcessor& processorRef;
    ThemeLookAndFeel lnf;
    SceneView scene;
    MidiPanel panel;
    // dev-хуки (заполняются только при THREEBODY_DEV_HOOKS — он задан не для всех файлов, поэтому поля есть всегда)
    // THREEBODY_FAKE_AUDIO=1: без аудиоустройства (Standalone) — гонять processBlock по таймеру, чтобы шла симуляция
    struct FakeAudio : juce::Timer
    {
        ThreeBodyMidiProcessor* p = nullptr;
        juce::AudioBuffer<float> buf { 2, 512 };
        juce::MidiBuffer midi;
        double last = 0, debt = 0;
        void timerCallback() override
        {
            const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
            debt += last > 0 ? now - last : 0;
            last = now;
            for (int k = 0; debt >= 512.0 / 48000.0 && k < 8; ++k) { buf.clear(); midi.clear(); p->processBlock (buf, midi); debt -= 512.0 / 48000.0; }
        }
    } fakeAudio;
    juce::Component* sceneDev = nullptr; // dev-хук THREEBODY_SCENE_DEV
    BodyStrip strip;
    juce::Viewport viewport;
    juce::OpenGLContext glContext;

    static constexpr int kPanelWidth = 270;
    static constexpr int kDockHeight = 208; // панель — док внизу окна: сцена сверху целиком

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyMidiEditor)
};
