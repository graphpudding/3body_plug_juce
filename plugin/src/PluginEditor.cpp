#include "PluginEditor.h"

ThreeBodyPadEditor::ThreeBodyPadEditor (ThreeBodyPadProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      scene (p),
      panel (p, [this] { scene.syncFromViewState(); }),
      moduleSettings (p)
{
    setLookAndFeel (&lnf);

    addAndMakeVisible (scene);
    viewport.setViewedComponent (&panel, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    panel.onGpuToggled = [this] (bool on) { setGpu (on); };
    panel.onEditModule = [this] (int body) { openModuleSettings (body); };
    addChildComponent (moduleSettings);

    setResizable (true, true);
    setResizeLimits (820, 560, 2560, 1600);
    setSize (1180, 780);

    setGpu (processorRef.getViewState().getProperty ("gpu", false));

#if THREEBODY_DEV_HOOKS
    // Отладка (только -DTHREEBODY_DEV_HOOKS=ON):
    //   THREEBODY_SCENARIO=n — сценарий при открытии; THREEBODY_GPU=1 — включить GPU;
    //   THREEBODY_SNAPSHOT=/path/shot.png — через THREEBODY_SNAPSHOT_MS (4000) снимок окна и панели.
    if (const auto sc = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SCENARIO", {}); sc.isNotEmpty())
        processorRef.loadScenario ((tb::Scenario) juce::jlimit (0, tb::kNumPadScenarios - 1, sc.getIntValue()), false);
    if (juce::SystemStats::getEnvironmentVariable ("THREEBODY_GPU", {}) == "1")
        setGpu (true);
    if (const auto ed = juce::SystemStats::getEnvironmentVariable ("THREEBODY_EDIT", {}); ed.isNotEmpty())
    {
        // THREEBODY_EDIT_TYPE=k — сначала поставить телу модуль типа k
        if (const auto ty = juce::SystemStats::getEnvironmentVariable ("THREEBODY_EDIT_TYPE", {}); ty.isNotEmpty())
        {
            auto m = processorRef.getConfig().modules[(size_t) juce::jlimit (0, tb::kMaxBodies - 1, ed.getIntValue())];
            m.type = (tb::ModuleType) juce::jlimit (0, tb::kNumModuleTypes - 1, ty.getIntValue());
            processorRef.setBodyModule (ed.getIntValue(), m);
        }
        openModuleSettings (ed.getIntValue()); // окно настроек модуля тела n
    }
    const auto snapPath = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT", {});
    if (snapPath.isNotEmpty())
    {
        juce::Component::SafePointer<ThreeBodyPadEditor> self (this);
        const int delayMs = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT_MS", "4000").getIntValue();
        juce::Timer::callAfterDelay (delayMs, [self, snapPath]
        {
            if (self == nullptr) return;
            const auto img = self->createComponentSnapshot (self->getLocalBounds());
            juce::File f (snapPath);
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
            // и панель целиком (без прокрутки)
            const auto pimg = self->panel.createComponentSnapshot (self->panel.getLocalBounds());
            juce::File pf (snapPath.upToLastOccurrenceOf (".", false, false) + "_panel.png");
            pf.deleteFile();
            juce::FileOutputStream pout (pf);
            juce::PNGImageFormat().writeImageToStream (pimg, pout);

            // замер: 30 offscreen-отрисовок сцены (тот же paint, что и на экране)
            for (auto& v : self->scene.sectionMs) v = 0;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            for (int i = 0; i < 30; ++i)
                self->scene.createComponentSnapshot (self->scene.getLocalBounds());
            std::printf ("[dev] scene paint avg %.2f ms (%dx%d)\n",
                         (juce::Time::getMillisecondCounterHiRes() - t0) / 30.0, self->scene.getWidth(), self->scene.getHeight());
            const char* names[] { "grid", "fields", "trails", "bodies", "bloom", "readout" };
            for (int i = 0; i < 6; ++i)
                std::printf ("[dev]   %-8s %.2f ms\n", names[i], self->scene.sectionMs[i] / 30.0);
            std::fflush (stdout);
        });
    }
#endif
}

void ThreeBodyPadEditor::openModuleSettings (int body)
{
    const bool wasOpen = moduleSettings.isVisible();
    moduleSettings.open (body);
    if (! wasOpen) // первый раз — справа от панели, сверху
        moduleSettings.setTopLeftPosition (viewport.getRight() + 20, 20);
}

ThreeBodyPadEditor::~ThreeBodyPadEditor()
{
    glContext.detach();
    setLookAndFeel (nullptr);
}

void ThreeBodyPadEditor::setGpu (bool on)
{
    // Тот же код рисования juce::Graphics, только рендер через OpenGL.
    if (on && ! glContext.isAttached())
        glContext.attachTo (*this);
    else if (! on && glContext.isAttached())
        glContext.detach();
}

void ThreeBodyPadEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
}

void ThreeBodyPadEditor::paintOverChildren (juce::Graphics& g)
{
    // рамка панели поверх сцены
    auto r = viewport.getBounds().toFloat();
    g.setColour (theme::line);
    g.drawRoundedRectangle (r.expanded (0.5f), 10.0f, 1.0f);
}

void ThreeBodyPadEditor::resized()
{
    scene.setBounds (getLocalBounds());
    auto panelArea = getLocalBounds().reduced (14).removeFromLeft (kPanelWidth);
    viewport.setBounds (panelArea);
    panel.setSize (kPanelWidth - viewport.getScrollBarThickness(), panel.getIdealHeight());
    scene.setPanelBounds (panelArea);
}
