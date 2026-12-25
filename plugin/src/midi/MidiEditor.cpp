#include "MidiEditor.h"

#if THREEBODY_LICENSING
namespace
{
    // окно лицензии в цветах 3Body (ui/Theme.h)
    nexora::LicenseUiOptions licenseUi (nexora::LicenseManager& license)
    {
        nexora::LicenseUiOptions o;
        o.buyUrl = license.getConfig().siteUrl.trimCharactersAtEnd ("/") + "/plugins/3body";
        o.palette.scrim = theme::bg.withAlpha (0.72f);
        o.palette.card = theme::panelSolid;
        o.palette.ink = theme::text;
        o.palette.muted = theme::dim;
        o.palette.line = theme::control;
        o.palette.accent = theme::accent;
        o.palette.accentInk = theme::bg;
        return o;
    }
}
#endif

ThreeBodyMidiEditor::ThreeBodyMidiEditor (ThreeBodyMidiProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      scene (p),
      panel (p, [this] { scene.syncFromViewState(); }),
      strip (p, scene),
      systemButton (p),
      timeStrip (p),
      transport (p),
      viewIcons (p, p.wrapperType == juce::AudioProcessor::wrapperType_Standalone),
      synthCorner (p),
      systemPicker (p)
#if THREEBODY_LICENSING
    , licenseOverlay (p.getLicense(), licenseUi (p.getLicense())),
      licenseBadge (p.getLicense(), licenseUi (p.getLicense()))
#endif
{
    setLookAndFeel (&lnf);
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf); // шрифт интерфейса — всему тексту (Font берёт гарнитуру у LookAndFeel по умолчанию)

    addAndMakeVisible (scene);
    panel.setDock (true);
    viewport.setViewedComponent (&panel, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);
    strip.onSelect = [this] { panel.selectionChanged(); resized(); };
    addAndMakeVisible (strip);
    addAndMakeVisible (systemButton);
    addAndMakeVisible (timeStrip);
    addAndMakeVisible (transport);
    addAndMakeVisible (viewIcons);
    viewIcons.onViewChanged = [this] { scene.syncFromViewState(); };
    viewIcons.onDev = [this] (ViewIcons::Icon i)
    {
        if (i == ViewIcons::Settings)
        {
            auto box = std::make_unique<GlobalSettings> (processorRef, [this] { panel.selectionChanged(); });
            box->setLookAndFeel (&lnf);
            juce::CallOutBox::launchAsynchronously (std::move (box), viewIcons.iconBounds (i) + viewIcons.getPosition(), this);
            return;
        }
        if (i == ViewIcons::SceneDev) panel.openSceneDev(); else panel.openStarLook();
    };
    addChildComponent (synthCorner);
    synthCorner.onShownChanged = [this] { resized(); };
    synthCorner.onSynthChanged = [this] { panel.selectionChanged(); };
    addChildComponent (systemPicker);
    systemButton.onClick = [this] { systemPicker.open(); };
    systemPicker.onOpenChanged = [this] (bool open) { viewport.setVisible (! open); synthCorner.setSuppressed (open); }; // в меню систем нижняя панель не нужна
    systemButton.onSystemChanged = [this] { resized(); };
    scene.liveExtra = [this]
    {
        auto* o = new juce::DynamicObject();
        auto& ap = processorRef.getAPVTS();
        if (auto* v = ap.getRawParameterValue (mid::sound)) o->setProperty ("on", v->load() > 0.5f);
        if (auto* v = ap.getRawParameterValue (mid::soundVolume)) o->setProperty ("volumeDb", v->load());
        o->setProperty ("peakSinceLastSnap", processorRef.takeSoundPeak());
        o->setProperty ("notes", processorRef.soundNoteCount());
#if THREEBODY_SOUND
        const auto& sys = processorRef.getBaseSystem();
        juce::Array<juce::var> pairs;
        for (int b = 0; b < sys.count; ++b)
        {
            if (sys[b].role != tb::Role::Extractor) continue;
            for (int f = 0; f <= SoundBank::kSpaceField; ++f)
            {
                if (f != SoundBank::kSpaceField && (f >= sys.count || sys[f].role != tb::Role::Carrier)) continue;
                auto& bank = processorRef.soundBank();
                const int t = bank.typeOf (b, f);
                auto* q = new juce::DynamicObject();
                q->setProperty ("body", juce::String (sys[b].name));
                q->setProperty ("field", f == SoundBank::kSpaceField ? juce::String ("Space") : juce::String (sys[f].name));
                q->setProperty ("type", t);
                q->setProperty ("preset", bank.presetName (t, bank.presetOf (b, f, t)));
                pairs.add (juce::var (q));
            }
        }
        o->setProperty ("pairs", pairs);
        o->setProperty ("setXml", processorRef.soundBank().saveState().toXmlString (juce::XmlElement::TextFormat().singleLine()));

#endif
        return juce::var (o);
    };
    scene.onLiveGoto = [this] (int s)
    {
        s = juce::jlimit (0, tb::kNumScenarios - 1, s);
        if (s != (int) processorRef.getConfig().scenario) processorRef.loadScenario ((tb::Scenario) s, false);
        panel.selectionChanged();
    };
    systemPicker.onChoose = [this] (int s)
    {
        if (s != (int) processorRef.getConfig().scenario) processorRef.loadScenario ((tb::Scenario) s, false);
        panel.selectionChanged();
    };

#if THREEBODY_LICENSING
    // каждый показывается сам, когда нужно; окно лицензии — поверх всего
    addChildComponent (licenseBadge);
    addChildComponent (licenseOverlay);
    processorRef.getLicense().notifyEditorOpened();
#endif

    setResizable (true, true);
    setResizeLimits (960, 540, 2560, 1600);
    setSize (1280, 720); // 16:9
    uiGesture.p = &processorRef;
    focusGuard.editor = this;
    focusGuard.keep = &systemPicker;
    juce::Desktop::getInstance().addFocusChangeListener (&focusGuard);
    addMouseListener (&uiGesture, true); // и все вложенные: карточки, угол синта, панели

    setGpu (processorRef.getViewState().getProperty ("gpu", false));

#if THREEBODY_DEV_HOOKS
    if (juce::SystemStats::getEnvironmentVariable ("THREEBODY_FAKE_AUDIO", {}) == "1")
    {
        processorRef.setRateAndBufferSizeDetails (48000.0, 512);
        processorRef.prepareToPlay (48000.0, 512);
        fakeAudio.p = &processorRef;
        fakeAudio.startTimerHz (200);
    }
    // THREEBODY_SCENARIO=n — сценарий при открытии; THREEBODY_SNAPSHOT=/path/shot.png — снимок окна
    if (const auto sc = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SCENARIO", {}); sc.isNotEmpty())
        processorRef.loadScenario ((tb::Scenario) juce::jlimit (0, tb::kNumScenarios - 1, sc.getIntValue()), false);
    // THREEBODY_SELECT=n — выделить тело n (карточка и угол синта); THREEBODY_SOUND=0/1 — встроенный звук
    if (const auto sel = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SELECT", {}); sel.isNotEmpty())
        processorRef.selectBody (sel.getIntValue());
    if (const auto snd = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SOUND", {}); snd.isNotEmpty())
        if (auto* sp = processorRef.getAPVTS().getParameter (mid::sound)) sp->setValueNotifyingHost (snd.getIntValue() != 0 ? 1.0f : 0.0f);
    const auto snapPath = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT", {});
    if (snapPath.isNotEmpty())
    {
        juce::Component::SafePointer<ThreeBodyMidiEditor> self (this);
        const int delayMs = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SNAPSHOT_MS", "4000").getIntValue();
        juce::Timer::callAfterDelay (delayMs, [self, snapPath]
        {
            if (self == nullptr) return;
            const auto img = self->createComponentSnapshot (self->getLocalBounds());
            juce::File f (snapPath);
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
            const auto pimg = self->panel.createComponentSnapshot (self->panel.getLocalBounds());
            juce::File pf (snapPath.upToLastOccurrenceOf (".", false, false) + "_panel.png");
            pf.deleteFile();
            juce::FileOutputStream pout (pf);
            juce::PNGImageFormat().writeImageToStream (pimg, pout);
            if (self->sceneDev != nullptr)
            {
                const auto dimg = self->sceneDev->createComponentSnapshot (self->sceneDev->getLocalBounds());
                juce::File df (snapPath.upToLastOccurrenceOf (".", false, false) + "_scenedev.png");
                df.deleteFile();
                juce::FileOutputStream dout (df);
                juce::PNGImageFormat().writeImageToStream (dimg, dout);
            }
        });
    }
    // THREEBODY_RESET_ARM=1 — нажать «сбросить всё» один раз (значок красный, ждёт второго клика) — для снимка окна
    if (juce::SystemStats::getEnvironmentVariable ("THREEBODY_RESET_ARM", {}) == "1")
    {
        juce::Component::SafePointer<ThreeBodyMidiEditor> self (this);
        juce::Timer::callAfterDelay (500, [self] { if (self != nullptr) self->viewIcons.press (ViewIcons::ResetAll); });
    }
    // THREEBODY_FOCUS_TEST=1 — дать фокус первой видимой кнопке и через 0,5 с сказать, остался ли он у неё (FocusGuard)
    if (juce::SystemStats::getEnvironmentVariable ("THREEBODY_FOCUS_TEST", {}) == "1")
    {
        juce::Component::SafePointer<ThreeBodyMidiEditor> self (this);
        juce::Timer::callAfterDelay (1500, [self] { if (self != nullptr && self->viewIcons.onDev) self->viewIcons.onDev (ViewIcons::Settings); });
        juce::Timer::callAfterDelay (2500, [self]
        {
            if (self == nullptr) return;
            std::function<juce::Button* (juce::Component&)> find = [&] (juce::Component& c) -> juce::Button*
            {
                for (auto* ch : c.getChildren())
                {
                    if (auto* b = dynamic_cast<juce::Button*> (ch); b != nullptr && b->isShowing() && b->getWantsKeyboardFocus()) return b;
                    if (auto* r = find (*ch)) return r;
                }
                return nullptr;
            };
            auto* b = find (*self);
            if (b == nullptr) { std::fprintf (stderr, "FOCUS_TEST no button\n"); return; }
            b->grabKeyboardFocus();
            std::fprintf (stderr, "FOCUS_TEST grabbed '%s': %d\n", b->getButtonText().toRawUTF8(), (int) b->hasKeyboardFocus (false));
            juce::Component::SafePointer<juce::Button> sb (b);
            juce::Timer::callAfterDelay (500, [sb]
            {
                auto* f = juce::Component::getCurrentlyFocusedComponent();
                std::fprintf (stderr, "FOCUS_TEST after: button focused %d, focused component %s\n",
                              (int) (sb != nullptr && sb->hasKeyboardFocus (false)), f == nullptr ? "none" : typeid (*f).name());
            });
        });
    }
    // THREEBODY_SCENE_DEV=n — открыть Scene (dev) и через полсекунды выбрать телу n первый корабль и размер 2 (как мышью)
    if (const auto dev = juce::SystemStats::getEnvironmentVariable ("THREEBODY_SCENE_DEV", {}); dev.isNotEmpty())
    {
        sceneDev = panel.openSceneDev();
        juce::Component::SafePointer<juce::Component> content (sceneDev);
        const int row = dev.getIntValue();
        juce::Timer::callAfterDelay (500, [content, row]
        {
            if (content == nullptr) return;
            std::vector<juce::ComboBox*> combos;
            std::vector<juce::Slider*> sliders;
            std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
            {
                if (auto* cb = dynamic_cast<juce::ComboBox*> (&c)) combos.push_back (cb);
                if (auto* sl = dynamic_cast<juce::Slider*> (&c)) sliders.push_back (sl);
                for (auto* ch : c.getChildren()) walk (*ch);
            };
            walk (*content);
            if (row + 1 < (int) combos.size())
            {
                auto* cb = combos[(size_t) row + 1]; // [0] — окружение
                for (int k = 0; k < cb->getNumItems(); ++k)
                    if (cb->getItemText (k).contains ("Shuttle")) { cb->setSelectedItemIndex (k, juce::sendNotificationSync); break; }
            }
            // сначала — ручки «All scenes» (26), потом у каждого тела size и spin
            if (26 + (size_t) row * 2 < sliders.size()) sliders[26 + (size_t) row * 2]->setValue (2.0, juce::sendNotificationSync);
            if (! combos.empty()) combos[0]->setSelectedItemIndex (3, juce::sendNotificationSync);
        });
    }
#endif
}

ThreeBodyMidiEditor::~ThreeBodyMidiEditor()
{
    juce::Desktop::getInstance().removeFocusChangeListener (&focusGuard);
    removeMouseListener (&uiGesture);
    uiGesture.end();
    glContext.detach();
    if (&juce::LookAndFeel::getDefaultLookAndFeel() == &lnf) juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void ThreeBodyMidiEditor::setGpu (bool on)
{
    if (on && ! glContext.isAttached())
        glContext.attachTo (*this);
    else if (! on && glContext.isAttached())
        glContext.detach();
}

void ThreeBodyMidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
}

void ThreeBodyMidiEditor::paintOverChildren (juce::Graphics& g)
{
    auto r = viewport.getBounds().toFloat();
    juce::ignoreUnused (g, r); // рамка вокруг панели убрана: интерфейс — заливками
}

void ThreeBodyMidiEditor::resized()
{
#if THREEBODY_LICENSING
    licenseBadge.setBounds ((getWidth() - licenseBadge.preferredWidth (18)) / 2, 54, licenseBadge.preferredWidth (18), 18);
    licenseOverlay.setBounds (getLocalBounds());
    licenseOverlay.toFront (false);
#endif
    scene.setBounds (getLocalBounds());
    if (panel.isDock())
    {
        auto panelArea = getLocalBounds().reduced (10).removeFromBottom (kDockHeight);
        // у извлекателя правый нижний угол занят блоком синта — панель короче, транспорт — по центру оставшейся сцены
        // блок синта — колонка у правого края: под значками вида, над нижней панелью; панель и транспорт не двигаются
        // колонка идёт до самого низа окна; нижняя панель при выбранном извлекателе короче на её ширину
        synthCorner.setFooterHeight (kDockHeight + 2);
        synthCorner.setTarget ({ getWidth() - SynthCorner::kW - 14, 58, SynthCorner::kW, juce::jmax (160, getHeight() - 58 - 10) });
        if (synthCorner.wanted()) panelArea.removeFromRight (SynthCorner::kW + 12);
        // Space — компактный блок слева (нота или аккорд), а не полоса на всю ширину; выключен — панели нет
        const bool spaceSel = processorRef.selectedBody() == ThreeBodyMidiProcessor::kSpace;
        if (spaceSel && processorRef.spaceMode() != tb::SpaceMode::Sequence) // Rings — полная панель, как у носителя
        {
            viewport.setBounds (panelArea);
            panel.relayout();
            panelArea.setWidth (processorRef.spaceMode() == tb::SpaceMode::Off ? 0 : juce::jmin (panelArea.getWidth(), panel.getIdealWidth()));
        }
        viewport.setBounds (panelArea);
        strip.setBounds (0, 0, BodyDrum::kWidth, panelArea.getY());
        systemButton.setBounds (14, 12, systemButton.idealWidth(), 44);
        timeStrip.setBounds ((getWidth() - 420) / 2, 18, 420, 30);
        transport.setBounds (getWidth() / 2 - 52, panelArea.getY() - Transport::kH - 10, Transport::kW, Transport::kH);
        viewIcons.setBounds (getWidth() - viewIcons.idealWidth() - 16, 18, viewIcons.idealWidth(), ViewIcons::kSize);
        systemPicker.setBounds (getLocalBounds()); // на всё окно: нижняя панель на время выбора скрыта
        panel.relayout();
        panel.setSize (juce::jmax (panel.getIdealWidth(), panelArea.getWidth()), panelArea.getHeight() - viewport.getScrollBarThickness());
        panel.relayout();
        scene.setPanelBounds (panelArea);
        return;
    }
    auto panelArea = getLocalBounds().reduced (14).removeFromLeft (kPanelWidth);
    viewport.setBounds (panelArea);
    strip.setBounds (panelArea.getRight() + 12, 14, getWidth() - panelArea.getRight() - 26, 34);
    panel.setSize (kPanelWidth - viewport.getScrollBarThickness(), juce::jmax (panel.getIdealHeight(), panelArea.getHeight()));
    scene.setPanelBounds (panelArea);
}
