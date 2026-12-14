#include "MidiPanel.h"
#include "ui/Theme.h"
#include "FieldWidgets.h"
#include <algorithm>
#if THREEBODY_SOUND
 #include "SoundBank.h"
#endif
#if THREEBODY_FILAMENT
 #include "ui3d/DevStarWindow.h"
 #include "ui3d/DevSceneWindow.h"
#endif

namespace {
constexpr int kPad = 14;
constexpr int kLabelH = 15;
constexpr int kCtrlH = 22;
constexpr int kLabelW = 58; // подписи строк карточки — словами (Shape, Size, Rings…)

void styleSlider (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, kCtrlH);
}
} // namespace

// ── карточка тела: масса, скорость, роль, лад; у извлекателя — канал и нота ──

class MidiPanel::BodyCard : public juce::Component
{
public:
    struct Row { juce::String label; juce::Component* comp; int h = kCtrlH; bool wide = false; juce::String group;
                 bool breakBefore = false; int span = 1; int labelW = -1; };
    BodyCard (ThreeBodyMidiProcessor& p, int index, const tb::Body& pristine, bool advanced)
        : processor (p), idx (index)
    {
        isCentre = index == ThreeBodyMidiProcessor::kSpace;
        const auto& cfg = isCentre ? p.getConfig().space : p.getConfig().edits[(size_t) index];
        const auto& base = isCentre ? p.getBaseSystem().space : p.getBaseSystem()[index];
        name = isCentre ? "Space" : base.name;
        colour = isCentre ? juce::Colour (0xffd8d8e6) : juce::Colour::fromFloatRGBA (base.color[0], base.color[1], base.color[2], 1.0f);
        carrier = ! isCentre && base.role == tb::Role::Carrier;
        extractor = ! isCentre && base.role == tb::Role::Extractor;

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
        // форма орбиты — первой строкой: дальше физику считает движок
        nominal = isCentre ? tb::OrbitShape {} : p.nominalOrbit (index);
        isRoot = base.orbitRoot;
        pinned = base.pinned;
        if (nominal.valid || isRoot)
        {
            orbits = true;
            styleSlider (shape);
            styleSlider (size);
            if (isRoot)
            {
                // у центрального тела своей орбиты нет: ручки сдвигают орбиты вокруг него
                shape.setRange (-0.5, 0.5, 0.01);
                shape.setValue (cfg.hasOrbit ? cfg.orbitShape : 0.0, juce::dontSendNotification);
                shape.setDoubleClickReturnValue (true, 0.0);
                shape.textFromValueFunction = [] (double v) { return (v > 0.004 ? "+" : "") + juce::String (v, 2); };
                shape.setTooltip ("Shape of every orbit around this body: left = rounder, right = longer. Double-click: 0");
                size.setTooltip ("Size of every orbit around this body. Double-click: 100 %");
            }
            else
            {
                const double shape0 = p.orbitShape0 (index); // опора сцены (dev-панель) или как в сценарии
                shape.setRange (0.0, tb::kOrbitShapeMax, 0.01);
                shape.setValue (cfg.hasOrbit ? cfg.orbitShape : shape0, juce::dontSendNotification);
                shape.setDoubleClickReturnValue (true, shape0);
                shape.setNumDecimalPlacesToDisplay (2);
                shape.setTooltip ("Orbit shape: 0 = circle (1-2 rings, one note), right = long ellipse (the whole octave). "
                                  "The dashed line on the scene shows the new orbit. Double-click: back to the scene's reference");
                size.setTooltip ("Orbit size: smaller = closer to its centre, lower rings. Limited by the field edge (F) "
                                 "and by stability. 100 %: the scene's reference orbit. Double-click: 100 %");
            }
            shape.updateText();
            size.setRange (tb::kOrbitSizeMin, tb::kOrbitSizeMax, 0.01);
            size.setSkewFactorFromMidPoint (1.0);
            size.setValue (cfg.hasOrbit ? cfg.orbitSize : 1.0, juce::dontSendNotification);
            size.setDoubleClickReturnValue (true, 1.0);
            size.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
            size.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
            size.updateText();
            shape.onValueChange = size.onValueChange = [this] { processor.setBodyOrbit (idx, shape.getValue(), size.getValue()); };
            rows.push_back ({ MidiPanel::kHud ? "Orbit" : "Shape", &shape });
            rows.push_back ({ MidiPanel::kHud ? "Distance" : "Size", &size });
        }

        // масса и скорость ломают орбиты — только в режиме «Mass & speed (risky)»
        // …и у тела без своей орбиты (маятник между двумя планетами): других ручек физики у него нет
        if ((advanced || ! (nominal.valid || isRoot)) && ! isCentre)
        {
            mass.setTooltip ("Mass. Risky: can throw bodies out of the system");
            speed.setTooltip ("Speed. Risky: can throw bodies out of the system");
            rows.push_back ({ "Mass", &mass });
            rows.push_back ({ "Speed", &speed });
        }
        if (! isCentre && ! MidiPanel::kHud) rows.push_back ({ "Role", &role }); // в HUD роль — в барабане тел

        if (isCentre)
        {
            // Space: с центром в центре сцены — Off / Fill (нота или аккорд) / Sequence (кольца)
            spaceModeBox.addItem ("Off", 1);
            spaceModeBox.addItem ("Fill: note or chord", 2);
            spaceModeBox.addItem ("Sequence: rings", 3);
            spaceModeBox.setSelectedId ((int) p.spaceMode() + 1, juce::dontSendNotification);
            spaceModeBox.setTooltip ("Space around the scene centre. Off: silence outside the fields. Fill: the whole space "
                                     "plays one note or chord. Sequence: rings from the scene centre");
            spaceModeBox.onChange = [this]
            {
                processor.setSpaceMode ((tb::SpaceMode) juce::jlimit (0, 2, spaceModeBox.getSelectedId() - 1));
                if (onStructureChanged) onStructureChanged();
            };
            if (! MidiPanel::kHud) rows.push_back ({ "Mode", &spaceModeBox }); // в HUD режим Space — в барабане тел

            overButton.setToggleState (p.spaceOver(), juce::dontSendNotification);
            overButton.setTooltip ("Off: Space plays only outside the carrier fields. On: also over them, as one more note. "
                                   "Over a field without Split by field, Space shares the channel with the field note "
                                   "and bends with it");
            overButton.onClick = [this] { processor.setSpaceOver (overButton.getToggleState()); };
            if (p.spaceMode() != tb::SpaceMode::Off)
                rows.push_back ({ "", &overButton, kCtrlH, true });
        }

        if (carrier || (isCentre && p.spaceMode() == tb::SpaceMode::Sequence))
            addNotesRows (base, cfg);
        else if (isCentre && p.spaceMode() == tb::SpaceMode::Fill)
            addChordRows (base, cfg);

        if (extractor)
        {
            // Split: свой MIDI-канал на каждое поле и на Space (режим Channels)
            // состояние — по раскладке: роли сменились и Split не влез — он снят
            const bool splitOn = p.channelMap().split[index];
            const bool mpeOut = p.outputMode() == tb::MidiOutMode::Mpe;
            splitButton.setToggleState (splitOn, juce::dontSendNotification);
            const bool canSplit = splitOn || p.canSplit (index);
            splitButton.setEnabled (canSplit && ! mpeOut);
            splitButton.setTooltip (mpeOut ? juce::String ("Works with Output: Channels. In MPE the channels change on the fly")
                                  : canSplit ? juce::String ("Off: all notes of this body on one MIDI channel. On: a channel for every "
                                                             "carrier field and one for Space, to play them with different synths")
                                             : "Not enough MIDI channels: need " + juce::String (p.channelsIfSplit (index)) + " of 16");
            splitButton.onClick = [this]
            {
                processor.setBodySplit (idx, splitButton.getToggleState());
                if (onStructureChanged) onStructureChanged();
            };
            if (! MidiPanel::kHud) rows.push_back ({ "", &splitButton, kCtrlH, true });

            muteButton.setClickingTogglesState (true);
            muteButton.setToggleState (cfg.mute, juce::dontSendNotification);
            muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffb04050));
            muteButton.setTooltip ("Mute: the body keeps flying but sends no notes");
            muteButton.onClick = [this] { processor.setBodyMute (idx, muteButton.getToggleState()); };
            addAndMakeVisible (muteButton);
#if THREEBODY_SOUND
            if (! MidiPanel::kHud) addSynthRows(); // в HUD всё про синт (и громкость) — в колонке справа: внизу только физика тела
#endif
        }

        if (MidiPanel::kHud)
        {
            // Разделы рядом: гармония (лад, тоника, октавы, сдвиг, клавиши, порядок), физика (форма орбиты, расстояние,
            // предел колец, их шаг; у извлекателя — ещё то, как полёт управляет звуком), синт (выбор и ручки).
            auto ord = [this] (const Row& r)
            {
                static const char* const harmony[] { "Scale", "Root", "Octaves", "Shift", "Keys", "Order" };
                for (int k = 0; k < 6; ++k) if (r.label == harmony[k]) return k;
                if (r.label == "Orbit") return 10;
                if (r.label == "Distance") return 11;
                if (r.comp == &mass) return 12;
                if (r.comp == &speed) return 13;
                if (r.label == "Rings") return 14;
                if (r.label == "Spacing") return 15;
#if THREEBODY_SOUND
                for (size_t k = 0; k < soundKnobs.size(); ++k) if (r.comp == &soundKnobs[k]) return 16 + (int) k;
#endif
                return 30;
            };
            std::stable_sort (rows.begin(), rows.end(), [&] (const Row& a, const Row& b) { return ord (a) < ord (b); });
            // синт извлекателя — отдельный блок в правом нижнем углу окна (SynthCorner.h)
            int last = -1;
            for (auto& r : rows)
            {
                const int o = ord (r);
                const int gr = o < 10 ? 0 : o < 30 ? 1 : 2;
                if (gr != last) r.group = gr == 0 ? "HARMONY" : gr == 1 ? "PHYSICS" : extractor ? "SYNTH" : "SPACE";
                else if (r.label == "Keys") { r.breakBefore = true; }
                if (r.label == "Keys") r.h = 64;
                if (r.label == "Spacing") { r.breakBefore = true; r.labelW = 116; r.h = 100; }
                else if (gr == 1) r.labelW = 118; // значок + название словами
                last = gr;
            }
            muteButton.setVisible (false); // Mute — роль в барабане тел
        }
        for (auto& r : rows)
            addAndMakeVisible (r.comp);
        buildRoutes (p.outputMode() == tb::MidiOutMode::Mpe);
        if (MidiPanel::kHud) routes.clear(); // разводка MIDI — не в панели
    }

    // строка извлекателя: канал и что играет сейчас
    int liveHeight() const { return extractor ? 26 : 0; }
    int orbitHeight() const { return orbits ? 18 : 0; }
    int rowsHeight() const { int h = 0; for (const auto& r : rows) h += r.h + 4; return h; }
    int routesHeight() const { return routes.empty() ? 0 : 18 + 16 * (int) routes.size() + 4; }
    int getIdealHeight() const { return 26 + rowsHeight() + orbitHeight() + routesHeight() + liveHeight() + 4; }

    // Док внизу окна: содержимое карточки идёт колонками высотой wrapH (0 — одной колонкой, как в боковой панели)
    int wrapH = 0;
    static constexpr int kCardColW = 212;
    int colWidth = kCardColW; // в HUD колонки растягиваются на всю ширину панели (fitWidth)
    void fitWidth (int avail)
    {
        colWidth = kCardColW;
        // Space — компактный блок слева (нота или аккорд), на всю ширину не растягивается
        const bool compact = isCentre && processor.spaceMode() == tb::SpaceMode::Fill; // Space Fill: нота или аккорд
        colWidth = compact ? 300 : juce::jmax (kCardColW, avail / juce::jmax (1, flow().cols));
    }
    // Появление карточки: строки всплывают веером — по колонкам слева направо и сверху вниз (reveal 0…1)
    float reveal = 1.0f;
    static constexpr float kRevealSec = 0.62f;
    float appearAt (int x, int y) const
    {
        if (reveal >= 1.0f) return 1.0f;
        const float delay = 0.05f * (float) (x / juce::jmax (1, colWidth)) + 0.028f * (float) juce::jmax (0, (y - kTop0) / 27);
        const float e = juce::jlimit (0.0f, 1.0f, (reveal * kRevealSec - delay) / 0.24f);
        return e * e * (3.0f - 2.0f * e);
    }
    void applyReveal()
    {
        const auto fl = flow();
        for (size_t k = 0; k < rows.size(); ++k)
        {
            const float e = appearAt (fl.rows[k].x, fl.rows[k].y);
            rows[k].comp->setAlpha (e);
            rows[k].comp->setTransform (e < 1.0f ? juce::AffineTransform::translation (0.0f, (1.0f - e) * 9.0f) : juce::AffineTransform());
        }
        repaint();
    }
    void startReveal() { reveal = 0.0f; applyReveal(); }
    bool advanceReveal (float dt) // true — ещё идёт
    {
        if (reveal >= 1.0f) return false;
        reveal = juce::jmin (1.0f, reveal + dt / kRevealSec);
        applyReveal();
        return reveal < 1.0f;
    }

    static int gap() { return MidiPanel::kHud ? 5 : 4; }
    int labelWOf (const Row& r) const { return r.labelW > 0 ? r.labelW : kLabelW; }
    juce::String shownLabel (const Row& row) const
    {
        return row.label == "Orbit" ? "Orbit shape" : row.label == "Distance" ? "Ellipse distance"
             : row.label == "Rings" ? "Max distance" : row.label == "Speed" && row.comp != &speed ? "By speed"
             : row.label == "Turns" ? "By turns" : row.label == "Pan" ? "By position" : row.label;
    }
    // HUD, строки со значком: подпись — по самой длинной в своей колонке, чтобы подпись, ползунок и число шли ровной
    // сеткой без пустот (у графика Spacing — своя ширина)
    template <typename FlowT> int gridLabelW (const FlowT& fl, size_t k) const
    {
        const auto& row = rows[k];
        if (! MidiPanel::kHud || row.labelW <= 0 || row.label == "Spacing") return labelWOf (row);
        float w = 0;
        for (size_t q = 0; q < rows.size(); ++q)
            if (rows[q].labelW > 0 && rows[q].label != "Spacing" && fl.rows[q].x == fl.rows[k].x)
                w = juce::jmax (w, juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (11.5f)), shownLabel (rows[q])));
        return juce::roundToInt (w) + 24 + 14;
    }
    bool hasSpacingRow() const { for (const auto& r : rows) if (r.label == "Spacing") return true; return false; }
    struct Flow { std::vector<juce::Point<int>> rows; juce::Point<int> orbit, routes, live; int cols = 1;
                  std::vector<std::pair<juce::Point<int>, juce::String>> heads; };
    static constexpr int kTop0 = MidiPanel::kHud ? 6 : 26; // в HUD у карточки нет строки с именем (оно — в барабане)
    Flow flow() const
    {
        Flow f;
        int col = 0, y = kTop0, maxCol = 0;
        bool grouped = false;
        auto put = [&] (int h)
        {
            if (wrapH > 0 && y > kTop0 + (grouped ? 18 : 0) && y + h > wrapH) { ++col; y = kTop0 + (grouped ? 18 : 0); }
            const juce::Point<int> p (col * colWidth, y);
            y += h;
            maxCol = juce::jmax (maxCol, col);
            return p;
        };
        for (const auto& r : rows)
        {
            if (r.group.isNotEmpty()) // новый раздел — с новой колонки, с заголовком
            {
                if (&r != &rows.front()) ++col;
                y = kTop0;
                f.heads.push_back ({ { col * colWidth, y }, r.group });
                y += 18;
                grouped = true;
            }
            else if (r.breakBefore && y > kTop0 + (grouped ? 18 : 0)) { ++col; y = kTop0 + (grouped ? 18 : 0); }
            f.rows.push_back (put (r.h + gap()));
            maxCol = juce::jmax (maxCol, col + r.span - 1);
        }
        if (orbits && ! MidiPanel::kHud) f.orbit = put (orbitHeight());
        if (! routes.empty()) f.routes = put (routesHeight());
        if (extractor && ! MidiPanel::kHud) f.live = put (liveHeight());
        f.cols = maxCol + 1;
        return f;
    }
    int colW() const { return wrapH > 0 ? colWidth : getWidth(); }
    int getIdealWidth() const { return flow().cols * colWidth; }

    // Разводка MIDI: какой извлекатель из какого поля на какой канал (режим Channels; в MPE — каналы на лету).
    void buildRoutes (bool mpe)
    {
        routes.clear();
        routesMpe = mpe;
        const auto& sys = processor.getBaseSystem();
        const auto map = processor.channelMap();
        auto colourOf = [&] (int i) { return juce::Colour::fromFloatRGBA (sys[i].color[0], sys[i].color[1], sys[i].color[2], 1.0f); };
        const auto spaceColour = juce::Colour (0xffd8d8e6);
        auto chText = [&] (int ch) { return mpe ? juce::String ("MPE") : ch > 0 ? "Ch " + juce::String (ch) : juce::String ("no channel"); };
        if (extractor)
        {
            routesTitle = "MIDI out";
            if (! mpe && map.split[idx])
            {
                for (int c = 0; c < sys.count; ++c)
                    if (sys[c].role == tb::Role::Carrier)
                        routes.push_back ({ colourOf (c), juce::String (sys[c].name) + "  ->  " + chText (map.field[idx][c]), idx, 1u << c });
                routes.push_back ({ spaceColour, "Space  ->  " + chText (map.space[idx]), idx, 1u << 31 });
            }
            else
                routes.push_back ({ colour, "all fields + Space  ->  " + chText (map.single[idx]), idx, 0xffffffffu });
        }
        else if (carrier || isCentre)
        {
            routesTitle = isCentre ? "MIDI from Space" : "MIDI from this field";
            for (int i = 0; i < sys.count; ++i)
                if (sys[i].role == tb::Role::Extractor)
                    routes.push_back ({ colourOf (i), juce::String (sys[i].name) + "  ->  " + chText (map.of (i, isCentre ? tb::kSpaceSource : idx)),
                                        i, isCentre ? 1u << 31 : 1u << idx });
        }
        if (isCentre && processor.spaceMode() == tb::SpaceMode::Off) routes.clear();
    }

    // какие строки разводки звучат сейчас
    void setRoutesLive (const SceneSnapshot& snap)
    {
        bool changed = false;
        for (auto& r : routes)
        {
            const bool on = r.body < snap.count && snap.bodies[r.body].sounding && (snap.bodies[r.body].sourceMask & r.sources) != 0;
            if (on != r.active) { r.active = on; changed = true; }
        }
        if (changed) repaint();
    }
    bool routesForMpe() const { return routesMpe; }

    // что даёт орбита: ноты колец от ближней до дальней точки, или почему ручка упёрлась
    void setOrbitLive (const SceneSnapshot& snap)
    {
        if (! orbits || idx >= snap.count) return;
        const auto& b = snap.bodies[idx];
        juce::String text;
        bool warn = false;
        if (isRoot) text = MidiPanel::kHud ? "Orbit shape and ellipse distance change every orbit around this body" : "Shape / Size: every orbit around this body";
        else if (b.orbitLoose) text = "Shape: swirl (0) or dive (right) between stars";
        else if (b.targetA > 0 && b.ringCarrier >= 0 && b.ringCarrier < snap.count)
        {
            const auto& c = snap.bodies[b.ringCarrier];
            const auto& L = c.rings;
            const int last = L.last;
            const double peri = b.targetA * (1 - b.targetE), apo = b.targetA * (1 + b.targetE);
            const int lo = juce::jlimit (0, last, (int) L.ringAt (peri));
            const int hi = (int) L.ringAt (apo);
            const int n0 = L.noteAt (lo), n1 = L.noteAt (juce::jmin (hi, last));
            text << "plays " << mid::noteName (n0);
            if (n1 != n0) text << " .. " << mid::noteName (n1);
            text << "  (" << (juce::jmin (hi, last) - lo + 1) << (juce::jmin (hi, last) - lo == 0 ? " ring)" : " rings)");
            if (hi > last) { text << "  + outside"; warn = true; }
        }
        else if (b.targetA > 0) text = "e " + juce::String (b.targetE, 2) + "  a " + juce::String (b.targetA, 1);
        if (b.orbitLimit == 1) { text << "  | limit: " << (b.ringCarrier >= 0 ? "stability" : "stability"); warn = true; }
        if (b.orbitLimit == 2) { text << "  | limit: too close"; warn = true; }
        if (b.orbitMoving) text = juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 ")) + text;
        if (text != orbitText || warn != orbitWarn)
        {
            orbitText = text;
            orbitWarn = warn;
            repaint();
        }
    }

    void setLive (const SceneSnapshot::BodyState& b, int root, bool mpe)
    {
        if (! extractor) return;
        juce::String ch;
        if (mpe) ch = b.sounding ? "MPE ch " + juce::String (b.channel) : juce::String ("MPE");
        else
            for (int c = 1; c <= 16; ++c)
                if ((b.channelMask >> c) & 1u) ch << (ch.isEmpty() ? "Ch " : "+") << c;
        juce::String note;
        if (muteButton.getToggleState()) note = "muted";
        else if (! b.sounding) note = "-";
        else
        {
            if (b.isVoid) note << "space ";
            const int count = juce::jmax (1, b.noteCount);
            for (int k = 0; k < count; ++k)
            {
                const int n = juce::roundToInt (b.noteCount > 0 ? b.pitches[k] : b.pitch);
                const int iv = n - root;
                if (k > 0) note << "   ";
                note << mid::noteName (n) << (count > 1 ? " " : "  ") << (iv > 0 ? "+" : "") << juce::String (iv);
            }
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
        const int cw = colW();
        const auto fl = flow();
        if (! MidiPanel::kHud)
        {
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
            g.drawText (name, 28, 4, cw - (extractor ? 96 : 36), 18, juce::Justification::centredLeft);
        }
        // заголовки разделов (HUD): короткая цветная метка и название
        for (const auto& h : fl.heads)
        {
            const float e = appearAt (h.first.x, h.first.y);
            const FadeScope fade (g, e);
            g.setColour (colour.withAlpha (0.9f));
            g.fillRoundedRectangle ((float) h.first.x + 8.0f, (float) h.first.y + 4.0f, 3.0f, 9.0f, 1.5f);
            g.setColour (theme::text.withAlpha (0.85f));
            g.setFont (theme::font (10.5f, theme::Weight::Bold, 0.22f));
            g.drawText (h.second, h.first.x + 17, h.first.y, cw - 24, 16, juce::Justification::centredLeft);
        }

        g.setColour (theme::dim);
        g.setFont (juce::FontOptions (12.0f));
        for (size_t k = 0; k < rows.size(); ++k)
        {
            const auto& row = rows[k];
            if (MidiPanel::kHud && row.wide) continue;
            const int lx = fl.rows[k].x + 8, ly = fl.rows[k].y, lw = gridLabelW (fl, k);
            const float e = appearAt (fl.rows[k].x, fl.rows[k].y);
            const FadeScope fade (g, e);
            if (! MidiPanel::kHud || row.labelW <= 0)
            {
                g.setColour (theme::dim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (row.label, lx, ly, lw - 4, kCtrlH, juce::Justification::centredLeft);
                continue;
            }
            // физика: значок и название словами — три «расстояния» читаются по-разному
            const juce::String shown = shownLabel (row);
            drawRowIcon (g, row, juce::Rectangle<float> ((float) lx, (float) ly + 2.0f, 18.0f, 18.0f));
            g.setColour (theme::dim);
            g.setFont (juce::FontOptions (11.5f));
            g.drawText (shown, lx + 24, ly, lw - 26, kCtrlH, juce::Justification::centredLeft);
            if (row.label == "Spacing" && orbits)
            {
                g.setColour (orbitWarn ? juce::Colour (0xffe0a050) : theme::dim.withAlpha (0.75f));
                g.setFont (juce::FontOptions (10.5f));
                g.drawFittedText (orbitText, lx, ly + kCtrlH + 4, lw - 8, row.h - kCtrlH - 6, juce::Justification::topLeft, 5, 0.9f);
            }
        }

        if (orbits && ! MidiPanel::kHud)
        {
            g.setColour (orbitWarn ? juce::Colour (0xffe0a050) : theme::dim);
            g.setFont (juce::FontOptions (11.5f));
            g.drawFittedText (orbitText, fl.orbit.x + 8, fl.orbit.y, cw - 16, 16, juce::Justification::centredLeft, 1, 0.7f);
        }
        if (pinned && ! MidiPanel::kHud)
        {
            g.setColour (theme::dim);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText ("pinned", cw - 60, 4, 52, 18, juce::Justification::centredRight);
        }
        if (! routes.empty())
        {
            const int x = fl.routes.x;
            int y = fl.routes.y;
            g.setColour (theme::dim);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (routesTitle.toUpperCase(), x + 8, y, cw - 16, 16, juce::Justification::centredLeft);
            y += 18;
            for (const auto& r : routes)
            {
                g.setColour (r.dot.withAlpha (r.active ? 1.0f : 0.5f));
                g.fillEllipse ((float) x + 10.0f, (float) y + 4.0f, 8.0f, 8.0f);
                g.setColour (r.active ? theme::text : theme::dim);
                g.setFont (juce::FontOptions (12.0f, r.active ? juce::Font::bold : juce::Font::plain));
                g.drawFittedText (r.text, x + 24, y, cw - 32, 16, juce::Justification::centredLeft, 1, 0.7f);
                y += 16;
            }
        }
        if (extractor && ! MidiPanel::kHud)
        {
            const int x = fl.live.x, y = fl.live.y;
            g.setColour (theme::dim);
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText (channelText, x + 8, y, 90, 22, juce::Justification::centredLeft, 1, 0.6f);
            g.setColour (colour.interpolatedWith (juce::Colours::white, 0.5f));
            g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawFittedText (noteText, x + 90, y, cw - 98, 22, juce::Justification::centredRight, 1, 0.6f);
        }
    }

    void resized() override
    {
        const int cw = colW();
        const auto fl = flow();
        muteButton.setBounds (cw - 60, 4, 52, 18);
        for (size_t k = 0; k < rows.size(); ++k)
        {
            const juce::Rectangle<int> line (fl.rows[k].x + 8, fl.rows[k].y, cw * rows[k].span - 16, rows[k].h);
            rows[k].comp->setBounds (rows[k].wide ? line : line.withTrimmedLeft (gridLabelW (fl, k)));
        }
    }

    std::function<void()> onStructureChanged;
    int bodyIndex() const { return idx; }

    // значки строк раздела «Физика»: что именно меняет ручка
    void drawRowIcon (juce::Graphics& g, const Row& row, juce::Rectangle<float> r) const
    {
        const auto c = r.getCentre();
        const juce::PathStrokeType pen (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour (colour.interpolatedWith (theme::text, 0.45f).withAlpha (0.9f));
        if (row.label == "Orbit") // форма орбиты: вытянутый эллипс и тело в фокусе
        {
            g.drawEllipse (c.x - 8.5f, c.y - 4.5f, 17.0f, 9.0f, 1.2f);
            g.fillEllipse (c.x - 6.0f, c.y - 1.8f, 3.6f, 3.6f);
        }
        else if (row.label == "Distance") // расстояние по эллипсу: две вложенные орбиты и стрелки между ними
        {
            g.drawEllipse (c.x - 8.5f, c.y - 6.0f, 17.0f, 12.0f, 1.2f);
            g.drawEllipse (c.x - 4.0f, c.y - 2.8f, 8.0f, 5.6f, 1.0f);
            g.drawLine (c.x + 4.6f, c.y, c.x + 7.6f, c.y, 1.2f);
        }
        else if (row.label == "Rings") // предел: круг-граница, радиус до неё
        {
            juce::Path circle; circle.addEllipse (c.x - 8.0f, c.y - 8.0f, 16.0f, 16.0f);
            juce::Path dashed; const float d[] { 2.5f, 2.5f };
            pen.createDashedStroke (dashed, circle, d, 2);
            g.fillPath (dashed);
            g.fillEllipse (c.x - 1.6f, c.y - 1.6f, 3.2f, 3.2f);
            g.drawLine (c.x, c.y, c.x + 7.5f, c.y, 1.2f);
        }
        else if (row.label == "Spacing") // шаг колец: линии сгущаются
        {
            for (float dy : { -7.0f, -2.0f, 2.0f, 5.0f, 7.0f }) g.drawLine (c.x - 7.0f, c.y + dy, c.x + 7.0f, c.y + dy, 1.0f);
        }
        else if (row.label == "Bright" || row.label == "Gas") // яркость: точка с лучами
        {
            g.fillEllipse (c.x - 2.5f, c.y - 2.5f, 5.0f, 5.0f);
            for (int q = 0; q < 8; ++q)
            {
                const float a = (float) q * juce::MathConstants<float>::pi / 4.0f;
                g.drawLine (c.x + std::cos (a) * 5.0f, c.y + std::sin (a) * 5.0f, c.x + std::cos (a) * 8.0f, c.y + std::sin (a) * 8.0f, 1.1f);
            }
        }
        else if (row.label == "Level") // громкость: столбики
        {
            for (int q = 0; q < 4; ++q) g.fillRoundedRectangle (c.x - 7.5f + (float) q * 4.2f, c.y + 6.0f - (float) (q + 1) * 3.2f, 2.6f, (float) (q + 1) * 3.2f, 1.0f);
        }
        else if (row.label == "Speed") // скорость: шевроны
        {
            juce::Path ch;
            for (float dx : { -6.0f, -1.0f, 4.0f }) { ch.startNewSubPath (c.x + dx, c.y - 5.0f); ch.lineTo (c.x + dx + 4.0f, c.y); ch.lineTo (c.x + dx, c.y + 5.0f); }
            g.strokePath (ch, pen);
        }
        else if (row.label == "Turns") // повороты: дуга со стрелкой
        {
            juce::Path arc; arc.addCentredArc (c.x, c.y + 1.0f, 6.5f, 6.5f, 0.0f, -2.2f, 1.2f, true);
            g.strokePath (arc, pen);
            g.fillEllipse (c.x + 4.6f, c.y - 5.2f, 3.4f, 3.4f);
        }
        else if (row.label == "Pan") // положение: лево — право
        {
            g.drawLine (c.x - 8.0f, c.y, c.x + 8.0f, c.y, 1.2f);
            juce::Path ar; ar.startNewSubPath (c.x - 5.0f, c.y - 3.0f); ar.lineTo (c.x - 8.0f, c.y); ar.lineTo (c.x - 5.0f, c.y + 3.0f);
            ar.startNewSubPath (c.x + 5.0f, c.y - 3.0f); ar.lineTo (c.x + 8.0f, c.y); ar.lineTo (c.x + 5.0f, c.y + 3.0f);
            g.strokePath (ar, pen);
            g.fillEllipse (c.x - 1.8f, c.y - 1.8f, 3.6f, 3.6f);
        }
        else g.fillEllipse (c.x - 2.0f, c.y - 2.0f, 4.0f, 4.0f);
    }

private:

#if THREEBODY_SOUND
    // встроенный звук: синт пары «этот извлекатель + поле» — поле, тип, пресет, главные ручки, сколько физики
    void addSynthRows()
    {
        auto& bank = processor.soundBank();
        const auto& sys = processor.getBaseSystem();
        // поля, в которых тело может звучать: носители сцены и Space
        std::vector<int> fields;
        for (int c = 0; c < sys.count; ++c)
            if (sys[c].role == tb::Role::Carrier) fields.push_back (c);
        fields.push_back (SoundBank::kSpaceField);
        auto view = processor.getViewState();
        const juce::Identifier fieldKey ("soundField" + juce::String (idx));
        int field = view.getProperty (fieldKey, fields.front());
        if (std::find (fields.begin(), fields.end(), field) == fields.end()) field = fields.front();
        for (const int f : fields)
            soundField.addItem (f == SoundBank::kSpaceField ? juce::String ("Space") : juce::String (sys[f].name), f + 1);
        soundField.setSelectedId (field + 1, juce::dontSendNotification);
        soundField.setTooltip ("Which field's synth of this body to edit: in every field (and in Space) this body plays "
                               "its own synth");
        soundField.onChange = [this, fieldKey]
        {
            processor.getViewState().setProperty (fieldKey, soundField.getSelectedId() - 1, nullptr);
            restructureLater();
        };
        if (! MidiPanel::kHud) rows.push_back ({ "In", &soundField });

        const int t = bank.typeOf (idx, field);
        synthType.addItem ("Space VA", SoundBank::VA + 1);
        synthType.addItem ("Space Noise", SoundBank::Noise + 1);
        synthType.addItem ("Orbit", SoundBank::Orbit + 1);
        synthType.setSelectedId (t + 1, juce::dontSendNotification);
        synthType.setTooltip ("Synth of this body in this field (each note follows this body's flight). "
                              "Space VA: a classic synth. Space Noise: noises and textures");
        synthType.onChange = [this, field]
        {
            processor.soundBank().setType (idx, field, synthType.getSelectedId() - 1);
            restructureLater();
        };
        if (! MidiPanel::kHud) rows.push_back ({ "Synth", &synthType });
        // HUD: синт выбирается плашкой с цветной иконкой в блоке ручек (SynthMock); скрытый список — носитель действия
        synthMock.setSynth (t);
        synthMock.onPickSynth = [this] (int type) { synthType.setSelectedId (type + 1, juce::sendNotificationAsync); };

        for (int i = 0; i < bank.numPresets (t); ++i) soundPreset.addItem (bank.presetName (t, i), i + 1);
        soundPreset.setSelectedId (bank.presetOf (idx, field, t) + 1, juce::dontSendNotification);
        soundPreset.setTooltip ("Preset of this synth. Plays when Sound is on");
        soundPreset.onChange = [this, field, t] { processor.soundBank().applyPreset (idx, field, t, soundPreset.getSelectedId() - 1); };
        if (! MidiPanel::kHud) rows.push_back ({ "Preset", &soundPreset });

        auto& st = bank.params (idx, field, t);
        const juce::String pre = t == SoundBank::VA ? SoundBank::kVAPrefix : t == SoundBank::Noise ? SoundBank::kNoisePrefix : SoundBank::kOrbitPrefix;
        int k = 0;
        auto knob = [&] (const char* id, const char* label, const char* tip)
        {
            auto& sl = soundKnobs[(size_t) k++];
            styleSlider (sl);
            sl.setTooltip (tip);
            soundAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (st, pre + id, sl));
            if (juce::String (id) == "gain")
            {
                sl.textFromValueFunction = [] (double v) { return juce::String (v, 1) + " dB"; };
                sl.updateText();
            }
            rows.push_back ({ label, &sl });
        };
        if (t == SoundBank::Orbit) // у Orbit всё остальное — в колонке ручек справа
        {
            knob ("gain", "Level", "Volume of this synth");
            return;
        }
        if (t == SoundBank::Noise)
            knob ("macro", "Gas", "Intensity: the main control of the preset (roar, density, brightness). Physics adds to it");
        else
            knob ("flt_cutoff", "Bright", "Filter cutoff. Physics (speed, sharp turns) opens it further");
        knob ("gain", "Level", "Volume of this synth");
        knob ("phys_speed", "Speed", t == SoundBank::VA ? "How much the body's speed brightens its notes"
                                                         : "How much the body's speed adds to Intensity");
        knob ("phys_accel", "Turns", t == SoundBank::VA ? "How much sharp turns (acceleration) brighten the notes"
                                                         : "How much sharp turns (acceleration) add to Intensity");
        knob ("phys_pan", "Pan", "How much the body's position (left / right of the scene centre) pans its notes");
    }

    void restructureLater()
    {
        juce::Component::SafePointer<BodyCard> self (this);
        juce::MessageManager::callAsync ([self] { if (self != nullptr && self->onStructureChanged) self->onStructureChanged(); });
    }

    juce::ComboBox soundField, synthType, soundPreset;
    std::array<juce::Slider, 5> soundKnobs;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> soundAttachments;
#endif

    // ── ноты поля: лад, свой лад, тоника, октавы, сдвиг, направление, размер, кривая ──
    void addNotesRows (const tb::Body& base, const MidiSystemConfig::BodyEdit& cfg)
    {
        notes = cfg.hasNotes ? cfg.notes : base.notes;
        scaleValue = base.scale;

        scale.addItem ("Default", 1);
        {
            // по разделам: обычные, лады (modes), народные, созвучия; номер пункта = номер лада + 2
            struct Section { const char* title; std::initializer_list<const char*> names; };
            const Section sections[] {
                { "Standard", { "Major", "Natural Minor", "Harmonic Minor", "Melodic Minor", "Major Pentatonic", "Minor Pentatonic", "Blues",
                                "Chromatic", "Whole Tone", "Diminished", "Augmented" } },
                { "Modes",    { "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian", "Lydian Dominant" } },
                { "World",    { "Hirajoshi", "In Sen", "Iwato", "Kumoi", "Yo", "Pelog", "Chinese", "Egyptian", "Hijaz", "Byzantine",
                                "Hungarian Minor", "Persian", "Prometheus" } },
                { "Chords",   { "Fifths", "Major Triad", "Minor Triad", "Major 7", "Minor 7" } } };
            std::vector<bool> used ((size_t) tb::kNumScales, false);
            for (const auto& sec : sections)
            {
                scale.addSectionHeading (sec.title);
                for (const char* n : sec.names)
                    if (const int i = tb::scaleIndexByName (n); i >= 0) { scale.addItem (n, i + 2); used[(size_t) i] = true; }
            }
            for (int i = 0; i < tb::kNumScales; ++i) // на случай лада, не попавшего в разделы
                if (! used[(size_t) i]) scale.addItem (tb::scaleName (i), i + 2);
        }
        scale.addItem ("Custom", kCustomId);
        scale.setSelectedId (scaleValue == tb::kCustomScale ? kCustomId : scaleValue >= 0 ? scaleValue + 2 : 1, juce::dontSendNotification);
        scale.onChange = [this]
        {
            const int id = scale.getSelectedId();
            if (id == kCustomId)
            {
                notes.customMask = shownMask(); // свой лад начинается с того, что было
                processor.setBodyNotes (idx, notes);
                scaleValue = tb::kCustomScale;
            }
            else scaleValue = id <= 1 ? tb::kDefaultScale : id - 2;
            processor.setBodyScale (idx, scaleValue);
            refreshNotes();
        };
        rows.push_back ({ "Scale", &scale });

        keys.onChange = [this] (std::uint16_t m)
        {
            notes.customMask = m;
            scaleValue = tb::kCustomScale;
            scale.setSelectedId (kCustomId, juce::dontSendNotification);
            processor.setBodyNotes (idx, notes);
            processor.setBodyScale (idx, scaleValue);
            refreshNotes();
        };
        keys.setTooltip ("Notes of the scale from the tonic. Click a key: a custom scale (any key can be off, but not all)");
        rows.push_back ({ "Keys", &keys, MidiPanel::kHud ? 46 : 20, MidiPanel::kHud });

        rootBox.addItem ("Default", 1);
        for (int n = 24; n <= 84; ++n) rootBox.addItem (mid::noteName (n), n + 2);
        rootBox.setSelectedId (notes.root >= 0 ? notes.root + 2 : 1, juce::dontSendNotification);
        rootBox.onChange = [this] { const int id = rootBox.getSelectedId(); notes.root = id <= 1 ? -1 : id - 2; pushNotes(); };
        rootBox.setTooltip ("Tonic of this field. Default: Root of the plugin");
        rows.push_back ({ "Root", &rootBox });

        for (int o = 1; o <= 4; ++o) octavesBox.addItem (juce::String (o) + (o == 1 ? " octave" : " octaves"), o);
        octavesBox.setSelectedId (notes.octaves, juce::dontSendNotification);
        octavesBox.onChange = [this] { notes.octaves = octavesBox.getSelectedId(); pushNotes(); };
        octavesBox.setTooltip ("How many octaves from the body to the field edge");
        rows.push_back ({ "Octaves", &octavesBox });

        for (int k = -2; k <= 2; ++k) shiftBox.addItem ((k > 0 ? "+" : "") + juce::String (k) + " oct", k + 3);
        shiftBox.setSelectedId (notes.shift + 3, juce::dontSendNotification);
        shiftBox.onChange = [this] { notes.shift = shiftBox.getSelectedId() - 3; pushNotes(); };
        shiftBox.setTooltip ("Shift the whole field by octaves");
        rows.push_back ({ "Shift", &shiftBox });

        directionBox.addItem ("Low at the body", 1);
        directionBox.addItem ("High at the body", 2);
        directionBox.setSelectedId (notes.inverted ? 2 : 1, juce::dontSendNotification);
        directionBox.onChange = [this] { notes.inverted = directionBox.getSelectedId() == 2; pushNotes(); };
        rows.push_back ({ "Order", &directionBox });

        // размер поля: 100 % — опора сцены (авто под конструкцию × опора из dev-панели), дальше — вручную
        styleSlider (field);
        field.setRange (ThreeBodyMidiProcessor::kFieldScaleMin, ThreeBodyMidiProcessor::kFieldScaleMax, 0.01);
        field.setSkewFactorFromMidPoint (1.0);
        field.setValue (processor.fieldKnob (idx), juce::dontSendNotification);
        field.setDoubleClickReturnValue (true, 1.0);
        field.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
        field.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue() / 100.0; };
        field.updateText();
        field.onValueChange = [this] { processor.setBodyFieldScale (idx, field.getValue()); };
        field.setTooltip ("Rings: size of this note field (all its rings). 100 %: the scene's reference size. "
                          "Double-click: back to 100 %");
        rows.push_back ({ "Rings", &field });

        curveEditor.onChange = [this] (const float* c) { for (int k = 0; k < 4; ++k) notes.curve[k] = c[k]; pushNotes(); };
        curveEditor.setTooltip ("Spacing of the rings: drag the two handles. Straight line: equal rings. "
                                "Double-click: straight");
        rows.push_back ({ "Spacing", &curveEditor, 96 });
        refreshNotes();
    }

    // Space Fill: нота или аккорд — клавиши от тоники звучат вместе
    void addChordRows (const tb::Body& base, const MidiSystemConfig::BodyEdit& cfg)
    {
        notes = cfg.hasNotes ? cfg.notes : base.notes;
        chordMode = true;
        keys.onChange = [this] (std::uint16_t m) { notes.chordMask = m; pushNotes(); };
        keys.setTooltip ("Notes of the chord from the tonic: every key that is on sounds together. One key: one note");
        rows.push_back ({ "Keys", &keys, MidiPanel::kHud ? 46 : 20, MidiPanel::kHud });

        rootBox.addItem ("Default", 1);
        for (int n = 24; n <= 84; ++n) rootBox.addItem (mid::noteName (n), n + 2);
        rootBox.setSelectedId (notes.root >= 0 ? notes.root + 2 : 1, juce::dontSendNotification);
        rootBox.onChange = [this] { const int id = rootBox.getSelectedId(); notes.root = id <= 1 ? -1 : id - 2; pushNotes(); };
        rootBox.setTooltip ("Tonic of the chord. Default: Root of the plugin");
        rows.push_back ({ "Root", &rootBox });

        for (int k = -2; k <= 2; ++k) shiftBox.addItem ((k > 0 ? "+" : "") + juce::String (k) + " oct", k + 3);
        shiftBox.setSelectedId (notes.shift + 3, juce::dontSendNotification);
        shiftBox.onChange = [this] { notes.shift = shiftBox.getSelectedId() - 3; pushNotes(); };
        shiftBox.setTooltip ("Shift the chord by octaves");
        rows.push_back ({ "Shift", &shiftBox });
        refreshNotes();
    }

    void pushNotes()
    {
        processor.setBodyNotes (idx, notes);
        refreshNotes();
    }

    // что показывают клавиши: свой лад — маска, лад — его ноты
    std::uint16_t shownMask() const
    {
        if (chordMode) return notes.chordMask;
        if (scaleValue == tb::kCustomScale) return notes.customMask;
        int steps[12];
        const int n = tb::fieldScaleSteps (scaleValue, 0, defaultScale(), steps);
        std::uint16_t m = 0;
        for (int k = 0; k < n; ++k) m |= (std::uint16_t) (1u << steps[k]);
        return m;
    }

    int defaultScale() const { return juce::jlimit (0, tb::kNumScales - 1, (int) processor.getAPVTS().getRawParameterValue (mid::scale)->load()); }
    int globalRoot() const { return (int) processor.getAPVTS().getRawParameterValue (mid::root)->load(); }

public:
    void refreshNotes()
    {
        if (! (carrier || isCentre)) return;
        const int root = notes.root >= 0 ? notes.root : globalRoot();
        keys.set (shownMask(), root, colour);
        if (chordMode) return;
        const auto layout = tb::makeRingLayout (notes, scaleValue, 1.0, 0.0, globalRoot(), defaultScale());
        curveEditor.set (notes.curve, layout, colour);
    }
private:
    static constexpr int kCustomId = 1000;
    tb::FieldNotes notes;
    int scaleValue = tb::kDefaultScale;
    KeysRow keys;
    CurveEditor curveEditor;
    juce::ComboBox rootBox, octavesBox, shiftBox, directionBox;
    juce::ComboBox spaceModeBox;
    juce::ToggleButton overButton { "Over fields" }, splitButton { "Split by field" };
    bool isCentre = false;     // карточка Space
    bool chordMode = false;    // Space Fill: клавиши — аккорд

    struct Route { juce::Colour dot; juce::String text; int body; std::uint32_t sources; bool active = false; };
    std::vector<Route> routes;
    juce::String routesTitle;
    bool routesMpe = false;

    ThreeBodyMidiProcessor& processor;
    int idx;
    juce::String name, channelText, noteText { "-" };
    juce::Colour colour;
    bool carrier = false, extractor = false, orbits = false, isRoot = false, pinned = false;
    tb::OrbitShape nominal;
    juce::String orbitText;
    bool orbitWarn = false;
    juce::Slider mass, speed, field, shape, size;
    juce::ComboBox role, scale;
    juce::TextButton muteButton { "Mute" };
    SynthMock synthMock;
    std::vector<Row> rows;
};

// ── панель ───────────────────────────────────────────────────────────────────

MidiPanel::MidiPanel (ThreeBodyMidiProcessor& p, std::function<void()> viewChanged)
    : processor (p), onViewChanged (std::move (viewChanged))
{
    setOpaque (true);
    fixViewState();

    // ── система ──
    if (! kHud) header ("3-Body MIDI");
    fillScenarioBox();
    for (auto* box : { &planetsBox, &mathBox, &scenarioBox })
    {
        box->onChange = [this, box]
        {
            const int id = box->getSelectedId();
            if (id > 0 && id - 1 != (int) processor.getConfig().scenario)
                processor.loadScenario ((tb::Scenario) (id - 1), false);
            showScenario(); // выбранная сцена — в своём меню, в двух других «—»
        };
    }
    if (! kHud)
    {
#if THREEBODY_FILAMENT
    // три меню сцен: списки Planets и Math (раскладывает dev-панель Scene) и Old — всё остальное
    addAndMakeVisible (planetsBox);
    rows.push_back ({ Row::Labelled, "Planets", &planetsBox });
    addAndMakeVisible (mathBox);
    rows.push_back ({ Row::Labelled, "Math", &mathBox });
    addAndMakeVisible (scenarioBox);
    rows.push_back ({ Row::Labelled, "Old", &scenarioBox });
#else
    addAndMakeVisible (scenarioBox);
    rows.push_back ({ Row::Labelled, "Scenario", &scenarioBox });
#endif

    }
    playButton.setClickingTogglesState (true);
    playButton.onStateChange = [this] { playButton.setButtonText (playButton.getToggleState() ? "Pause" : "Play"); };
    playAttachment = std::make_unique<ButtonAttachment> (processor.getAPVTS(), mid::run, playButton);
    resetButton.onClick = [this] { processor.resetSystem(); };
    if (! kHud)
    {
        addAndMakeVisible (playButton);
        addAndMakeVisible (resetButton);
        rows.push_back ({ Row::Pair, {}, &playButton, &resetButton, 28 });
        makeSlider (mid::timeSpeed, "Time speed");
    }

    // ── вид ── (в HUD — значки справа сверху; кнопки остаются невидимыми носителями действий dev-окон)
    const size_t viewFrom = rows.size();
    header ("View");
    cameraBox.onChange = [this]
    {
        const int id = cameraBox.getSelectedId();
        if (id <= 0) return;
        processor.getViewState().setProperty ("follow", id == 2 ? -3 : id == 3 ? -4 : -2, nullptr); // −2 центр сцены, −3 выделенное тело, −4 центр масс
        if (onViewChanged) onViewChanged();
    };
    cameraBox.setTooltip ("Camera: the scene centre (fixed, grid origin), the centre of mass of the system or the selected body");
    addAndMakeVisible (cameraBox);
    rows.push_back ({ Row::Labelled, "Camera", &cameraBox });
    // кольца нот на сцене: вкл / выкл (вместе с подписями нот колец)
    ringsButton.setToggleState ((bool) processor.getViewState().getProperty ("rings", true), juce::dontSendNotification);
    ringsButton.setTooltip ("Show the note rings and their note names on the scene");
    ringsButton.onClick = [this]
    {
        processor.getViewState().setProperty ("rings", ringsButton.getToggleState(), nullptr);
        if (onViewChanged) onViewChanged();
    };
    addAndMakeVisible (ringsButton);
    rows.push_back ({ Row::Single, {}, &ringsButton });
#if THREEBODY_FILAMENT
    // ветка test_3d: сцена на Filament (PBR, тени); выкл — прежняя 2D
    scene3dButton.setToggleState ((bool) processor.getViewState().getProperty ("scene3d", true), juce::dontSendNotification);
    scene3dButton.setTooltip ("Test: 3D scene on Filament (lit planets, shadows). Off: the 2D scheme");
    scene3dButton.onClick = [this]
    {
        processor.getViewState().setProperty ("scene3d", scene3dButton.getToggleState(), nullptr);
        if (onViewChanged) onViewChanged();
    };
    addAndMakeVisible (scene3dButton);
    rows.push_back ({ Row::Single, {}, &scene3dButton });
    // dev: облик звезды — только в Standalone
    if (processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        DevStarWindow::loadSaved();
        starLookButton.onClick = [this]
        {
            if (starLookWindow == nullptr) starLookWindow = std::make_unique<DevStarWindow>();
            starLookWindow->setVisible (true);
            starLookWindow->toFront (true);
        };
        addAndMakeVisible (starLookButton);
        rows.push_back ({ Row::Single, {}, &starLookButton });
    }
    // dev: вид тел сценария из библиотеки Celestial — и в DAW (в Standalone симуляция не идёт)
    sceneDevButton.onClick = [this]
    {
        if (sceneDevWindow == nullptr)
            sceneDevWindow = std::make_unique<DevSceneWindow> (processor, [this] (int i) { processor.selectBody (i); });
        sceneDevWindow->setVisible (true);
        sceneDevWindow->toFront (true);
    };
    addAndMakeVisible (sceneDevButton);
    rows.push_back ({ Row::Single, {}, &sceneDevButton });
#endif
    if (kHud)
    {
        for (size_t i = viewFrom; i < rows.size(); ++i)
            for (auto* c : { rows[i].a, rows[i].b }) if (c != nullptr) c->setVisible (false);
        rows.resize (viewFrom);
    }

    // ── ноты, звук, Mass & speed ── (в HUD — в окне общих настроек: значок-шестерёнка справа сверху, Hud.h)
    const size_t globalsFrom = rows.size();
    header ("Notes");
    makeCombo (mid::scale, "Scale");
    makeSlider (mid::root, "Root");
    makeCombo (mid::outMode, "Output");
#if THREEBODY_SOUND
    // встроенный звук: каждое тело играет своим инструментом (выбор — в карточке тела); MIDI-выход остаётся
    header ("Sound");
    makeToggle (mid::sound, "Sound: bodies play their synths").setTooltip (
        "Built-in synths (Space VA / Space Noise): every body has its own synth in every field it plays in (pick them "
        "in the body's card), each note follows the body's flight. MIDI out keeps working");
    makeSlider (mid::soundVolume, "Volume");
#endif

    header ("Selected body");
    advancedButton.setToggleState ((bool) processor.getViewState().getProperty ("advanced", false), juce::dontSendNotification);
    advancedButton.setTooltip ("Show mass and speed of every body. Risky: these can throw bodies out of the system");
    advancedButton.onClick = [this]
    {
        processor.getViewState().setProperty ("advanced", advancedButton.getToggleState(), nullptr);
        juce::Component::SafePointer<MidiPanel> self (this);
        juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
    };
    addAndMakeVisible (advancedButton);
    rows.push_back ({ Row::Single, {}, &advancedButton });
    if (kHud)
    {
        for (size_t i = globalsFrom; i < rows.size(); ++i)
            for (auto* c : { rows[i].a, rows[i].b }) if (c != nullptr) c->setVisible (false);
        rows.resize (globalsFrom);
    }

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

// Меню сцен. В 3D — три: Planets и Math (списки dev-панели Scene) и scenarioBox — Old, остальные сцены со
// старыми разделами; в 2D — одно scenarioBox со всеми. Номер пункта — номер сценария + 1; сцена — в одном меню.
void MidiPanel::fillScenarioBox()
{
    std::vector<bool> listed ((size_t) tb::kNumScenarios, false);
#if THREEBODY_FILAMENT
    const auto& vis = celestial::Visuals::get();
    for (const auto& [box, l] : { std::pair { &planetsBox, &vis.planets }, std::pair { &mathBox, &vis.math } })
    {
        box->clear (juce::dontSendNotification);
        for (const int i : *l)
            if (i >= 0 && i < tb::kNumScenarios && ! listed[(size_t) i])
            {
                box->addItem (tb::scenarioLabel ((tb::Scenario) i), i + 1);
                listed[(size_t) i] = true;
            }
    }
    shownListsGen = vis.listsGeneration();
#endif
    scenarioBox.clear (juce::dontSendNotification);
    juce::String head;   // заголовок раздела — перед первой его сценой (раздел, где всё разобрано, не показывается)
    for (int i = 0; i < tb::kNumScenarios; ++i)
    {
        if (i == 0)                 head = "Classic";
        if (i == tb::kFirstFigure)  head = "Three-body figures";
        if (i == tb::kFirstMusic)   head = "Music systems";
        if (i == tb::kFirstBetween) head = "Between stars";
        if (i == tb::kFirstCosmic)  head = "Cosmic figures";
        if (listed[(size_t) i]) continue;
        if (head.isNotEmpty()) { scenarioBox.addSectionHeading (head); head = {}; }
        scenarioBox.addItem (tb::scenarioLabel ((tb::Scenario) i), i + 1);
    }
    showScenario();
}

// текущая сцена — выбрана в том меню, где она есть; в остальных — «—» (пустое меню — «empty» и неактивно)
void MidiPanel::showScenario()
{
    const int id = (int) processor.getConfig().scenario + 1;
    for (auto* box : { &planetsBox, &mathBox, &scenarioBox })
    {
        const bool has = box->indexOfItemId (id) >= 0;
        box->setSelectedId (has ? id : 0, juce::dontSendNotification);
        box->setTextWhenNothingSelected (box->getNumItems() > 0 ? "-" : "empty");
        box->setEnabled (box->getNumItems() > 0);
    }
}

void MidiPanel::timerCallback()
{
    processor.copySnapshot (snap);
#if THREEBODY_FILAMENT
    if (celestial::Visuals::get().listsGeneration() != shownListsGen) fillScenarioBox(); // списки правят в dev-панели
#endif
    // клик по телу на сцене выделяет его — показать его карточку
    if (processor.selectedBody() != shownBody)
    {
        juce::Component::SafePointer<MidiPanel> self (this);
        juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
        shownBody = processor.selectedBody();
    }
    const bool mpe = processor.outputMode() == tb::MidiOutMode::Mpe;
    for (auto& c : cards)
    {
        if (c->routesForMpe() != mpe) // Output сменили — разводка другая
        {
            juce::Component::SafePointer<MidiPanel> self (this);
            juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
        }
        c->setRoutesLive (snap);
        if (c->bodyIndex() < snap.count)
        {
            c->setLive (snap.bodies[c->bodyIndex()], snap.root, mpe);
            c->setOrbitLive (snap);
        }
    }
    for (auto& c : cards) c->refreshNotes(); // Root / Scale сверху меняют клавиши и кривую
}

// Вид зафиксирован: следы и сетка всегда, без GPU — и в старых проектах тоже.
void MidiPanel::fixViewState()
{
    auto view = processor.getViewState();
    view.setProperty ("trails", true, nullptr);
    view.setProperty ("grid", true, nullptr);
    view.setProperty ("topView", false, nullptr);
    view.setProperty ("trailLength", 260, nullptr);
    view.setProperty ("gpu", false, nullptr);
    view.setProperty ("trailScale", 1.0, nullptr); // хвост — не настройка: короткий, по скорости тела
}

void MidiPanel::refreshSystemControls()
{
    showScenario();

    fixViewState();
    if (onViewChanged) onViewChanged();
}

void MidiPanel::refreshCameraBox()
{
    cameraBox.clear (juce::dontSendNotification);
    cameraBox.addItem ("Scene centre", 1);
    cameraBox.addItem ("Centre of mass", 3);
    cameraBox.addItem ("Selected body", 2);
    const int follow = processor.getViewState().getProperty ("follow", -2);
    cameraBox.setSelectedId (follow == -3 ? 2 : follow == -4 ? 3 : 1, juce::dontSendNotification);
}

void MidiPanel::rebuildBodies()
{
    refreshCameraBox();
    // сменилось тело или его роль — прежний вид панели плавно гаснет поверх нового, новый всплывает веером
    int key = processor.selectedBody() * 16;
    {
        const auto& sys = processor.getBaseSystem();
        const int sel = processor.selectedBody();
        key += sel == ThreeBodyMidiProcessor::kSpace ? 8 + (int) processor.spaceMode() : sel >= 0 && sel < sys.count ? (int) sys[sel].role : 0;
        key += 4096 * (int) processor.getConfig().scenario;
    }
    const bool animate = kHud && animKey != -1 && key != animKey && isShowing() && getWidth() > 0;
    if (animate)
    {
        ghost = createComponentSnapshot (getLocalBounds(), true, 1.0f);
        ghostAlpha = 1.0f;
    }
    animKey = key;
    cards.clear();
    const auto& cfg = processor.getConfig();
    const auto pristine = tb::buildScenario (cfg.scenario, cfg.randomize, cfg.seed, true);
    const auto& base = processor.getBaseSystem();

    // одна карточка — выделенного тела (выбор — полоса тел сверху или клик по сцене)
    std::vector<int> order;
    shownBody = processor.selectedBody();
    if ((shownBody >= 0 && shownBody < base.count) || shownBody == ThreeBodyMidiProcessor::kSpace) order.push_back (shownBody);

    for (int i : order)
    {
        auto card = std::make_unique<BodyCard> (processor, i, i < pristine.count ? pristine[i] : pristine.space,
                                                kHud ? (bool) processor.getViewState().getProperty ("advanced", false) : advancedButton.getToggleState());
        card->onStructureChanged = [this]
        {
            juce::Component::SafePointer<MidiPanel> self (this);
            juce::MessageManager::callAsync ([self] { if (self != nullptr) self->rebuildBodies(); });
        };
        addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }
    layoutRows();
    if (animate)
    {
        for (auto& c : cards) c->startReveal();
        anim.last = juce::Time::getMillisecondCounterHiRes();
        anim.tick = [this]
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            const float dt = (float) juce::jlimit (0.0, 0.05, (now - anim.last) / 1000.0);
            anim.last = now;
            bool busy = false;
            if (ghostAlpha > 0.0f) { ghostAlpha = juce::jmax (0.0f, ghostAlpha - dt / 0.20f); busy = busy || ghostAlpha > 0.0f; if (ghostAlpha <= 0.0f) ghost = {}; }
            for (auto& c : cards) busy = c->advanceReveal (dt) || busy;
            repaint();
            if (! busy) anim.stopTimer();
        };
        anim.startTimerHz (60);
    }
}

void MidiPanel::paintOverChildren (juce::Graphics& g)
{
    if (ghostAlpha > 0.0f && ghost.isValid())
    {
        g.setOpacity (ghostAlpha);
        g.drawImageAt (ghost, 0, 0);
    }
}

// Док внизу окна: каждая группа (от заголовка до заголовка) — своя колонка, слева направо; группа, которая
// целиком помещается под предыдущей, встаёт под неё. Подпись строки — слева от ручки. Справа — карточка
// выделенного тела, её строки идут колонками. Не помещается по ширине — горизонтальная прокрутка.
void MidiPanel::layoutDock()
{
    const int H = getHeight() > 0 ? getHeight() : 192;
    const int top = 8, bottom = H - 6;
    int x = kPad, y = top;
    auto rowH = [] (const Row& r)
    {
        switch (r.kind)
        {
            case Row::Header:   return 24;
            case Row::Labelled: return kCtrlH + 4;
            case Row::Single:   return kCtrlH + 4;
            case Row::Pair:     return r.height + 6;
        }
        return 0;
    };
    const int n = (int) rows.size();
    int cardsHeader = -1; // заголовок последней группы — над карточкой тела
    for (int i = 0; i < n; ++i)
        if (rows[(size_t) i].kind == Row::Header) cardsHeader = i;

    for (int i = 0; i < n; ++i)
    {
        auto& r = rows[(size_t) i];
        if (r.kind == Row::Header && i > 0)
        {
            int group = 0;
            for (int k = i; k < n && (k == i || rows[(size_t) k].kind != Row::Header); ++k) group += rowH (rows[(size_t) k]);
            if (i == cardsHeader || y + 4 + group > bottom) { x += kDockColW + kDockGap; y = top; }
            else y += 4;
        }
        else if (y + rowH (r) > bottom) { x += kDockColW + kDockGap; y = top; }
        r.x = x; r.y = y; r.w = kDockColW;
        if (i > cardsHeader && cardsHeader >= 0)
        {
            // строки группы тела (Mass & speed) — в строке её заголовка, справа
            r.y = top;
            r.a->setBounds (x + 108, top - 1, 170, kCtrlH);
            continue;
        }
        switch (r.kind)
        {
            case Row::Header: break;
            case Row::Labelled: r.a->setBounds (x + kDockLabelW, y, kDockColW - kDockLabelW, kCtrlH); break;
            case Row::Single:   r.a->setBounds (x - 4, y, kDockColW + 4, kCtrlH); break;
            case Row::Pair:
            {
                const int half = (kDockColW - 8) / 2;
                r.a->setBounds (x, y, half, r.height);
                r.b->setBounds (x + half + 8, y, kDockColW - half - 8, r.height);
                break;
            }
        }
        y += rowH (r);
    }
    const int cardTop = kHud ? top - 4 : top + 28;
    int right = x + kDockColW;
    for (auto& c : cards)
    {
        c->wrapH = bottom - cardTop;
        if (kHud)
        {
            int avail = getWidth();
            if (auto* vp = findParentComponentOfClass<juce::Viewport>(); vp != nullptr && vp->getWidth() > 0) avail = vp->getWidth();
            c->fitWidth (avail - 2 * kPad);
        }
        c->setBounds (x, cardTop, c->getIdealWidth(), bottom - cardTop);
        c->resized();
        x += c->getWidth() + 8;
        right = juce::jmax (right, c->getRight());
    }
    idealWidth = right + kPad;
    idealHeight = H;
    int w = idealWidth;
    if (auto* vp = findParentComponentOfClass<juce::Viewport>()) w = juce::jmax (w, vp->getWidth());
    if (getWidth() != w)
        setSize (w, H);
    repaint();
}

void MidiPanel::layoutRows()
{
    if (dock) { layoutDock(); return; }
    const int w = getWidth() > 0 ? getWidth() : 260;
    const int inner = w - 2 * kPad;
    int y = kPad - 6;
    auto place = [&] (Row& r)
    {
        r.y = y;
        r.x = kPad;
        r.w = inner;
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
    };
    const int tail = tailFrom < 0 ? (int) rows.size() : tailFrom;
    for (int i = 0; i < tail; ++i) place (rows[(size_t) i]);
    for (auto& c : cards)
    {
        c->wrapH = 0;
        const int h = c->getIdealHeight();
        c->setBounds (kPad, y, w - 2 * kPad, h);
        y += h + 8;
    }
    for (int i = tail; i < (int) rows.size(); ++i) place (rows[(size_t) i]);
    idealHeight = y + kPad;
    // фон панели — до низа рамки, даже если содержимого меньше
    int h = idealHeight;
    if (auto* vp = findParentComponentOfClass<juce::Viewport>()) h = juce::jmax (h, vp->getHeight());
    if (getHeight() != h)
        setSize (w, h);
    repaint();
}

void MidiPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::panelSolid);
    if (dock)
    {
        for (const auto& r : rows)
        {
            if (r.kind == Row::Header)
            {
                const bool title = ! kHud && &r == &rows.front();
                g.setColour (title ? theme::text : theme::accent);
                g.setFont (juce::FontOptions (title ? 16.0f : 12.0f, juce::Font::bold));
                g.drawText (title ? r.text : r.text.toUpperCase(), r.x, r.y, r.w, 20, juce::Justification::centredLeft);
                if (r.y < 12 && r.x > kPad) // новая колонка — тонкая черта слева
                {
                    g.setColour (theme::line);
                    g.drawVerticalLine (r.x - kDockGap / 2, 10.0f, (float) getHeight() - 10.0f);
                }
            }
            else if (r.kind == Row::Labelled)
            {
                g.setColour (theme::dim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawFittedText (r.text, r.x, r.y, kDockLabelW - 4, kCtrlH, juce::Justification::centredLeft, 1, 0.8f);
            }
        }
        return;
    }
    for (const auto& r : rows)
    {
        const int y = r.y;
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
                break;
            }
            case Row::Labelled:
                g.setColour (theme::dim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (r.text, kPad, y, getWidth() - 2 * kPad, kLabelH, juce::Justification::centredLeft);
                break;
            case Row::Single: case Row::Pair: break;
        }
    }
}

void MidiPanel::resized()
{
    layoutRows();
}

#if THREEBODY_FILAMENT
juce::Component* MidiPanel::openSceneDev()
{
    if (sceneDevButton.onClick) sceneDevButton.onClick();
    return sceneDevWindow != nullptr ? sceneDevWindow->getContentComponent() : nullptr;
}
#endif
