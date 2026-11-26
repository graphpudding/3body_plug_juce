#include "MidiPanel.h"
#include "ui/Theme.h"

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

// ── карточка тела: масса, скорость, роль, лад; у извлекателя — канал и нота ──

class MidiPanel::BodyCard : public juce::Component
{
public:
    BodyCard (ThreeBodyMidiProcessor& p, int index, const tb::Body& pristine)
        : processor (p), idx (index)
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
            if (onStructureChanged) onStructureChanged();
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
            // нота космоса тела: крайнее левое положение — «Default» (общая с панели)
            styleSlider (space);
            space.setRange (kSpaceDefault, 84, 1);
            space.setValue (base.voidNote >= 0 ? base.voidNote : kSpaceDefault, juce::dontSendNotification);
            space.setDoubleClickReturnValue (true, kSpaceDefault);
            space.textFromValueFunction = [] (double v)
            { return v <= kSpaceDefault ? juce::String ("Default") : mid::noteName ((int) v); };
            space.updateText();
            space.onValueChange = [this]
            {
                const int v = (int) space.getValue();
                processor.setBodyVoidNote (idx, v <= kSpaceDefault ? -1 : v);
            };
            space.setTooltip ("Space note: where this body goes outside every field (Outside the field = Space note)");
            rows.push_back ({ "Sp", &space });

            muteButton.setClickingTogglesState (true);
            muteButton.setToggleState (cfg.mute, juce::dontSendNotification);
            muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb04050));
            muteButton.setTooltip ("Mute: the body keeps flying but sends no notes");
            muteButton.onClick = [this] { processor.setBodyMute (idx, muteButton.getToggleState()); };
            addAndMakeVisible (muteButton);
        }

        for (auto& r : rows)
            addAndMakeVisible (r.comp);
    }

    // строка извлекателя: канал и что играет сейчас
    int liveHeight() const { return extractor ? 26 : 0; }
    int getIdealHeight() const { return 26 + (kCtrlH + 4) * (int) rows.size() + liveHeight() + 4; }

    void setLive (const SceneSnapshot::BodyState& b, int root, bool mpe)
    {
        if (! extractor) return;
        juce::String ch = mpe ? (b.sounding ? "MPE ch " + juce::String (b.channel) : juce::String ("MPE"))
                              : "Ch " + juce::String (idx + 1);
        juce::String note;
        if (muteButton.getToggleState()) note = "muted";
        else if (! b.sounding) note = "-";
        else if (b.isVoid) note = "space " + mid::noteName (juce::roundToInt (b.pitch));
        else
        {
            const int n = juce::roundToInt (b.pitch);
            const int iv = n - root;
            note = mid::noteName (n) + "  " + (iv > 0 ? "+" : "") + juce::String (iv);
        }
        if (ch != channelText || note != noteText)
        {
            channelText = ch;
            noteText = note;
            repaint();
        }
    }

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
        g.drawText (name, 28, 4, getWidth() - (extractor ? 96 : 36), 18, juce::Justification::centredLeft);

        g.setColour (theme::dim);
        g.setFont (juce::FontOptions (12.0f));
        for (size_t i = 0; i < rows.size(); ++i)
            g.drawText (rows[i].label, 8, 26 + (int) i * (kCtrlH + 4), 24, kCtrlH, juce::Justification::centredLeft);

        if (extractor)
        {
            const int y = 26 + (kCtrlH + 4) * (int) rows.size();
            g.setColour (theme::dim);
            g.setFont (juce::FontOptions (12.0f));
            g.drawText (channelText, 8, y, 90, 22, juce::Justification::centredLeft);
            g.setColour (colour.interpolatedWith (juce::Colours::white, 0.5f));
            g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawText (noteText, 90, y, getWidth() - 98, 22, juce::Justification::centredRight);
        }
    }

    void resized() override
    {
        muteButton.setBounds (getWidth() - 60, 4, 52, 18);
        auto r = getLocalBounds().reduced (8, 0).withTrimmedTop (26).withTrimmedLeft (26);
        for (auto& row : rows)
        {
            row.comp->setBounds (r.removeFromTop (kCtrlH));
            r.removeFromTop (4);
        }
    }

    std::function<void()> onStructureChanged;
    int bodyIndex() const { return idx; }

private:
    struct Row { juce::String label; juce::Component* comp; };

    ThreeBodyMidiProcessor& processor;
    int idx;
    juce::String name, channelText, noteText { "-" };
    juce::Colour colour;
    bool carrier = false, extractor = false;
    static constexpr int kSpaceDefault = 20;
    juce::Slider mass, speed, space;
    juce::ComboBox role, scale;
    juce::TextButton muteButton { "Mute" };
    std::vector<Row> rows;
};

// ── панель ───────────────────────────────────────────────────────────────────

MidiPanel::MidiPanel (ThreeBodyMidiProcessor& p, std::function<void()> viewChanged)
    : processor (p), onViewChanged (std::move (viewChanged))
{
    setOpaque (true);
    auto view = processor.getViewState();

    // ── система ──
    header ("3-Body MIDI");
    for (int i = 0; i < tb::kNumScenarios; ++i)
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
    playAttachment = std::make_unique<ButtonAttachment> (processor.getAPVTS(), mid::run, playButton);
    resetButton.onClick = [this] { processor.resetSystem(); };
    addAndMakeVisible (playButton);
    addAndMakeVisible (resetButton);
    rows.push_back ({ Row::Pair, {}, &playButton, &resetButton, 28 });

    makeSlider (mid::timeSpeed, "Time speed");
    makeToggle (mid::syncBpm, "Sync to host BPM");
    makeToggle (mid::followPlay, "Play only with transport");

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

    // ── ноты ──
    header ("Notes");
    makeCombo (mid::scale, "Default scale");
    makeSlider (mid::root, "Root");
    makeSlider (mid::bandWidth, "Band width");
    makeSlider (mid::fieldRadius, "Field radius");
    makeSlider (mid::snap, "Snap (free / scale notes)");

    // ── MIDI ──
    header ("MIDI out");
    makeCombo (mid::outMode, "Output");
    makeSlider (mid::bendRange, "Bend range (set the same in the synth)");
    makeToggle (mid::restrike, "Restrike past bend range");
    makeCombo (mid::outside, "Outside the field");
    makeSlider (mid::voidNote, "Space note (default)");
    makeSlider (mid::velocity, "Velocity");
    makeSlider (mid::ccProximity, "Proximity to carrier");
    makeSlider (mid::ccSpeed, "Body speed");

    header ("Bodies");

    processor.addChangeListener (this);
    refreshSystemControls();
    rebuildBodies();
    startTimerHz (15);
}

MidiPanel::~MidiPanel()
{
    stopTimer();
    processor.removeChangeListener (this);
}

void MidiPanel::header (const juce::String& text)
{
    rows.push_back ({ Row::Header, text, nullptr, nullptr, 30 });
}

juce::Slider& MidiPanel::makeSlider (const char* paramId, const juce::String& label)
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

juce::ToggleButton& MidiPanel::makeToggle (const char* paramId, const juce::String& label)
{
    auto t = std::make_unique<juce::ToggleButton> (label);
    buttonAttachments.push_back (std::make_unique<ButtonAttachment> (processor.getAPVTS(), paramId, *t));
    addAndMakeVisible (*t);
    rows.push_back ({ Row::Single, {}, t.get() });
    auto& ref = *t;
    owned.push_back (std::move (t));
    return ref;
}

juce::ComboBox& MidiPanel::makeCombo (const char* paramId, const juce::String& label)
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

void MidiPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refreshSystemControls();
    rebuildBodies();
}

void MidiPanel::timerCallback()
{
    processor.copySnapshot (snap);
    const bool mpe = processor.outputMode() == tb::MidiOutMode::Mpe;
    for (auto& c : cards)
        if (c->bodyIndex() < snap.count)
            c->setLive (snap.bodies[c->bodyIndex()], snap.root, mpe);
}

void MidiPanel::refreshSystemControls()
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

void MidiPanel::rebuildBodies()
{
    cards.clear();
    const auto& cfg = processor.getConfig();
    const auto pristine = tb::buildScenario (cfg.scenario, cfg.randomize, cfg.seed);
    const auto& base = processor.getBaseSystem();

    // носители и mute, затем извлекатели — по номеру тела (= номеру канала)
    std::vector<int> order;
    for (int i = 0; i < base.count; ++i)
        if (base[i].role != tb::Role::Extractor) order.push_back (i);
    for (int i = 0; i < base.count; ++i)
        if (base[i].role == tb::Role::Extractor) order.push_back (i);

    for (int i : order)
    {
        auto card = std::make_unique<BodyCard> (processor, i, pristine[i]);
        card->onStructureChanged = [this]
        {
            juce::Component::SafePointer<MidiPanel> self (this);
            juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
        };
        addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }
    layoutRows();
}

void MidiPanel::layoutRows()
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

void MidiPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::panelSolid);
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

void MidiPanel::resized()
{
    layoutRows();
}
