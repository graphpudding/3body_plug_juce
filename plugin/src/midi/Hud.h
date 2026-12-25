#pragma once

// 3Body MIDI: лёгкие элементы поверх сцены (вместо строк нижней панели).
//   TimeStrip    — тонкая шкала скорости времени вверху по центру;
//   Transport    — play / pause и reset по центру под сценой;
//   ViewIcons    — значки справа сверху: кольца нот, 3D-сцена, камера, dev-окна.
// Всё — заливками, без рамок; активное — зелёным.

#include "MidiProcessor.h"
#include "MidiParams.h"
#include "ui/Theme.h"

namespace hud {
inline const juce::Colour green { 0xff4fe3a0 };
inline const juce::Colour ink { 0xff0a1020 };
inline const juce::Colour red { 0xffe0563f };   // как OFF у тумблера синтов
}

// ── скорость времени ─────────────────────────────────────────────────────────────────────────────────────────────────
class TimeStrip : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit TimeStrip (ThreeBodyMidiProcessor& p) : processor (p), param (p.getAPVTS().getParameter (mid::timeSpeed))
    {
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setTooltip ("Time speed. Drag; double-click: back to default");
        startTimerHz (30);
    }
    ~TimeStrip() override { stopTimer(); }

    void paint (juce::Graphics& g) override
    {
        if (param == nullptr) return;
        const float v = param->getValue();
        const float x0 = 58.0f, x1 = (float) getWidth() - 70.0f, cy = (float) getHeight() * 0.5f + 1.0f;
        const float hx = x0 + (x1 - x0) * v;
        const float a = hover || drag ? 1.0f : 0.72f;

        g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.24f));
        g.setColour (theme::dim.withAlpha (a));
        g.drawText ("TIME", 0, 0, 50, getHeight(), juce::Justification::centredRight);

        // шкала: тонкая линия с рисками; пройденная часть — светлее
        g.setColour (theme::accent.withAlpha (0.22f * a));
        g.fillRect (juce::Rectangle<float> (x0, cy - 0.5f, x1 - x0, 1.0f));
        juce::ColourGradient done (hud::green.withAlpha (0.15f * a), x0, cy, hud::green.withAlpha (0.95f * a), hx, cy, false);
        g.setGradientFill (done);
        g.fillRect (juce::Rectangle<float> (x0, cy - 1.0f, hx - x0, 2.0f));
        for (int k = 0; k <= 24; ++k)
        {
            const float x = x0 + (x1 - x0) * (float) k / 24.0f;
            const bool big = k % 6 == 0;
            g.setColour ((x <= hx ? hud::green : theme::accent).withAlpha ((big ? 0.7f : 0.35f) * a));
            g.fillRect (juce::Rectangle<float> (x - 0.5f, cy + 4.0f, 1.0f, big ? 5.0f : 3.0f));
        }
        // лёгкая анимация: искры бегут по пройденной части, тем быстрее, чем быстрее время
        for (int k = 0; k < 3; ++k)
        {
            const float t = std::fmod (phase + (float) k / 3.0f, 1.0f);
            const float x = x0 + (hx - x0) * t;
            const float fade = std::sin (t * juce::MathConstants<float>::pi);
            juce::ColourGradient spark (juce::Colours::white.withAlpha (0.75f * fade * a), x, cy, juce::Colours::white.withAlpha (0.0f), x - 16.0f, cy, false);
            g.setGradientFill (spark);
            g.fillRect (juce::Rectangle<float> (x - 16.0f, cy - 1.0f, 16.0f, 2.0f));
        }
        // ручка — ромб
        juce::Path d;
        const float r = drag ? 6.5f : hover ? 6.0f : 5.0f;
        d.addQuadrilateral (hx, cy - r, hx + r, cy, hx, cy + r, hx - r, cy);
        g.setColour (hud::green.withAlpha (0.25f));
        g.fillEllipse (hx - r * 2.2f, cy - r * 2.2f, r * 4.4f, r * 4.4f);
        g.setColour (juce::Colours::white);
        g.fillPath (d);

        g.setFont (theme::font (13.0f, theme::Weight::Bold, 0.04f));
        g.setColour (theme::text.withAlpha (0.6f + 0.4f * a));
        g.drawText (param->getCurrentValueAsText(), (int) x1 + 10, 0, 60, getHeight(),
                    juce::Justification::centredLeft);
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; }
    void mouseExit (const juce::MouseEvent&) override { hover = false; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (param == nullptr) return;
        drag = true;
        param->beginChangeGesture();
        setFrom (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (drag) setFrom (e); }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag && param != nullptr) param->endChangeGesture();
        drag = false;
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (param == nullptr) return;
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->getDefaultValue());
        param->endChangeGesture();
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (param == nullptr) return;
        param->beginChangeGesture();
        param->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, param->getValue() + w.deltaY * 0.08f));
        param->endChangeGesture();
    }

private:
    void setFrom (const juce::MouseEvent& e)
    {
        const float x0 = 58.0f, x1 = (float) getWidth() - 70.0f;
        param->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (e.position.x - x0) / juce::jmax (1.0f, x1 - x0)));
    }
    void timerCallback() override
    {
        const bool running = processor.getAPVTS().getRawParameterValue (mid::run)->load() > 0.5f;
        if (param != nullptr && running) phase = std::fmod (phase + 0.004f + 0.03f * param->getValue(), 1.0f);
        repaint();
    }

    ThreeBodyMidiProcessor& processor;
    juce::RangedAudioParameter* param = nullptr;
    float phase = 0.0f;
    bool hover = false, drag = false;
};

// ── play / pause, reset ──────────────────────────────────────────────────────────────────────────────────────────────
class Transport : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit Transport (ThreeBodyMidiProcessor& p) : processor (p), run (p.getAPVTS().getParameter (mid::run))
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        startTimerHz (30);
    }
    ~Transport() override { stopTimer(); }

    static constexpr int kW = 124, kH = 52;

    void paint (juce::Graphics& g) override
    {
        const bool running = run != nullptr && run->getValue() > 0.5f;
        const auto play = playArea(), reset = resetArea();
        const float breathe = 0.5f + 0.5f * std::sin ((float) (juce::Time::getMillisecondCounterHiRes() * 0.002));

        // play / pause: мягкий диск; на паузе — зелёный и слегка «дышит» (ждёт нажатия)
        {
            const auto c = play.getCentre();
            const float r = play.getWidth() * 0.5f;
            const auto base = running ? juce::Colour (0xff1a2748) : hud::green;
            if (! running)
            {
                juce::ColourGradient halo (hud::green.withAlpha (0.18f + 0.14f * breathe), c.x, c.y, hud::green.withAlpha (0.0f), c.x + r * 1.9f, c.y, true);
                g.setGradientFill (halo);
                g.fillEllipse (c.x - r * 1.9f, c.y - r * 1.9f, r * 3.8f, r * 3.8f);
            }
            juce::ColourGradient fill (base.brighter (hot == 0 ? 0.35f : 0.12f).withAlpha (running ? 0.85f : 0.95f), c.x, c.y - r,
                                       base.darker (0.35f).withAlpha (running ? 0.85f : 0.95f), c.x, c.y + r, false);
            g.setGradientFill (fill);
            g.fillEllipse (play);
            g.setColour (running ? theme::text : hud::ink);
            if (running)
            {
                g.fillRoundedRectangle (c.x - 6.5f, c.y - 7.0f, 4.5f, 14.0f, 1.5f);
                g.fillRoundedRectangle (c.x + 2.0f, c.y - 7.0f, 4.5f, 14.0f, 1.5f);
            }
            else
            {
                juce::Path tri;
                tri.addTriangle (c.x - 4.5f, c.y - 8.0f, c.x - 4.5f, c.y + 8.0f, c.x + 8.5f, c.y);
                g.fillPath (tri);
            }
        }
        // reset: малый диск со стрелкой по кругу
        {
            const auto c = reset.getCentre();
            const float r = reset.getWidth() * 0.5f;
            g.setColour (juce::Colour (0xff1a2748).brighter (hot == 1 ? 0.3f : 0.0f).withAlpha (0.8f));
            g.fillEllipse (reset);
            juce::Path arc;
            const float spin = spinLeft > 0 ? (1.0f - spinLeft) * juce::MathConstants<float>::twoPi : 0.0f; // оборот после нажатия
            arc.addCentredArc (c.x, c.y, r * 0.48f, r * 0.48f, -spin, 0.7f, 5.6f, true);
            g.setColour (theme::text.withAlpha (hot == 1 ? 1.0f : 0.8f));
            g.strokePath (arc, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            const float ax = c.x + r * 0.48f * std::sin (0.7f - spin), ay = c.y - r * 0.48f * std::cos (0.7f - spin);
            juce::Path head;
            head.addTriangle (ax - 3.6f, ay - 1.2f, ax + 2.4f, ay - 3.4f, ax + 1.2f, ay + 3.0f);
            g.fillPath (head);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        hot = playArea().contains (e.position) ? 0 : resetArea().contains (e.position) ? 1 : -1;
        setTooltip (hot == 1 ? "Restart the system: bodies back to the start, settings kept" : "");
    }
    void mouseExit (const juce::MouseEvent&) override { hot = -1; }
    bool hitTest (int x, int y) override
    {
        const juce::Point<float> p ((float) x, (float) y);
        return playArea().expanded (3.0f).contains (p) || resetArea().expanded (3.0f).contains (p);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (playArea().expanded (3.0f).contains (e.position) && run != nullptr)
        {
            run->beginChangeGesture();
            run->setValueNotifyingHost (run->getValue() > 0.5f ? 0.0f : 1.0f);
            run->endChangeGesture();
        }
        else if (resetArea().expanded (3.0f).contains (e.position))
        {
            processor.restartSystem();
            spinLeft = 1.0f;
        }
    }

private:
    juce::Rectangle<float> playArea() const { return { 30.0f, 4.0f, 44.0f, 44.0f }; }
    juce::Rectangle<float> resetArea() const { return { 86.0f, 11.0f, 30.0f, 30.0f }; }
    void timerCallback() override
    {
        // перерисовка — только когда есть что менять: кнопки стоят на месте почти всегда
        const bool spinning = spinLeft > 0;
        if (spinning) spinLeft = juce::jmax (0.0f, spinLeft - 0.06f);
        const float rv = run != nullptr ? run->getValue() : 0.0f;
        if (spinning || rv != lastRun || hot != lastHot) { lastRun = rv; lastHot = hot; repaint(); }
    }
    float lastRun = -1.0f; int lastHot = -2;

    ThreeBodyMidiProcessor& processor;
    juce::RangedAudioParameter* run = nullptr;
    int hot = -1;
    float spinLeft = 0.0f;
};

// ── значки вида справа сверху ────────────────────────────────────────────────────────────────────────────────────────
class ViewIcons : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    enum Icon { Rings = 0, Settings, SceneDev, StarDev, ResetAll, NumIcons };

    ViewIcons (ThreeBodyMidiProcessor& p, bool devIcons) : processor (p), dev (devIcons)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        startTimerHz (8);
    }
    ~ViewIcons() override { stopTimer(); }

    std::function<void()> onViewChanged;      // свойства вида поменялись — сцена перечитывает
    std::function<void (Icon)> onDev;          // открыть dev-окно

    static constexpr int kSize = 30, kGap = 8, kLabel = 170; // слева от значков — место под «click again…»
    static constexpr double kArmMs = 3000;                  // сколько ждёт второго клика «сбросить всё»
    int idealWidth() const { return kLabel + count() * (kSize + kGap) - kGap; }
    bool isArmed() const { return armedAt > 0; }

    void paint (juce::Graphics& g) override
    {
        auto view = processor.getViewState();
        for (int k = 0; k < count(); ++k)
        {
            const auto r = area (k);
            const auto c = r.getCentre();
            const Icon id = iconAt (k);
            const bool on = id == Rings ? (bool) view.getProperty ("rings", true) : false;
            const bool hot = k == hover;
            const bool armed = id == ResetAll && isArmed();
            const auto base = armed ? hud::red : on ? hud::green : juce::Colour (0xff1a2748);
            juce::ColourGradient fill (base.brighter (hot ? 0.3f : 0.0f).withAlpha (on ? 0.30f : 0.62f), c.x, r.getY(),
                                       base.darker (0.4f).withAlpha (on ? 0.16f : 0.62f), c.x, r.getBottom(), false);
            g.setGradientFill (fill);
            g.fillRoundedRectangle (r, 9.0f);
            const auto ink = on ? hud::green.interpolatedWith (juce::Colours::white, 0.45f) : theme::text.withAlpha (hot ? 0.95f : 0.6f);
            g.setColour (ink);
            const juce::PathStrokeType thin (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            switch (id)
            {
                case Rings: // кольца нот: вложенные окружности
                    for (float rr : { 3.0f, 6.5f, 10.0f }) g.drawEllipse (c.x - rr, c.y - rr, rr * 2, rr * 2, 1.2f);
                    break;
                case Settings: // общие настройки: шестерёнка
                {
                    juce::Path gear;
                    for (int q = 0; q < 8; ++q)
                    {
                        const float a = (float) q * juce::MathConstants<float>::pi / 4.0f;
                        gear.startNewSubPath (c.x + std::cos (a) * 6.5f, c.y + std::sin (a) * 6.5f);
                        gear.lineTo (c.x + std::cos (a) * 9.5f, c.y + std::sin (a) * 9.5f);
                    }
                    g.strokePath (gear, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                    g.drawEllipse (c.x - 6.0f, c.y - 6.0f, 12.0f, 12.0f, 1.6f);
                    g.drawEllipse (c.x - 2.2f, c.y - 2.2f, 4.4f, 4.4f, 1.2f);
                    break;
                }
                case SceneDev: // dev-окно сцены: три ползунка
                    for (int q = 0; q < 3; ++q)
                    {
                        const float y = c.y - 6.0f + (float) q * 6.0f, kx = c.x - 5.0f + (float) ((q * 7) % 11);
                        g.drawLine (c.x - 9.0f, y, c.x + 9.0f, y, 1.2f);
                        g.fillEllipse (kx - 2.3f, y - 2.3f, 4.6f, 4.6f);
                    }
                    break;
                case StarDev: // dev-окно звезды: солнце с лучами
                {
                    g.fillEllipse (c.x - 4.0f, c.y - 4.0f, 8.0f, 8.0f);
                    juce::Path rays;
                    for (int q = 0; q < 8; ++q)
                    {
                        const float a = (float) q * juce::MathConstants<float>::pi / 4.0f;
                        rays.startNewSubPath (c.x + std::cos (a) * 6.5f, c.y + std::sin (a) * 6.5f);
                        rays.lineTo (c.x + std::cos (a) * 10.0f, c.y + std::sin (a) * 10.0f);
                    }
                    g.strokePath (rays, thin);
                    break;
                }
                case ResetAll: // сбросить всё: стрелка по кругу вокруг трёх тел
                {
                    if (armed) g.setColour (juce::Colours::white);
                    juce::Path arc;
                    arc.addCentredArc (c.x, c.y, 9.5f, 9.5f, 0.0f, 0.6f, 5.5f, true);
                    g.strokePath (arc, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    const float ax = c.x + 9.5f * std::sin (0.6f), ay = c.y - 9.5f * std::cos (0.6f);
                    juce::Path head;
                    head.addTriangle (ax - 3.6f, ay - 1.2f, ax + 2.4f, ay - 3.4f, ax + 1.2f, ay + 3.0f);
                    g.fillPath (head);
                    for (int q = 0; q < 3; ++q)
                    {
                        const float a = (float) q * juce::MathConstants<float>::twoPi / 3.0f;
                        const float x = c.x + std::sin (a) * 3.6f, y = c.y - std::cos (a) * 3.6f;
                        g.fillEllipse (x - 1.6f, y - 1.6f, 3.2f, 3.2f);
                    }
                    if (armed)
                    {
                        g.setColour (hud::red.brighter (0.4f));
                        g.setFont (theme::font (12.0f, theme::Weight::Bold));
                        g.drawText ("click again to reset all", juce::Rectangle<float> (0.0f, 0.0f, (float) kLabel - 10.0f, (float) kSize),
                                    juce::Justification::centredRight);
                    }
                    break;
                }
                case NumIcons: break;
            }
        }
    }

    bool hitTest (int x, int y) override // подпись слева — не кнопка, клики по сцене проходят
    {
        for (int k = 0; k < count(); ++k) if (area (k).contains ((float) x, (float) y)) return true;
        return false;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        int h = -1;
        for (int k = 0; k < count(); ++k) if (area (k).contains (e.position)) h = k;
        if (h != hover)
        {
            hover = h;
            static const char* const tips[] { "Note rings and note names on the scene",
                                              "Settings: MIDI output, sound, mass & speed", "Scene look (dev)", "Star look (dev)",
                                              "Reset everything: scene, synths and settings as new (click twice)" };
            setTooltip (h >= 0 ? tips[(int) iconAt (h)] : "");
            repaint();
        }
    }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int k = 0; k < count(); ++k)
            if (area (k).contains (e.position)) { press (iconAt (k)); return; }
    }

private:
    int count() const { return dev ? 5 : 3; }
public:
    juce::Rectangle<int> iconBounds (Icon i) const
    {
        for (int k = 0; k < count(); ++k) if (iconAt (k) == i) return area (k).toNearestInt();
        return {};
    }
    // нажать значок — как кликом мышью (мышь и dev-проверки окна)
    void press (Icon i)
    {
        auto view = processor.getViewState();
        switch (i)
        {
            case Rings:   view.setProperty ("rings", ! (bool) view.getProperty ("rings", true), nullptr); break;
            case Settings: case SceneDev: case StarDev: if (onDev) onDev (i); return;
            case ResetAll:
                if (! isArmed()) { armedAt = juce::Time::getMillisecondCounterHiRes(); repaint(); return; }
                armedAt = 0;
                processor.resetAll();
                break;
            case NumIcons: return;
        }
        if (onViewChanged) onViewChanged();
        repaint();
    }
private:
    // «сбросить всё» — в самом углу, справа от dev-значков
    Icon iconAt (int k) const { return k == count() - 1 ? ResetAll : (Icon) k; }
    juce::Rectangle<float> area (int k) const { return { (float) (kLabel + k * (kSize + kGap)), 0.0f, (float) kSize, (float) kSize }; }
    void timerCallback() override
    {
        if (isArmed() && juce::Time::getMillisecondCounterHiRes() - armedAt > kArmMs) armedAt = 0; // не подтвердили — отбой
        repaint();
    }
    double armedAt = 0;

    ThreeBodyMidiProcessor& processor;
    bool dev = false;
    int hover = -1;
};

// ── общие настройки (окно по шестерёнке): то, что относится ко всей системе, а не к выбранному телу ──────────────────
class GlobalSettings : public juce::Component
{
public:
    GlobalSettings (ThreeBodyMidiProcessor& p, std::function<void()> onAdvancedChanged) : processor (p)
    {
        auto& s = p.getAPVTS();
        auto combo = [&] (juce::ComboBox& c, const char* id)
        {
            if (auto* ch = dynamic_cast<juce::AudioParameterChoice*> (s.getParameter (id))) c.addItemList (ch->choices, 1);
            combos.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (s, id, c));
            addAndMakeVisible (c);
        };
        auto slider = [&] (juce::Slider& sl, const char* id)
        {
            sl.setSliderStyle (juce::Slider::LinearHorizontal);
            sl.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
            sliders.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s, id, sl));
            addAndMakeVisible (sl);
        };
        combo (output, mid::outMode); rows.push_back ({ "MIDI output", &output });
#if THREEBODY_SOUND
        if (s.getParameter (mid::sound) != nullptr)
        {
            sound.setButtonText ("Built-in synths");
            soundAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (s, mid::sound, sound);
            addAndMakeVisible (sound);
            rows.push_back ({ "Sound", &sound });
            slider (volume, mid::soundVolume); rows.push_back ({ "Volume", &volume });
        }
#endif
        advanced.setButtonText ("Mass & speed (risky)");
        advanced.setToggleState ((bool) p.getViewState().getProperty ("advanced", false), juce::dontSendNotification);
        advanced.onClick = [this, onAdvancedChanged]
        {
            processor.getViewState().setProperty ("advanced", advanced.getToggleState(), nullptr);
            if (onAdvancedChanged) onAdvancedChanged();
        };
        addAndMakeVisible (advanced);
        rows.push_back ({ "Bodies", &advanced });
        setSize (330, 44 + 30 * (int) rows.size());
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (theme::text);
        g.setFont (theme::font (12.0f, theme::Weight::Bold, 0.2f));
        g.drawText ("SYSTEM SETTINGS", 14, 8, getWidth() - 28, 18, juce::Justification::centredLeft);
        g.setColour (theme::dim);
        g.setFont (theme::font (12.0f, theme::Weight::Medium));
        for (size_t i = 0; i < rows.size(); ++i)
            g.drawText (rows[i].first, 14, 36 + 30 * (int) i, 100, 22, juce::Justification::centredLeft);
    }
    void resized() override
    {
        for (size_t i = 0; i < rows.size(); ++i) rows[i].second->setBounds (116, 36 + 30 * (int) i, getWidth() - 130, 22);
    }

private:
    ThreeBodyMidiProcessor& processor;
    juce::ComboBox output;
    juce::Slider volume;
    juce::ToggleButton sound, advanced;
    std::vector<std::pair<juce::String, juce::Component*>> rows;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> combos;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliders;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> soundAtt;
};
