#pragma once

#include "MidiProcessor.h"
#include "MidiPanel.h"
#include "BodyStrip.h"
#include "BodyDrum.h"
#include "SystemPicker.h"
#include "Hud.h"
#include "SynthCorner.h"
#include "ui/Theme.h"
#include "ui/SceneView.h"
#if THREEBODY_LICENSING
 #include <nexora/ui/LicenseOverlay.h>
#endif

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
    BodyDrum strip; // тела — барабаном вдоль левого края (прежняя полоса плашек — BodyStrip.h)
    SystemButton systemButton;   // слева сверху: текущая система, клик — меню систем поверх сцены
    TimeStrip timeStrip;         // сверху по центру: скорость времени
    Transport transport;         // под сценой по центру: play / pause, reset
    ViewIcons viewIcons;         // справа сверху: кольца нот, настройки, dev-окна
    juce::TooltipWindow tooltips { this, 600 };
    // жест окна для DAW: от нажатия мыши где угодно в окне до отпускания и закрытия списка — правки параметров
    // хоста за это время идут одним жестом (запись автоматизации в режиме Touch)
    struct UiGesture : juce::MouseListener, juce::Timer
    {
        ThreeBodyMidiProcessor* p = nullptr;
        bool active = false;
        int idle = 0;
        void mouseDown (const juce::MouseEvent&) override
        {
            if (! active) { p->beginUiGesture(); active = true; }
            idle = 0;
            startTimerHz (20);
        }
        void timerCallback() override
        {
            const bool held = juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()
                           || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
            if (held) { idle = 0; return; }
            if (++idle < 3) return; // ~0,1 с: выбор в списке применяется уже после его закрытия
            stopTimer();
            active = false;
            p->endUiGesture();
        }
        void end() { stopTimer(); if (active) { active = false; p->endUiGesture(); } }
    } uiGesture;
    // Клавиатура: кнопки, списки и ползунки окна фокус не держат — иначе Enter в DAW (поиск в браузере Bitwig)
    // нажал бы последнюю кликнутую кнопку (Sound). Фокус оставляем только полям ввода и меню систем (Esc)
    struct FocusGuard : juce::FocusChangeListener
    {
        juce::Component* editor = nullptr;
        juce::Component* keep = nullptr;
        void globalFocusChanged (juce::Component* c) override
        {
            if (c == nullptr || editor == nullptr || ! editor->isParentOf (c)) return;
            if (dynamic_cast<juce::TextEditor*> (c) != nullptr || (keep != nullptr && (c == keep || keep->isParentOf (c)))) return;
            juce::Component::unfocusAllComponents();
        }
    } focusGuard;
    SynthCorner synthCorner;     // правый нижний угол: синт выделенного извлекателя
    SystemPicker systemPicker;
    juce::Viewport viewport;
    juce::OpenGLContext glContext;
#if THREEBODY_LICENSING
    // поверх всего, пока плагин заблокирован; значок Trial/Licensed — сверху по центру, под скоростью времени
    nexora::LicenseOverlay licenseOverlay;
    nexora::LicenseBadge licenseBadge;
#endif

    static constexpr int kPanelWidth = 270;
    static constexpr int kDockHeight = 150; // панель — док внизу окна: сцена сверху целиком

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThreeBodyMidiEditor)
};
