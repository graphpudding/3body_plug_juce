#pragma once

#include "MidiProcessor.h"
#include <functional>
#include <memory>
#include <vector>

// Боковая панель 3Body MIDI (как у Pad): симуляция, вид, ноты, MIDI, карточки тел.
class MidiPanel : public juce::Component,
                  private juce::ChangeListener,
                  private juce::Timer
{
public:
#if THREEBODY_FILAMENT
    juce::Component* openSceneDev(); // dev-хук: открыть окно Scene (dev), вернуть его содержимое
#endif
    MidiPanel (ThreeBodyMidiProcessor&, std::function<void()> onViewChanged);
    ~MidiPanel() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    int getIdealHeight() const { return idealHeight; }
    int getIdealWidth() const { return idealWidth; }
    // док внизу окна (колонки слева направо) вместо боковой колонки
    void setDock (bool on) { if (dock != on) { dock = on; layoutRows(); } }
    bool isDock() const { return dock; }
    void selectionChanged() { rebuildBodies(); } // выделили другое тело (полоса сверху / клик по сцене)


private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Row
    {
        enum Kind { Header, Labelled, Single, Pair } kind = Single;
        juce::String text;
        juce::Component* a = nullptr;
        juce::Component* b = nullptr;
        int height = 26;
        int y = 0;              // где строка оказалась при раскладке
        int x = 0, w = 0;
    };

    class BodyCard;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void rebuildBodies();
    void refreshSystemControls();
    void fillScenarioBox();
    void showScenario();
    int shownListsGen = -1;     // Visuals::listsGeneration, по которому собрано меню сцен
    void fixViewState();
    void layoutRows();
    void layoutDock();
    bool dock = false;
    int idealWidth = 260;
    // система, транспорт, скорость времени и вид вынесены на сцену (SystemPicker.h, Hud.h, BodyDrum.h) — в панели их нет
    static constexpr bool kHud = true;
    // переход между карточками: снимок прежнего вида гаснет, новая карточка всплывает
    juce::Image ghost;
    float ghostAlpha = 0.0f;
    int animKey = -1;
    struct Anim : juce::Timer { std::function<void()> tick; double last = 0; void timerCallback() override { if (tick) tick(); } } anim;
public:
    void relayout() { layoutRows(); } // ширина панели в окне изменилась (блок синта в углу) — разложить заново
    void openStarLook() { if (starLookButton.onClick) starLookButton.onClick(); }
private:
    static constexpr int kDockColW = 182, kDockGap = 14, kDockLabelW = 58;

    juce::Slider& makeSlider (const char* paramId, const juce::String& label);
    juce::ToggleButton& makeToggle (const char* paramId, const juce::String& label);
    juce::ComboBox& makeCombo (const char* paramId, const juce::String& label);
    void header (const juce::String& text);

    ThreeBodyMidiProcessor& processor;
    std::function<void()> onViewChanged;

    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<std::unique_ptr<SliderAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<ButtonAttachment>> buttonAttachments;
    std::vector<std::unique_ptr<ComboAttachment>> comboAttachments;
    std::vector<Row> rows;

    juce::ComboBox scenarioBox;            // в 3D — меню Old
    juce::ComboBox planetsBox, mathBox;    // только в 3D
    juce::TextButton playButton { "Pause" }, resetButton { "Reset" };
    std::unique_ptr<ButtonAttachment> playAttachment;

    juce::ComboBox cameraBox;
    juce::ToggleButton advancedButton { "Mass & speed (risky)" };
    juce::ToggleButton ringsButton { "Note rings" };
#if THREEBODY_FILAMENT
    juce::ToggleButton scene3dButton { "3D scene (test)" };
    juce::TextButton starLookButton { "Star look (dev)" };
    std::unique_ptr<juce::DocumentWindow> starLookWindow;
    juce::TextButton sceneDevButton { "Scene (dev)" };
    std::unique_ptr<juce::DocumentWindow> sceneDevWindow;
#endif
    void refreshCameraBox();
    int tailFrom = -1;
    int shownBody = -1;         // чья карточка сейчас в блоке выделенного тела          // строки с этого номера — после карточек тел

    std::vector<std::unique_ptr<BodyCard>> cards;
    SceneSnapshot snap;
    int idealHeight = 600;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiPanel)
};
