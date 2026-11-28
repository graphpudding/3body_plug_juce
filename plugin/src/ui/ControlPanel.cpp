#include "ControlPanel.h"
#include "Theme.h"

namespace {
constexpr int kPad = 14;
constexpr int kLabelH = 15;
constexpr int kCtrlH = 22;

void styleSlider (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, kCtrlH);
}
} // namespace

// ── карточка тела: масса, скорость, роль, лад; у извлекателя — модуль ────────

class ControlPanel::BodyCard : public juce::Component
{
public:
    struct ChainInfo
    {
        int position = -1, size = 0;                       // место в цепочке (−1 — не извлекатель)
        std::vector<std::pair<int, juce::String>> sources; // извлекатели выше по цепочке
    };

    BodyCard (ThreeBodyPadProcessor& p, int index, const tb::Body& pristine, ChainInfo chainInfo)
        : processor (p), idx (index), chain (std::move (chainInfo))
    {
        const auto& cfg = p.getConfig().edits[(size_t) index];
        const auto& base = p.getBaseSystem()[index];
        name = base.name;
        colour = juce::Colour::fromFloatRGBA (base.color[0], base.color[1], base.color[2], 1.0f);
        carrier = base.role == tb::Role::Carrier;
        extractor = base.role == tb::Role::Extractor;

        const double mass0 = pristine.mass;
        const double speed0 = pristine.velocity.length();
        const double massMax = juce::jmax (mass0 * 4.0, 1.0);
        const double speedMax = juce::jmax (speed0 * 3.0, 5.0);

        styleSlider (mass);
        mass.setRange (mass0 * 0.05, massMax, massMax / 400.0);
        mass.setValue (base.mass, juce::dontSendNotification);
        mass.setNumDecimalPlacesToDisplay (1);
        mass.onValueChange = [this] { processor.setBodyMass (idx, mass.getValue()); };

        styleSlider (speed);
        speed.setRange (0.0, speedMax, speedMax / 400.0);
        speed.setValue (cfg.hasSpeed ? cfg.speed : speed0, juce::dontSendNotification);
        speed.setNumDecimalPlacesToDisplay (2);
        speed.onValueChange = [this] { processor.setBodySpeed (idx, speed.getValue()); };

        role.addItemList ({ "carrier", "extractor", "mute" }, 1);
        role.setSelectedId ((int) base.role + 1, juce::dontSendNotification);
        role.onChange = [this]
        {
            processor.setBodyRole (idx, (tb::Role) (role.getSelectedId() - 1));
            if (onStructureChanged) onStructureChanged(); // набор строк и цепочка поменялись
        };
        rows.push_back ({ "M", &mass });
        rows.push_back ({ "V", &speed });
        rows.push_back ({ "R", &role });

        if (carrier)
        {
            scale.addItem ("Default", 1);
            for (int i = 0; i < tb::kNumScales; ++i)
                scale.addItem (tb::scaleName (i), i + 2);
            scale.setSelectedId (base.scale >= 0 ? base.scale + 2 : 1, juce::dontSendNotification);
            scale.onChange = [this]
            {
                const int id = scale.getSelectedId();
                processor.setBodyScale (idx, id <= 1 ? tb::kDefaultScale : id - 2);
            };
            rows.push_back ({ juce::String (juce::CharPointer_UTF8 ("\xe2\x99\xaa")), &scale });
        }

        if (extractor)
        {
            const auto& m = p.getConfig().modules[(size_t) index];

            for (int t = 0; t < tb::kNumModuleTypes; ++t)
            {
                const auto type = (tb::ModuleType) t;
                module.addItem (juce::String (tb::moduleTypeName (type)) + (tb::moduleTypeImplemented (type) ? "" : " (soon)"), t + 1);
                module.setItemEnabled (t + 1, tb::moduleTypeImplemented (type));
            }
            module.setSelectedId ((int) m.type + 1, juce::dontSendNotification);
            module.onChange = [this] { edit ([this] (tb::ModuleSettings& s) { s.type = (tb::ModuleType) (module.getSelectedId() - 1); }); };

            source.addItem ("Input", 1);
            bool found = false;
            for (const auto& [body, label] : chain.sources)
            {
                source.addItem (label, body + 2);
                found = found || body == m.source;
            }
            source.setSelectedId (found ? m.source + 2 : 1, juce::dontSendNotification);
            source.onChange = [this]
            {
                const int id = source.getSelectedId();
                edit ([id] (tb::ModuleSettings& s) { s.source = id <= 1 ? tb::kSourceInput : id - 2; });
            };

            // громкость тела в дБ: низ ползунка — полная тишина, двойной клик — 0 дБ
            styleSlider (volume);
            volume.setRange (tb::kVolumeMinDb, tb::kVolumeMaxDb, 0.1);
            volume.setSkewFactorFromMidPoint (-6.0);
            volume.setDoubleClickReturnValue (true, 0.0);
            volume.setValue (m.volumeDb, juce::dontSendNotification);
            volume.textFromValueFunction = [] (double v)
            {
                if (v <= tb::kVolumeMinDb) return juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92\xe2\x88\x9e dB")); // −∞ dB
                return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
            };
            volume.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("-+.0123456789").getDoubleValue(); };
            volume.updateText();
            volume.onValueChange = [this] { edit ([v = (float) volume.getValue()] (tb::ModuleSettings& s) { s.volumeDb = v; }); };

            auto setupToggle = [] (juce::TextButton& b, juce::Colour on, bool state)
            {
                b.setClickingTogglesState (true);
                b.setToggleState (state, juce::dontSendNotification);
                b.setColour (juce::TextButton::buttonOnColourId, on);
            };
            setupToggle (soloButton, juce::Colour (0xffc8a030), m.solo);
            setupToggle (muteButton, juce::Colour (0xffb04050), m.mute);
            soloButton.onClick = [this] { edit ([on = soloButton.getToggleState()] (tb::ModuleSettings& s) { s.solo = on; }); };
            muteButton.onClick = [this] { edit ([on = muteButton.getToggleState()] (tb::ModuleSettings& s) { s.mute = on; }); };
            soloButton.setTooltip ("Solo: hear only soloed modules (wet only)");
            muteButton.setTooltip ("Mute: silent on the output (still feeds the chain)");

            toOutput.setButtonText ("To output");
            toOutput.setToggleState (m.toOutput, juce::dontSendNotification);
            toOutput.onClick = [this] { edit ([on = toOutput.getToggleState()] (tb::ModuleSettings& s) { s.toOutput = on; }); };
            editButton.onClick = [this] { if (onEdit) onEdit (idx); };

            up.onClick = [this] { processor.moveInChain (idx, -1); };
            down.onClick = [this] { processor.moveInChain (idx, +1); };
            up.setEnabled (chain.position > 0);
            down.setEnabled (chain.position >= 0 && chain.position < chain.size - 1);
            addAndMakeVisible (up);
            addAndMakeVisible (down);

            rows.push_back ({ "Fx", &module });
            rows.push_back ({ "In", &source });
            rows.push_back ({ "Vol", &volume });
            rows.push_back ({ {}, nullptr });       // Solo / Mute / Edit…
            rows.push_back ({ {}, &toOutput });
            for (auto* b : { &soloButton, &muteButton, &editButton })
                addAndMakeVisible (b);
        }

        for (auto& r : rows)
            if (r.comp != nullptr) addAndMakeVisible (r.comp);
    }

    int getIdealHeight() const { return 26 + (kCtrlH + 4) * (int) rows.size() + 4; }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (theme::control.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (extractor ? colour.withAlpha (0.45f) : theme::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

        g.setColour (colour.withAlpha (0.4f));
        g.fillEllipse (8.0f, 6.0f, 14.0f, 14.0f);
        g.setColour (colour);
        g.fillEllipse (11.0f, 9.0f, 8.0f, 8.0f);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        juce::String title = name;
        if (chain.position >= 0) title = juce::String (chain.position + 1) + ". " + title;
        g.drawText (title, 28, 4, getWidth() - 90, 18, juce::Justification::centredLeft);

        g.setColour (theme::dim);
        g.setFont (juce::FontOptions (12.0f));
        for (size_t i = 0; i < rows.size(); ++i)
            g.drawText (rows[i].label, 8, 26 + (int) i * (kCtrlH + 4), 24, kCtrlH,
                        juce::Justification::centredLeft);
    }

    void resized() override
    {
        up.setBounds (getWidth() - 56, 4, 24, 18);
        down.setBounds (getWidth() - 30, 4, 24, 18);

        auto r = getLocalBounds().reduced (8, 0).withTrimmedTop (26).withTrimmedLeft (26);
        for (auto& row : rows)
        {
            auto line = r.removeFromTop (kCtrlH);
            r.removeFromTop (4);
            if (row.comp == &toOutput)
                toOutput.setBounds (line.withTrimmedLeft (-4));
            else if (row.comp != nullptr)
                row.comp->setBounds (line);
            else
            {
                const int w = (line.getWidth() - 8) / 3;
                soloButton.setBounds (line.removeFromLeft (w));
                line.removeFromLeft (4);
                muteButton.setBounds (line.removeFromLeft (w));
                line.removeFromLeft (4);
                editButton.setBounds (line);
            }
        }
    }

    std::function<void()> onStructureChanged;
    std::function<void (int)> onEdit;

private:
    template <typename Fn>
    void edit (Fn&& fn)
    {
        auto m = processor.getConfig().modules[(size_t) idx];
        fn (m);
        processor.setBodyModule (idx, m);
    }

    struct Row { juce::String label; juce::Component* comp; };

    ThreeBodyPadProcessor& processor;
    int idx;
    ChainInfo chain;
    juce::String name;
    juce::Colour colour;
    bool carrier = false, extractor = false;
    juce::Slider mass, speed, volume;
    juce::TextButton soloButton { "Solo" }, muteButton { "Mute" };
    juce::ComboBox role, scale, module, source;
    juce::ToggleButton toOutput;
    juce::TextButton editButton { "Edit..." };
    juce::TextButton up { juce::CharPointer_UTF8 ("\xe2\x96\xb2") }, down { juce::CharPointer_UTF8 ("\xe2\x96\xbc") };
    std::vector<Row> rows;
};

// ── панель ───────────────────────────────────────────────────────────────────

ControlPanel::ControlPanel (ThreeBodyPadProcessor& p, std::function<void()> viewChanged)
    : processor (p), onViewChanged (std::move (viewChanged))
{
    setOpaque (true);
    auto view = processor.getViewState();

    // ── система ──
    header ("3-Body Pad");
    for (int i = 0; i < tb::kNumPadScenarios; ++i)
        scenarioBox.addItem (tb::scenarioLabel ((tb::Scenario) i), i + 1);
    scenarioBox.onChange = [this]
    {
        const int id = scenarioBox.getSelectedId();
        if (id > 0 && id - 1 != (int) processor.getConfig().scenario)
            processor.loadScenario ((tb::Scenario) (id - 1), randomizeToggle.getToggleState());
    };
    addAndMakeVisible (scenarioBox);
    rows.push_back ({ Row::Labelled, "Scenario", &scenarioBox });

    playButton.setClickingTogglesState (true);
    playButton.onStateChange = [this] { playButton.setButtonText (playButton.getToggleState() ? "Pause" : "Play"); };
    playAttachment = std::make_unique<ButtonAttachment> (processor.getAPVTS(), pid::run, playButton);
    resetButton.onClick = [this] { processor.resetSystem(); };
    addAndMakeVisible (playButton);
    addAndMakeVisible (resetButton);
    rows.push_back ({ Row::Pair, {}, &playButton, &resetButton, 28 });

    makeSlider (pid::timeSpeed, "Time speed");
    makeToggle (pid::syncBpm, "Sync to host BPM");

    randomizeToggle.onClick = [this]
    { processor.loadScenario (processor.getConfig().scenario, randomizeToggle.getToggleState()); };
    addAndMakeVisible (randomizeToggle);
    rows.push_back ({ Row::Single, {}, &randomizeToggle });

    // ── вид ──
    header ("View");
    auto bindToggle = [this, view] (juce::ToggleButton& t, const char* key, bool def)
    {
        t.setToggleState (view.getProperty (key, def), juce::dontSendNotification);
        t.onClick = [this, &t, key]
        {
            processor.getViewState().setProperty (key, t.getToggleState(), nullptr);
            if (onViewChanged) onViewChanged();
        };
        addAndMakeVisible (t);
        rows.push_back ({ Row::Single, {}, &t });
    };
    bindToggle (trailsToggle, "trails", true);
    styleSlider (trailLength);
    trailLength.setRange (0, 600, 10);
    trailLength.setValue ((int) view.getProperty ("trailLength", 260), juce::dontSendNotification);
    trailLength.onValueChange = [this]
    {
        processor.getViewState().setProperty ("trailLength", (int) trailLength.getValue(), nullptr);
        if (onViewChanged) onViewChanged();
    };
    addAndMakeVisible (trailLength);
    rows.push_back ({ Row::Labelled, "Trail length", &trailLength });
    bindToggle (gridToggle, "grid", true);
    bindToggle (topViewToggle, "topView", false);

    gpuToggle.setToggleState (view.getProperty ("gpu", false), juce::dontSendNotification);
    gpuToggle.onClick = [this]
    {
        processor.getViewState().setProperty ("gpu", gpuToggle.getToggleState(), nullptr);
        if (onGpuToggled) onGpuToggled (gpuToggle.getToggleState());
    };
    addAndMakeVisible (gpuToggle);
    rows.push_back ({ Row::Single, {}, &gpuToggle });

    // ── музыка ──
    header ("Music");
    makeCombo (pid::noteMode, "Note mode");
    makeSlider (pid::glideRange, "Glide range");
    makeCombo (pid::scale, "Default scale");
    makeSlider (pid::root, "Root");
    makeSlider (pid::bandWidth, "Band width");
    makeSlider (pid::fieldRadius, "Field radius");
    makeSlider (pid::voidNote, "Void note");

    // ── звук ──
    header ("Sound");
    makeSlider (pid::mix, "Mix");
    makeSlider (pid::inputGain, "Input gain");
    makeSlider (pid::output, "Output");

    header ("Bodies");

    processor.addChangeListener (this);
    refreshSystemControls();
    rebuildBodies();
}

ControlPanel::~ControlPanel()
{
    processor.removeChangeListener (this);
}

void ControlPanel::header (const juce::String& text)
{
    rows.push_back ({ Row::Header, text, nullptr, nullptr, 30 });
}

juce::Slider& ControlPanel::makeSlider (const char* paramId, const juce::String& label)
{
    auto s = std::make_unique<juce::Slider>();
    styleSlider (*s);
    sliderAttachments.push_back (std::make_unique<SliderAttachment> (processor.getAPVTS(), paramId, *s));
    addAndMakeVisible (*s);
    rows.push_back ({ Row::Labelled, label, s.get() });
    auto& ref = *s;
    owned.push_back (std::move (s));
    return ref;
}

juce::ToggleButton& ControlPanel::makeToggle (const char* paramId, const juce::String& label)
{
    auto t = std::make_unique<juce::ToggleButton> (label);
    buttonAttachments.push_back (std::make_unique<ButtonAttachment> (processor.getAPVTS(), paramId, *t));
    addAndMakeVisible (*t);
    rows.push_back ({ Row::Single, {}, t.get() });
    auto& ref = *t;
    owned.push_back (std::move (t));
    return ref;
}

juce::ComboBox& ControlPanel::makeCombo (const char* paramId, const juce::String& label)
{
    auto c = std::make_unique<juce::ComboBox>();
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (processor.getAPVTS().getParameter (paramId)))
        c->addItemList (p->choices, 1);
    comboAttachments.push_back (std::make_unique<ComboAttachment> (processor.getAPVTS(), paramId, *c));
    addAndMakeVisible (*c);
    rows.push_back ({ Row::Labelled, label, c.get() });
    auto& ref = *c;
    owned.push_back (std::move (c));
    return ref;
}

void ControlPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // сценарий сменился или восстановлен state — обновить контролы и карточки
    refreshSystemControls();
    rebuildBodies();
}

void ControlPanel::refreshSystemControls()
{
    const auto& cfg = processor.getConfig();
    scenarioBox.setSelectedId ((int) cfg.scenario + 1, juce::dontSendNotification);
    randomizeToggle.setToggleState (cfg.randomize, juce::dontSendNotification);

    auto view = processor.getViewState();
    trailsToggle.setToggleState (view.getProperty ("trails", true), juce::dontSendNotification);
    gridToggle.setToggleState (view.getProperty ("grid", true), juce::dontSendNotification);
    topViewToggle.setToggleState (view.getProperty ("topView", false), juce::dontSendNotification);
    gpuToggle.setToggleState (view.getProperty ("gpu", false), juce::dontSendNotification);
    trailLength.setValue ((int) view.getProperty ("trailLength", 260), juce::dontSendNotification);
    if (onViewChanged) onViewChanged();
}

void ControlPanel::rebuildBodies()
{
    cards.clear();
    const auto& cfg = processor.getConfig();
    // «чистый» сценарий — базовые масса/скорость для диапазонов слайдеров
    const auto pristine = tb::buildScenario (cfg.scenario, cfg.randomize, cfg.seed);
    const auto& base = processor.getBaseSystem();

    // сначала носители и mute по порядку тел, затем извлекатели в порядке цепочки
    const auto chainList = cfg.chainOrder (base);
    std::vector<int> displayOrder;
    for (int i = 0; i < base.count; ++i)
        if (base[i].role != tb::Role::Extractor) displayOrder.push_back (i);
    displayOrder.insert (displayOrder.end(), chainList.begin(), chainList.end());

    for (int i : displayOrder)
    {
        BodyCard::ChainInfo info;
        const auto it = std::find (chainList.begin(), chainList.end(), i);
        if (it != chainList.end())
        {
            info.position = (int) (it - chainList.begin());
            info.size = (int) chainList.size();
            for (auto j = chainList.begin(); j != it; ++j)
                info.sources.push_back ({ *j, juce::String (base[*j].name) });
        }

        auto card = std::make_unique<BodyCard> (processor, i, pristine[i], std::move (info));
        card->onStructureChanged = [this]
        {
            // карточку нельзя удалять из её же колбэка — пересобираем асинхронно
            juce::Component::SafePointer<ControlPanel> self (this);
            juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
        };
        card->onEdit = [this] (int body) { if (onEditModule) onEditModule (body); };
        addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }
    layoutRows();
}

void ControlPanel::layoutRows()
{
    const int w = getWidth() > 0 ? getWidth() : 260;
    int y = kPad - 6;
    for (auto& r : rows)
    {
        const int inner = w - 2 * kPad;
        switch (r.kind)
        {
            case Row::Header:
                y += r.height;
                break;
            case Row::Labelled:
                r.a->setBounds (kPad, y + kLabelH, inner, kCtrlH);
                y += kLabelH + kCtrlH + 6;
                break;
            case Row::Single:
                r.a->setBounds (kPad - 4, y, inner + 4, kCtrlH);
                y += kCtrlH + 4;
                break;
            case Row::Pair:
            {
                const int half = (inner - 8) / 2;
                r.a->setBounds (kPad, y, half, r.height);
                r.b->setBounds (kPad + half + 8, y, inner - half - 8, r.height);
                y += r.height + 8;
                break;
            }
        }
    }
    bodiesTop = y;
    for (auto& c : cards)
    {
        const int h = c->getIdealHeight();
        c->setBounds (kPad, y, w - 2 * kPad, h);
        y += h + 8;
    }
    idealHeight = y + kPad;
    if (getHeight() != idealHeight)
        setSize (w, idealHeight);
    repaint();
}

void ControlPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::panelSolid);
    // заголовки секций и подписи над контролами
    int y = kPad - 6;
    for (const auto& r : rows)
    {
        switch (r.kind)
        {
            case Row::Header:
            {
                const bool title = &r == &rows.front();
                g.setColour (title ? theme::text : theme::accent);
                g.setFont (juce::FontOptions (title ? 18.0f : 12.0f, juce::Font::bold));
                g.drawText (title ? r.text : r.text.toUpperCase(), kPad, y + (title ? 0 : 10), getWidth() - 2 * kPad, 20,
                            juce::Justification::centredLeft);
                if (! title)
                {
                    g.setColour (theme::line);
                    g.drawHorizontalLine (y + 8, (float) kPad, (float) (getWidth() - kPad));
                }
                y += r.height;
                break;
            }
            case Row::Labelled:
                g.setColour (theme::dim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (r.text, kPad, y, getWidth() - 2 * kPad, kLabelH, juce::Justification::centredLeft);
                y += kLabelH + kCtrlH + 6;
                break;
            case Row::Single: y += kCtrlH + 4; break;
            case Row::Pair:   y += r.height + 8; break;
        }
    }
}

void ControlPanel::resized()
{
    layoutRows();
}
