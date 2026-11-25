#pragma once

#include "../PluginProcessor.h"
#include <memory>
#include <vector>

// Окно настроек модуля одного извлекателя. Это панель поверх окна плагина (а не
// отдельное системное окно — те в Linux-хостах ведут себя ненадёжно): заголовок
// перетаскивается, × закрывает. Набор контролов зависит от типа модуля.
class ModuleSettingsPanel : public juce::Component,
                            private juce::ChangeListener
{
public:
    explicit ModuleSettingsPanel (ThreeBodyPadProcessor&);
    ~ModuleSettingsPanel() override;

    void open (int bodyIndex);
    void close();
    int getBody() const { return body; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    struct Param
    {
        juce::String label;
        float tb::ModuleSettings::* field;
        double min, max, centre;
        juce::String (*format) (double);
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void rebuild();

    ThreeBodyPadProcessor& processor;
    int body = -1;
    tb::ModuleType shownType = tb::ModuleType::Resonator;

    juce::TextButton closeButton { juce::CharPointer_UTF8 ("\xc3\x97") };
    std::vector<Param> params;
    std::vector<std::unique_ptr<juce::Slider>> sliders;
    juce::ComponentDragger dragger;

    static constexpr int kHeader = 30, kRow = 40, kWidth = 300;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModuleSettingsPanel)
};
