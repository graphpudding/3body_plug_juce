#pragma once

// 3Body MIDI: блок синта выделенного извлекателя — колонка у правого края окна, под значками вида, над нижней панелью
// (нижняя панель и транспорт при этом не двигаются).
// Слева — выбор синта (цветная квадратная иконка, по клику — список). Дальше десять крутилок; над каждой — дуга из
// пяти значков «от чего в полёте зависит эта ручка»: скорость, расстояние до носителя, повороты, положение
// слева-справа, фаза на орбите. Значков можно включить несколько; у привязанной ручки вокруг дуги значения появляется
// вторая дуга с бегущим огоньком.
// У инструментов Orbit всё настоящее: ручки, выключатели эффектов, привязки и тумблеры — параметры синта, а огонёк на
// внешней дуге показывает, куда полёт сейчас увёл ручку. У Space VA / Space Noise крутилки — макет (на звук не влияют).

#include "MidiProcessor.h"
#include "FieldWidgets.h"
#if THREEBODY_SOUND
 #include "SoundBank.h"
#endif
#include "ui/Theme.h"
#include <set>
#if THREEBODY_FILAMENT
 #include "Scene3DData.h"
#endif

class SynthCorner : public juce::Component, public juce::TooltipClient, private juce::Timer
{
public:
    explicit SynthCorner (ThreeBodyMidiProcessor& p) : processor (p)
    {
        setVisible (false);
        startTimerHz (30);
    }
    ~SynthCorner() override { stopTimer(); }

    static constexpr int kW = 236;
    void setFooterHeight (int h) { footerH = h; }
    // место колонки задаёт редактор; появляется и уходит она сама — выезжает справа и проявляется
    void setTarget (juce::Rectangle<int> r)
    {
        target = r;
        if (isVisible() && ! hiding && ! juce::Desktop::getInstance().getAnimator().isAnimating (this)) setBounds (r);
    } // нижняя часть колонки (на высоту нижней панели): тумблеры и график полёта
    std::function<void()> onShownChanged;  // блок появился / исчез — редактор переставляет панель и транспорт
    std::function<void()> onSynthChanged;  // выбран другой синт — панель перестраивает карточку
    void setSuppressed (bool s) { suppressed = s; refresh(); } // поверх открыто меню систем
    bool wanted() const { return want; }

    void paint (juce::Graphics& g) override
    {
        // подложка — как у нижней панели: тёмная плашка без рамки
        juce::ColourGradient fill (juce::Colour (0xff111930).withAlpha (0.90f), 0.0f, 0.0f, juce::Colour (0xff0a0f1f).withAlpha (0.94f), 0.0f, (float) getHeight(), false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 14.0f);

        // заголовок; справа — подсказка, к чему привязывает значок под курсором
        // слово SYNTH и за ним тумблер встроенного звука: ON — ползунок справа, зелёный; OFF — слева, красный.
        // Одно место и для включения, и для выключения
        g.setColour (theme::text.withAlpha (hoverSwitch ? 1.0f : 0.85f));
        g.setFont (theme::font (10.5f, theme::Weight::Bold, 0.22f));
        g.drawText ("SYNTH", 12, 9, 50, 16, juce::Justification::centredLeft);
        {
            const bool on = soundIsOn();
            const auto t = soundToggle();
            const float hov = hoverSwitch ? 1.0f : 0.85f;
            const auto red = juce::Colour (0xffe0563f);
            g.setColour (on ? green().withAlpha (0.9f * hov) : red.withAlpha (0.28f * hov + 0.1f));
            g.fillRoundedRectangle (t, t.getHeight() * 0.5f);
            if (! on) { g.setColour (red.withAlpha (hov)); g.drawRoundedRectangle (t.reduced (0.6f), t.getHeight() * 0.5f - 0.6f, 1.2f); }
            const float d = t.getHeight() - 4.0f;
            const juce::Rectangle<float> knob (on ? t.getRight() - 2.0f - d : t.getX() + 2.0f, t.getY() + 2.0f, d, d);
            g.setColour (on ? juce::Colour (0xff0a0f1f) : red.withAlpha (hov));
            g.fillEllipse (knob);
            g.setColour (on ? juce::Colour (0xff0a0f1f) : juce::Colours::white.withAlpha (0.9f * hov));
            g.setFont (theme::font (8.5f, theme::Weight::Bold, 0.1f));
            g.drawText (on ? "ON" : "OFF", on ? t.withTrimmedRight (d + 2.0f) : t.withTrimmedLeft (d + 2.0f), juce::Justification::centred, false);
        }
        {
            static const char* const names[] { "speed", "distance to carrier", "turns", "left-right position", "orbit phase" };
            g.setFont (theme::font (10.0f, theme::Weight::Medium, 0.04f));
            if (! soundIsOn() && hoverSource < 0)
            {
                // встроенный звук выключен — подсказка (не кнопка: переключает тумблер слева)
                g.setColour (theme::dim.withAlpha (0.75f));
                g.drawText ("synths off - MIDI out on", kHeadX, 9, getWidth() - kHeadX - 12, 16, juce::Justification::centredRight);
            }
            else if (fieldIds.size() > 1 && hoverSource < 0)
            {
                // тело летает в полях нескольких носителей. Обычно синт у него один на все поля; переключатель
                // PER FIELD даёт свой синт в поле каждого носителя — тогда здесь выбирается, чей показан
                g.setFont (theme::font (8.5f, theme::Weight::Bold, 0.06f));
                if (! perField)
                {
                    const auto r = perFieldPill();
                    g.setColour (juce::Colour (0xff18223f));
                    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
                    g.setColour (theme::text.withAlpha (0.5f));
                    g.drawText ("PER CARRIER", r, juce::Justification::centred, false);
                }
                else
                {
                    for (int q = 0; q < (int) fieldIds.size(); ++q)
                    {
                        const auto r = fieldChip (q);
                        const bool sel = fieldIds[(size_t) q] == field;
                        g.setColour (sel ? fieldCols[(size_t) q].withMultipliedSaturation (0.75f).withAlpha (0.95f) : juce::Colour (0xff18223f));
                        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
                        g.setColour (sel ? juce::Colour (0xff0a0f1f) : theme::text.withAlpha (0.6f));
                        g.drawText (fieldNames[q].toUpperCase(), r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
                    }
                    const auto off = perFieldOff(); // крестик: снова один синт на все поля
                    g.setColour (green().withAlpha (0.85f));
                    g.fillEllipse (off);
                    g.setColour (juce::Colour (0xff0a0f1f));
                    const float cx = off.getCentreX(), cy = off.getCentreY();
                    g.drawLine (cx - 2.6f, cy - 2.6f, cx + 2.6f, cy + 2.6f, 1.4f);
                    g.drawLine (cx - 2.6f, cy + 2.6f, cx + 2.6f, cy - 2.6f, 1.4f);
                }
            }
            else
            {
                g.setColour (hoverSource >= 0 ? green() : theme::dim.withAlpha (0.7f));
                g.drawText (hoverSource >= 0 ? juce::String ("follows ") + names[hoverSource] : juce::String ("icons: follow the flight"),
                            kHeadX, 9, getWidth() - kHeadX - 12, 16, juce::Justification::centredRight);
            }
        }

        // выбор синта: иконка и название в строку
        {
            const auto pk = pickArea();
            g.setColour (juce::Colour (pickHover ? 0xff26365f : 0xff161f3c).withAlpha (0.9f));
            g.fillRoundedRectangle (pk, 12.0f);
            // свёрнут выбор — на плашке заставка звука (её видно всегда); открыт — только название: заставка ниже
            if (tileKey != synth * 1000 + currentIndex())
            {
                tileKey = synth * 1000 + currentIndex();
                Entry en; en.type = synth; en.index = currentIndex();
                tileCover = coverOf (en);
            }
            const float coverA = tileCover.isValid() ? 1.0f - browseT : 0.0f;
            float tx = pk.getX() + 14.0f;
            if (coverA > 0.01f)
            {
                juce::Graphics::ScopedSaveState ss (g);
                juce::Path clip; clip.addRoundedRectangle (pk, 12.0f);
                g.reduceClipRegion (clip);
                g.setOpacity (coverA);
                g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                g.drawImage (tileCover, pk, juce::RectanglePlacement::fillDestination);
                // слева темнее — под название
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xff070b18).withAlpha (0.86f * coverA), pk.getX(), 0.0f,
                                                          juce::Colour (0xff070b18).withAlpha ((pickHover ? 0.05f : 0.22f) * coverA), pk.getRight(), 0.0f, false));
                g.fillRect (pk);
            }
            else if (! tileCover.isValid())
            {
                const float sz = pk.getHeight() - 14.0f;
                const juce::Rectangle<float> icon (pk.getX() + 8.0f, pk.getY() + 7.0f, sz, sz);
                SynthMock::drawSynthIcon (g, icon, synth, family);
                tx = icon.getRight() + 12.0f;
            }
            g.setColour (theme::text);
            g.setFont (theme::font (13.5f, theme::Weight::Bold, 0.02f));
            g.drawText (instrument.isNotEmpty() ? instrument : juce::String (SynthMock::synthName (synth)), juce::Rectangle<float> (tx, pk.getY() + 9.0f, pk.getRight() - tx - 30.0f, 18.0f), juce::Justification::centredLeft, true);
            g.setColour (coverA > 0.5f ? theme::text.withAlpha (0.75f) : theme::dim);
            g.setFont (theme::font (9.5f, theme::Weight::Medium, 0.1f));
            g.drawText (familyLabel + juce::String::fromUTF8 (" \xc2\xb7 ") + bodyName.toUpperCase(), juce::Rectangle<float> (tx, pk.getY() + 28.0f, pk.getRight() - tx - 30.0f, 12.0f), juce::Justification::centredLeft, true);
            juce::Path ch;
            const float cx = pk.getRight() - 16.0f, cy = pk.getCentreY();
            const float up = browsing ? -1.0f : 1.0f; // открыт выбор — стрелка вверх
            ch.startNewSubPath (cx - 4.0f, cy - 2.0f * up); ch.lineTo (cx, cy + 2.0f * up); ch.lineTo (cx + 4.0f, cy - 2.0f * up);
            g.setColour (theme::text.withAlpha (pickHover ? 1.0f : 0.55f));
            g.strokePath (ch, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        if (browseT < 0.995f)
        {
        const FadeScope knobsFade (g, 1.0f - browseT, 0.0f);
        if (! spaceSel) paintSteppers (g);
        static const char* const mockNames[] { "REVERB", "DELAY", "TREMOLO", "MOVEMENT", "DRIVE", "CHORUS", "ATTACK", "RELEASE", "CUTOFF", "WIDTH" };
        static const char* const orbitNames[] { "REVERB", "DELAY", "RHYTHM", "MORPH", "DRIVE", "CHORUS", "ATTACK", "RELEASE", "CUTOFF", "WIDTH" };
        const char* const* names = orbitMode() ? orbitNames : mockNames;
        const float t = (float) (juce::Time::getMillisecondCounterHiRes() * 0.001);
        for (int k = 0; k < kKnobs; ++k)
        {
            const auto c = knobCentre (k);
            // появление: ручки всплывают по очереди, сверху вниз
            const float ap = juce::jlimit (0.0f, 1.0f, (shownFor - 0.10f - 0.035f * (float) k) / 0.26f), ae = ap * ap * (3.0f - 2.0f * ap);
            const FadeScope fade (g, ae, 10.0f);
            const float R = kR, a0 = -2.36f, a1 = 2.36f, v = knobValue (k);
            const bool hasLed = k < 6, on = ! hasLed || knobOn (k);
            const auto arcCol = (on ? tint : theme::dim).withMultipliedSaturation (0.8f);
            const unsigned links = knobLinks (k);

            // значки привязок — дугой над ручкой
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
            {
                const auto p = sourcePos (k, sIdx);
                const bool sel = (links >> sIdx) & 1u, hot = hoverKnob == k && hoverSource == sIdx;
                if (sel)
                {
                    g.setColour (green().withAlpha (0.20f));
                    g.fillEllipse (p.x - 9.0f, p.y - 9.0f, 18.0f, 18.0f);
                }
                else if (hot)
                {
                    g.setColour (juce::Colour (0xff2a3b68));
                    g.fillEllipse (p.x - 9.0f, p.y - 9.0f, 18.0f, 18.0f);
                }
                drawSource (g, sIdx, p, sel ? green() : theme::dim.withAlpha (hot ? 1.0f : on ? 0.55f : 0.3f));
            }

            // ручка: корпус, дуга значения, указатель
            juce::ColourGradient knobFill (juce::Colour (0xff2c3963), c.x, c.y - R, juce::Colour (0xff10172c), c.x, c.y + R, false);
            g.setGradientFill (knobFill);
            g.fillEllipse (c.x - R + 5.0f, c.y - R + 5.0f, (R - 5.0f) * 2, (R - 5.0f) * 2);
            juce::Path track, val;
            track.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a1, true);
            val.addCentredArc (c.x, c.y, R, R, 0.0f, a0, a0 + (a1 - a0) * v, true);
            const juce::PathStrokeType pen (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour (juce::Colour (0xff25304f));
            g.strokePath (track, pen);
            g.setColour (arcCol.withAlpha (on ? 0.95f : 0.5f));
            g.strokePath (val, pen);
            const float a = a0 + (a1 - a0) * v;
            g.setColour (theme::text.withAlpha (on ? 0.95f : 0.5f));
            g.drawLine (c.x + std::sin (a) * (R * 0.25f), c.y - std::cos (a) * (R * 0.25f), c.x + std::sin (a) * (R * 0.6f), c.y - std::cos (a) * (R * 0.6f), 1.8f);

            // привязана к полёту: внешняя дуга — диапазон, по ней бегает огонёк
            if (links != 0 && on)
            {
                const float span = ! orbitMode() ? 0.18f : k == 3 ? 0.5f : 0.3f; // у Orbit — настоящий размах привязки
                const float lo = juce::jmax (0.0f, v - span), hi = juce::jmin (1.0f, v + span);
                juce::Path range;
                range.addCentredArc (c.x, c.y, R + 4.5f, R + 4.5f, 0.0f, a0 + (a1 - a0) * lo, a0 + (a1 - a0) * hi, true);
                g.setColour (green().withAlpha (0.8f));
                g.strokePath (range, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                const float w = 0.5f + 0.5f * std::sin (t * (1.1f + 0.23f * (float) k) + (float) k);
                const float am = a0 + (a1 - a0) * (orbitMode() ? juce::jlimit (lo, hi, shownValue (k)) : lo + (hi - lo) * w);
                const juce::Point<float> d (c.x + std::sin (am) * (R + 4.5f), c.y - std::cos (am) * (R + 4.5f));
                g.setColour (juce::Colours::white);
                g.fillEllipse (d.x - 2.2f, d.y - 2.2f, 4.4f, 4.4f);
            }

            // название; у эффектов перед ним — точка-выключатель (клик по названию)
            const auto label = ledOf (k);
            g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.14f));
            const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), names[k]);
            const float lx = label.getCentreX() - (tw + (hasLed ? 10.0f : 0.0f)) * 0.5f;
            if (hasLed)
            {
                g.setColour (on ? green() : juce::Colour (0xff34406a));
                g.fillEllipse (lx, label.getCentreY() - 2.5f, 5.0f, 5.0f);
            }
            g.setColour (theme::text.withAlpha (on ? 0.8f : 0.4f));
            g.drawText (names[k], juce::Rectangle<float> (lx + (hasLed ? 10.0f : 0.0f), label.getY(), tw + 4.0f, label.getHeight()), juce::Justification::centredLeft, false);
        }

        }
        if (browseT > 0.005f)
        {
            const FadeScope browserFade (g, browseT, 8.0f);
            paintBrowser (g);
        }

        // ── низ колонки: три тумблера (макет) и живой график полёта тела ──
        static const char* const toggles[] { "MONO", "GLIDE", "SYNC" };
        for (int q = 0; q < kToggles; ++q)
        {
            const auto r = toggleArea (q);
            const bool on = toggleOn (q);
            if (on)
            {
                juce::ColourGradient tf (juce::Colour (0xff38e0a8).withAlpha (0.50f), r.getX(), r.getY(), juce::Colour (0xff0f7f86).withAlpha (0.34f), r.getRight(), r.getBottom(), false);
                g.setGradientFill (tf);
            }
            else g.setColour (juce::Colour (hoverToggle == q ? 0xff2a3b68 : 0xff18223f));
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (on ? green().interpolatedWith (juce::Colours::white, 0.8f) : theme::text.withAlpha (0.6f));
            g.setFont (theme::font (9.5f, theme::Weight::Bold, 0.16f));
            g.drawText (toggles[q], r, juce::Justification::centred, false);
        }
        if (volParam != nullptr)
        {
            const auto a = volumeArea(), t = volumeTrack();
            const float v = volParam->getValue();
            g.setColour (juce::Colour (0xff161f3c).withAlpha (0.9f));
            g.fillRoundedRectangle (a, 9.0f);
            g.setColour (theme::text.withAlpha (0.6f));
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.14f));
            g.drawText ("VOLUME", a.withTrimmedLeft (9.0f), juce::Justification::centredLeft, false);
            g.setColour (juce::Colour (0xff25304f));
            g.fillRoundedRectangle (t, 1.5f);
            g.setColour (green().withAlpha (0.9f));
            g.fillRoundedRectangle (t.withWidth (t.getWidth() * v), 1.5f);
            g.setColour (theme::text);
            g.fillEllipse (t.getX() + t.getWidth() * v - 4.5f, t.getCentreY() - 4.5f, 9.0f, 9.0f);
            g.setColour (green());
            g.setFont (theme::font (10.0f, theme::Weight::Bold, 0.0f));
            const float db = volParam->convertFrom0to1 (v);
            g.drawText ((db > 0.05f ? "+" : "") + juce::String (db, 1) + " dB", a.withTrimmedRight (7.0f), juce::Justification::centredRight, false);
        }
        {
            // расстояние до центра сцены (зелёная линия) и скорость (синяя) за последние секунды — то, за чем
            // «следят» привязанные ручки
            const auto sc = scopeArea();
            juce::ColourGradient back (juce::Colour (0xff101a34), sc.getX(), sc.getY(), juce::Colour (0xff070b18), sc.getX(), sc.getBottom(), false);
            g.setGradientFill (back);
            g.fillRoundedRectangle (sc, 8.0f);
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.18f));
            g.setColour (theme::dim.withAlpha (0.8f));
            g.drawText ("FLIGHT", sc.reduced (8.0f, 5.0f).withHeight (10.0f), juce::Justification::centredLeft, false);
            g.setColour (green().withAlpha (0.9f));
            g.drawText ("distance", sc.reduced (8.0f, 5.0f).withHeight (10.0f).withTrimmedLeft (58.0f), juce::Justification::centredLeft, false);
            g.setColour (theme::accent.withAlpha (0.9f));
            g.drawText ("speed", sc.reduced (8.0f, 5.0f).withHeight (10.0f), juce::Justification::centredRight, false);
            const auto plot = sc.reduced (8.0f, 6.0f).withTrimmedTop (14.0f);
            for (int q = 1; q < 4; ++q)
            {
                g.setColour (theme::accent.withAlpha (0.10f));
                g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getY() + plot.getHeight() * (float) q / 4.0f, plot.getWidth(), 1.0f));
            }
            auto trace = [&] (const std::array<float, kHist>& h, juce::Colour col, float width)
            {
                float mx = 1e-6f;
                for (float v : h) mx = juce::jmax (mx, v);
                juce::Path pth;
                for (int q = 0; q < kHist; ++q)
                {
                    const float v = h[(size_t) ((histPos + q) % kHist)] / mx;
                    const float x = plot.getX() + plot.getWidth() * (float) q / (float) (kHist - 1), y = plot.getBottom() - v * plot.getHeight() * 0.94f;
                    if (q == 0) pth.startNewSubPath (x, y); else pth.lineTo (x, y);
                }
                g.setColour (col.withAlpha (0.16f));
                g.strokePath (pth, juce::PathStrokeType (width + 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (col);
                g.strokePath (pth, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            trace (histSpeed, theme::accent.withAlpha (0.85f), 1.0f);
            trace (histDist, green(), 1.4f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool ph = pickArea().contains (e.position);
        int hk = -1, hs = -1;
        for (int k = 0; k < kKnobs && hk < 0; ++k)
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
                if (sourcePos (k, sIdx).getDistanceFrom (e.position) < 9.5f) { hk = k; hs = sIdx; break; }
        const bool hs0 = soundSwitch().contains (e.position);
        if (hs0 != hoverSwitch) { hoverSwitch = hs0; repaint(); }
        bool hand = ph || hk >= 0 || hs0;
        for (int k = 0; k < kKnobs; ++k) hand = hand || (k < 6 && ledOf (k).contains (e.position));
        int ht = -1;
        for (int q = 0; q < kToggles; ++q) if (toggleArea (q).contains (e.position)) ht = q;
        hand = hand || ht >= 0;
        if (browsing) { hk = hs = -1; hand = ph || hs0 || ht >= 0 || browserArea().contains (e.position); }
        else for (int q = 0; q < 4; ++q) hand = hand || stepButton (q).expanded (3.0f).contains (e.position);
        pickHover = ph; hoverKnob = hk; hoverSource = hs; hoverToggle = ht;
        setMouseCursor (hand ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { pickHover = false; hoverSwitch = false; hoverKnob = hoverSource = hoverToggle = -1; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = -1; volDrag = false;
        if (soundSwitch().contains (e.position))
        {
            // жестом (begin/end): Ableton правку параметра от плагина без жеста не принимает — тумблер «не реагировал»
            if (auto* p = processor.getAPVTS().getParameter (mid::sound))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (soundIsOn() ? 0.0f : 1.0f);
                p->endChangeGesture();
            }
            repaint();
            return;
        }
        if (soundIsOn() && fieldIds.size() > 1)
        {
            auto view = processor.getViewState();
            const juce::Identifier key ("synthPerField" + juce::String (body));
            bool hit = false;
            if (! perField && perFieldPill().expanded (2.0f, 3.0f).contains (e.position)) { view.setProperty (key, true, nullptr); hit = true; }
            else if (perField && perFieldOff().expanded (3.0f).contains (e.position))
            {
                view.setProperty (key, false, nullptr); // снова один синт: показанный — во все поля
                processor.clearCarrierTranspose (body);
                perField = false;
                syncSpace();
                hit = true;
            }
            else if (perField)
                for (int q = 0; q < (int) fieldIds.size(); ++q)
                    if (fieldChip (q).expanded (1.0f, 3.0f).contains (e.position))
                    {
                        view.setProperty (juce::Identifier ("soundField" + juce::String (body)), fieldIds[(size_t) q], nullptr);
                        hit = true;
                    }
            if (hit)
            {
                browsing = false;
                refresh();
                if (onSynthChanged) onSynthChanged();
                return;
            }
        }
        if (pickArea().contains (e.position)) { if (browsing) closeBrowser(); else openBrowser(); return; }
        if (browsing && browserArea().contains (e.position)) { browserDown (e.position); return; }
        if (! browsing && ! spaceSel)
            for (int q = 0; q < 4; ++q)
                if (stepButton (q).expanded (3.0f).contains (e.position))
                {
                    static const int steps[4] { -12, 12, -1, 1 };
                    const int car = perField ? field : -1; // per carrier — октавы и полутона у каждого носителя свои
                    processor.setBodyTranspose (body, processor.bodyTranspose (body, car) + steps[q], car);
                    return;
                }
        for (int q = 0; q < kToggles; ++q) if (toggleArea (q).contains (e.position)) { flipToggle (q); return; }
        if (volParam != nullptr && volumeArea().contains (e.position)) { volDrag = true; volumeTo (e.position.x); return; }
        if (browsing) return;
        for (int k = 0; k < kKnobs; ++k)
        {
            for (int sIdx = 0; sIdx < kSources; ++sIdx)
                if (sourcePos (k, sIdx).getDistanceFrom (e.position) < 9.5f) { flipLink (k, sIdx); return; }
            if (k < 6 && ledOf (k).contains (e.position)) { flipOn (k); return; }
            if (knobCentre (k).getDistanceFrom (e.position) < kR + 6.0f) { drag = k; start = knobValue (k); return; }
        }
    }
    void mouseUp (const juce::MouseEvent& e) override { volDrag = false; if (browsing) browserUp (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (! browsing || ! browserArea().contains (e.position) || shown.empty()) return;
        wheelAcc -= w.deltaY * 7.0f;
        const int n = (int) wheelAcc;
        if (n == 0) return;
        wheelAcc -= (float) n;
        drumTarget = juce::jlimit (0.0f, (float) shown.size() - 1.0f, std::round (drumTarget) + (float) n);
        armed = true;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (volDrag) { volumeTo (e.position.x); return; }
        if (browsing) { browserDrag (e); return; }
        if (drag >= 0) setKnobValue (drag, juce::jlimit (0.0f, 1.0f, start - (float) e.getDistanceFromDragStartY() / 120.0f));
    }

private:
    static constexpr int kKnobs = 10, kSources = 5, kToggles = 3, kHist = 160;
    static constexpr float kR = 18.0f;
    static juce::Colour green() { return juce::Colour (0xff4fe3a0); }

    struct State
    {
        std::array<float, kKnobs> value { 0.35f, 0.25f, 0.0f, 0.5f, 0.15f, 0.3f, 0.1f, 0.45f, 0.7f, 0.6f };
        std::array<bool, kKnobs> on { true, true, false, true, false, true, true, true, true, true };
        std::array<unsigned, kKnobs> links { 0u, 2u, 0u, 1u, 0u, 0u, 0u, 0u, 5u, 8u }; // биты — источники
        std::array<bool, 3> toggle { false, true, false };
    };
    static State& st() { static State s; return s; }

    // ── откуда берутся ручки: у Orbit — параметры синта этой пары, у остальных — макет ──
    bool orbitMode() const { return synth == 2 && refs.ok; }
    struct Refs
    {
        std::array<juce::RangedAudioParameter*, kKnobs> k {}, l {};
        std::array<juce::RangedAudioParameter*, 6> on {};
        std::array<juce::RangedAudioParameter*, kToggles> tog {};
        bool ok = false;
    };
    static float plain (juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }
    static void put (juce::RangedAudioParameter* p, float v) { p->setValueNotifyingHost (p->convertTo0to1 (v)); }
    float knobValue (int k) const { return orbitMode() ? plain (refs.k[(size_t) k]) : st().value[(size_t) k]; }
    void setKnobValue (int k, float v) { spaceDirty = true; if (orbitMode()) put (refs.k[(size_t) k], v); else st().value[(size_t) k] = v; }
    bool knobOn (int k) const { return orbitMode() ? plain (refs.on[(size_t) k]) > 0.5f : st().on[(size_t) k]; }
    void flipOn (int k) { spaceDirty = true; if (orbitMode()) put (refs.on[(size_t) k], knobOn (k) ? 0.0f : 1.0f); else st().on[(size_t) k] = ! st().on[(size_t) k]; }
    unsigned knobLinks (int k) const { return orbitMode() ? (unsigned) juce::roundToInt (plain (refs.l[(size_t) k])) : st().links[(size_t) k]; }
    void flipLink (int k, int s) { spaceDirty = true; if (orbitMode()) put (refs.l[(size_t) k], (float) (knobLinks (k) ^ (1u << s))); else st().links[(size_t) k] ^= 1u << s; }
    bool toggleOn (int q) const { return orbitMode() ? plain (refs.tog[(size_t) q]) > 0.5f : st().toggle[(size_t) q]; }
    void flipToggle (int q) { spaceDirty = true; if (orbitMode()) put (refs.tog[(size_t) q], toggleOn (q) ? 0.0f : 1.0f); else st().toggle[(size_t) q] = ! st().toggle[(size_t) q]; }
    float shownValue (int k) const
    {
#if THREEBODY_SOUND
        return processor.soundBank().orbitShown (body, field, k);
#else
        return knobValue (k);
#endif
    }

    juce::String getTooltip() override
    {
        return hoverSwitch ? juce::String ("Built-in synths on/off - MIDI out keeps working") : juce::String();
    }
    bool soundIsOn() const { auto* p = processor.getAPVTS().getRawParameterValue (mid::sound); return p == nullptr || p->load() > 0.5f; }
    juce::Rectangle<float> soundSwitch() const { return { 8.0f, 7.0f, 92.0f, 20.0f }; } // слово SYNTH + тумблер: клик — вкл/выкл
    bool hoverSwitch = false;
    juce::Rectangle<float> soundToggle() const { return { 58.0f, 9.5f, 38.0f, 15.0f }; } // тумблер звука — за словом SYNTH
    static constexpr int kHeadX = 104;                                                    // правее тумблера — подсказки и выбор поля
    juce::Rectangle<float> perFieldPill() const { return { (float) getWidth() - 90.0f, 9.0f, 78.0f, 16.0f }; }
    juce::Rectangle<float> perFieldOff() const { return { (float) getWidth() - 26.0f, 10.0f, 14.0f, 14.0f }; }
    juce::Rectangle<float> fieldChip (int q) const // выбор поля — в строке заголовка, справа от слова SYNTH
    {
        const float x0 = (float) kHeadX, x1 = (float) getWidth() - 30.0f, n = (float) juce::jmax (1, (int) fieldIds.size());
        const float w = juce::jmin (74.0f, (x1 - x0 - 3.0f * (n - 1.0f)) / n), start = x1 - n * w - 3.0f * (n - 1.0f);
        return { start + (float) q * (w + 3.0f), 9.0f, w, 16.0f };
    }
    juce::Rectangle<float> pickArea() const { return { 10.0f, 32.0f, (float) getWidth() - 20.0f, 54.0f }; }
    juce::Point<float> knobCentre (int k) const // две колонки по пять
    {
        const float top = 116.0f, w = ((float) getWidth() - 16.0f) / 2.0f, h = ((float) (getHeight() - footerH) - top - 4.0f) / 5.0f;
        return { 8.0f + ((float) (k % 2) + 0.5f) * w, top + (float) (k / 2) * h + juce::jmin (46.0f, h * 0.56f) };
    }
    juce::Point<float> sourcePos (int k, int sIdx) const
    {
        const auto c = knobCentre (k);
        const float a = ((float) sIdx - 2.0f) * 0.54f; // веер над ручкой
        return { c.x + std::sin (a) * (kR + 17.0f), c.y - std::cos (a) * (kR + 17.0f) };
    }
    juce::Rectangle<float> toggleArea (int q) const
    {
        const float y = (float) (getHeight() - footerH) + 8.0f, w = ((float) getWidth() - 20.0f - 12.0f) / 3.0f;
        return { 10.0f + (float) q * (w + 6.0f), y, w, 20.0f };
    }
    juce::Rectangle<float> scopeArea() const
    {
        const float y = (float) (getHeight() - footerH) + 60.0f;
        return { 10.0f, y, (float) getWidth() - 20.0f, juce::jmax (24.0f, (float) getHeight() - y - 10.0f) };
    }
    // громкость показанного синта: строка между тумблерами и графиком полёта
    juce::Rectangle<float> volumeArea() const { return { 10.0f, (float) (getHeight() - footerH) + 34.0f, (float) getWidth() - 20.0f, 20.0f }; }
    juce::Rectangle<float> volumeTrack() const { const auto a = volumeArea(); return { a.getX() + 62.0f, a.getCentreY() - 1.5f, a.getWidth() - 62.0f - 50.0f, 3.0f }; }
    void volumeTo (float x)
    {
        if (volParam == nullptr) return;
        const auto t = volumeTrack();
        volParam->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (x - t.getX()) / t.getWidth()));
        spaceDirty = true;
    }
    juce::Rectangle<float> ledOf (int k) const // строка названия (у эффектов — с точкой-выключателем)
    {
        const auto c = knobCentre (k);
        return { c.x - 48.0f, c.y + kR + 5.0f, 96.0f, 12.0f };
    }


    // ══════════ выбор инструмента: разделы, заставка, барабан, любимые ══════════
    static constexpr int kCats = 8, kFav = 7; // пэды, бас, ритм, клавишные, секвенции, шумы, эффекты, любимые
    struct Entry { int type = 0, index = 0, cat = 0; juce::String name; };
    static juce::String keyOf (const Entry& e) { return juce::String (e.type) + ":" + juce::String (e.index); }
    static juce::Colour catColour (int c)
    {
        static const juce::uint32 cols[kCats] { 0xffc77dff, 0xffff9a4a, 0xffd8e04a, 0xff4ad0ff, 0xffff7ab8, 0xff3fd9c4, 0xffff6a5a, 0xffff5d7a };
        return juce::Colour (cols[juce::jlimit (0, kCats - 1, c)]);
    }
    static juce::File favFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ThreeBody MIDI").getChildFile ("favorites.txt");
    }
    void loadFavs()
    {
        favs.clear();
        juce::StringArray lines;
        lines.addLines (favFile().loadFileAsString());
        for (const auto& l : lines) if (l.trim().isNotEmpty()) favs.insert (l.trim());
    }
    void saveFavs() const
    {
        juce::StringArray lines;
        for (const auto& k : favs) lines.add (k);
        const auto f = favFile();
        f.getParentDirectory().createDirectory();
        f.replaceWithText (lines.joinIntoString ("\n"));
    }
    int currentIndex() const
    {
#if THREEBODY_SOUND
        return processor.soundBank().presetOf (body, field, synth);
#else
        return 0;
#endif
    }
    void buildEntries()
    {
        entries.clear();
#if THREEBODY_SOUND
        auto& bank = processor.soundBank();
        static const int orbitCat[6] { 0, 1, 2, 3, 4, 6 };
        for (int i = 0; i < bank.numPresets (SoundBank::Orbit); ++i)
            entries.push_back ({ SoundBank::Orbit, i, orbitCat[juce::jlimit (0, 5, bank.presetFamily (SoundBank::Orbit, i))], bank.presetName (SoundBank::Orbit, i) });
        static const int vaCat[8] { -1, 0, 0, 1, 3, 3, 3, 3 }; // Space VA: пэды, бас, остальное — клавишные
        for (int i = 1; i < bank.numPresets (SoundBank::VA); ++i)
            entries.push_back ({ SoundBank::VA, i, i < 8 ? vaCat[i] : 3, bank.presetName (SoundBank::VA, i) + " VA" });
        for (int i = 1; i < bank.numPresets (SoundBank::Noise); ++i)
            entries.push_back ({ SoundBank::Noise, i, 5, bank.presetName (SoundBank::Noise, i) });
#endif
    }
    void setTab (int t)
    {
        tab = juce::jlimit (0, kCats - 1, t);
        shown.clear();
        int cur = -1;
        for (int i = 0; i < (int) entries.size(); ++i)
        {
            const auto& en = entries[(size_t) i];
            if (tab == kFav ? favs.count (keyOf (en)) == 0 : en.cat != tab) continue;
            if (! catAllowed (en.cat)) continue;
            if (en.type == synth && en.index == currentIndex()) cur = (int) shown.size();
            shown.push_back (i);
        }
        drumPos = drumTarget = (float) juce::jmax (0, cur);
        armed = false; // раздел сменили — звук не трогаем, пока барабан не тронут
        artFor = -1;
    }
    void openBrowser()
    {
        if (entries.empty()) { buildEntries(); loadFavs(); }
        int t = 0;
        for (const auto& en : entries) if (en.type == synth && en.index == currentIndex()) t = en.cat;
        if (! catAllowed (t)) t = 0;
        browsing = true;
        setTab (t);
    }
    void closeBrowser() { browsing = false; drumDrag = sliderDrag = false; }
    // Space: какие разделы годятся для фона (пэды, шумы, эффекты) — щипки, басы и ритм туда не ставим
    bool catAllowed (int c) const { return ! spaceSel || c == 0 || c == 5 || c == 6 || c == kFav; }
    // Space: синт первого извлекателя — всем остальным (он общий на систему)
    // Синт тела один: что выбрано и накручено — звучит у него в поле любого носителя. В движке синт свой у каждой
    // пары «тело + поле», поэтому после правки показанный раздаётся остальным полям этого тела.
    void syncSpace()
    {
#if THREEBODY_SOUND
        const auto& sys = processor.getBaseSystem();
        if (spaceSel)
        {
            for (int i = 0; i < sys.count; ++i)
                if (i != body && sys[i].role == tb::Role::Extractor)
                    processor.soundBank().copyPair (body, SoundBank::kSpaceField, i, SoundBank::kSpaceField);
        }
        else if (! perField)
            for (int c = 0; c < sys.count; ++c)
                if (c != field && c != body && sys[c].role == tb::Role::Carrier)
                    processor.soundBank().copyPair (body, field, body, c);
#endif
    }
    void applyEntry (const Entry& en)
    {
        spaceDirty = true;
#if THREEBODY_SOUND
        auto& bank = processor.soundBank();
        bank.applyPreset (body, field, en.type, en.index);
        bank.setType (body, field, en.type);
#endif
        refresh();
        if (onSynthChanged) onSynthChanged();
    }

    juce::Rectangle<float> browserArea() const { return { 10.0f, 92.0f, (float) getWidth() - 20.0f, (float) (getHeight() - footerH) - 96.0f }; }
    juce::Rectangle<float> tabArea (int c) const
    {
        const auto a = browserArea();
        const float w = (a.getWidth() - 9.0f) / 4.0f;
        return { a.getX() + (float) (c % 4) * (w + 3.0f), a.getY() + (float) (c / 4) * 23.0f, w, 20.0f };
    }
    juce::Rectangle<float> artArea() const { const auto a = browserArea(); return { a.getX(), a.getY() + 50.0f, a.getWidth(), 92.0f }; }
    juce::Rectangle<float> heartArea() const { const auto a = artArea(); return { a.getRight() - 30.0f, a.getY() + 6.0f, 24.0f, 24.0f }; }
    juce::Rectangle<float> drumArea() const { const auto a = browserArea(); return { a.getX(), a.getY() + 148.0f, a.getWidth() - 16.0f, juce::jmax (60.0f, a.getHeight() - 150.0f) }; }
    juce::Rectangle<float> sliderArea() const { const auto d = drumArea(); return { d.getRight() + 3.0f, d.getY() + 8.0f, 13.0f, d.getHeight() - 16.0f }; }
    static constexpr float kTheta = 0.36f;
    float drumRadius() const { return drumArea().getHeight() * 0.5f - 6.0f; }

    static juce::Path heartPath (juce::Rectangle<float> r)
    {
        juce::Path p;
        const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
        p.startNewSubPath (x + w * 0.5f, y + h * 0.92f);
        p.cubicTo (x - w * 0.12f, y + h * 0.5f, x + w * 0.12f, y - h * 0.05f, x + w * 0.5f, y + h * 0.28f);
        p.cubicTo (x + w * 0.88f, y - h * 0.05f, x + w * 1.12f, y + h * 0.5f, x + w * 0.5f, y + h * 0.92f);
        p.closeSubPath();
        return p;
    }

    // заставка инструмента: цвет раздела со своим оттенком и рисунок по характеру звука — у каждого свой
    static void drawArt (juce::Graphics& g, juce::Rectangle<float> r, const Entry& en)
    {
        juce::Random rnd ((juce::int64) (en.type * 100003 + en.index * 7919 + 17));
        const auto base = catColour (en.cat).withRotatedHue ((rnd.nextFloat() - 0.5f) * 0.12f);
        const auto c1 = base.withMultipliedBrightness (0.85f), c2 = base.withRotatedHue (0.08f + 0.1f * rnd.nextFloat()).withMultipliedBrightness (0.22f);
        juce::Graphics::ScopedSaveState ss (g);
        juce::Path clip; clip.addRoundedRectangle (r, 12.0f);
        g.reduceClipRegion (clip);
        g.setGradientFill (juce::ColourGradient (c1, r.getX(), r.getY(), c2, r.getRight(), r.getBottom(), false));
        g.fillRect (r);
        const float w = r.getWidth(), h = r.getHeight();
        const auto white = juce::Colours::white;
        auto blob = [&] (float x, float y, float rad, juce::Colour c)
        {
            g.setGradientFill (juce::ColourGradient (c, x, y, c.withAlpha (0.0f), x + rad, y, true));
            g.fillEllipse (x - rad, y - rad, rad * 2.0f, rad * 2.0f);
        };
        switch (en.cat)
        {
            case 0: // пэды: мягкие световые пятна и ленты
                for (int k = 0; k < 5; ++k)
                    blob (r.getX() + w * rnd.nextFloat(), r.getY() + h * rnd.nextFloat(), h * (0.4f + 0.5f * rnd.nextFloat()),
                          base.withRotatedHue ((rnd.nextFloat() - 0.5f) * 0.3f).brighter (0.6f).withAlpha (0.35f));
                for (int k = 0; k < 3; ++k)
                {
                    juce::Path p; const float y0 = r.getY() + h * (0.3f + 0.2f * (float) k), ph = rnd.nextFloat() * 6.0f, am = h * (0.08f + 0.1f * rnd.nextFloat());
                    for (int q = 0; q <= 40; ++q) { const float t = (float) q / 40.0f, x = r.getX() + t * w, y = y0 + std::sin (t * 5.0f + ph) * am; if (q == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
                    g.setColour (white.withAlpha (0.10f + 0.05f * (float) k));
                    g.strokePath (p, juce::PathStrokeType (h * 0.10f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                break;
            case 1: // бас: тяжёлые волны снизу
                for (int k = 0; k < 4; ++k)
                {
                    juce::Path p; const float y0 = r.getBottom() - h * (0.12f + 0.17f * (float) k), ph = rnd.nextFloat() * 6.0f, fr = 1.5f + 2.0f * rnd.nextFloat();
                    p.startNewSubPath (r.getX(), r.getBottom());
                    for (int q = 0; q <= 40; ++q) { const float t = (float) q / 40.0f; p.lineTo (r.getX() + t * w, y0 + std::sin (t * 6.283f * fr + ph) * h * 0.09f); }
                    p.lineTo (r.getRight(), r.getBottom()); p.closeSubPath();
                    g.setColour ((k % 2 == 0 ? juce::Colours::black : white).withAlpha (k % 2 == 0 ? 0.22f : 0.10f));
                    g.fillPath (p);
                }
                break;
            case 2: // ритм: сетка ударов
                for (int col = 0; col < 16; ++col)
                    for (int row = 0; row < 4; ++row)
                    {
                        const bool on = rnd.nextFloat() < (col % 4 == 0 ? 0.8f : 0.3f);
                        g.setColour (white.withAlpha (on ? 0.75f : 0.10f));
                        const float cw = w / 17.0f, x = r.getX() + cw * (0.6f + (float) col), y = r.getY() + h * (0.2f + 0.2f * (float) row);
                        g.fillRoundedRectangle (x, y, cw * 0.7f, h * 0.11f, 2.0f);
                    }
                break;
            case 3: // клавишные: созвездие
            {
                juce::Point<float> pts[7];
                for (auto& p : pts) p = { r.getX() + w * (0.08f + 0.84f * rnd.nextFloat()), r.getY() + h * (0.15f + 0.7f * rnd.nextFloat()) };
                std::sort (std::begin (pts), std::end (pts), [] (auto a, auto b) { return a.x < b.x; });
                juce::Path p; p.startNewSubPath (pts[0]);
                for (int k = 1; k < 7; ++k) p.lineTo (pts[k]);
                g.setColour (white.withAlpha (0.28f));
                g.strokePath (p, juce::PathStrokeType (1.0f));
                for (auto& q : pts) { blob (q.x, q.y, 9.0f, white.withAlpha (0.5f)); g.setColour (white); g.fillEllipse (q.x - 2.0f, q.y - 2.0f, 4.0f, 4.0f); }
                break;
            }
            case 4: // секвенции: лесенка шагов
                for (int col = 0; col < 16; ++col)
                {
                    const float lvl = 0.15f + 0.7f * (0.5f + 0.5f * std::sin ((float) col * (0.5f + rnd.nextFloat() * 0.1f) + (float) en.index));
                    const float cw = w / 17.0f, x = r.getX() + cw * (0.6f + (float) col);
                    g.setColour (white.withAlpha (0.12f));
                    g.fillRoundedRectangle (x, r.getY() + h * 0.12f, cw * 0.7f, h * 0.76f, 2.0f);
                    g.setColour (white.withAlpha (0.8f));
                    g.fillRoundedRectangle (x, r.getY() + h * (0.82f - 0.7f * lvl), cw * 0.7f, h * 0.07f, 2.0f);
                }
                break;
            case 5: // шумы: пыль
                for (int k = 0; k < 260; ++k)
                {
                    const float x = r.getX() + w * rnd.nextFloat(), y = r.getY() + h * (0.5f + (rnd.nextFloat() - 0.5f) * (0.3f + 0.7f * rnd.nextFloat())), d = 0.6f + 2.2f * rnd.nextFloat() * rnd.nextFloat();
                    g.setColour (white.withAlpha (0.15f + 0.6f * rnd.nextFloat()));
                    g.fillEllipse (x, y, d, d);
                }
                break;
            default: // эффекты: кольца от удара
            {
                const float cx = r.getX() + w * (0.25f + 0.5f * rnd.nextFloat()), cy = r.getY() + h * (0.3f + 0.4f * rnd.nextFloat());
                blob (cx, cy, h * 0.5f, white.withAlpha (0.4f));
                for (int k = 1; k <= 6; ++k)
                {
                    g.setColour (white.withAlpha (0.36f / (float) k));
                    const float rad = h * 0.16f * (float) k * (1.0f + 0.3f * rnd.nextFloat());
                    g.drawEllipse (cx - rad * 1.5f, cy - rad * 0.6f, rad * 3.0f, rad * 1.2f, 1.6f);
                }
                break;
            }
        }
        // затемнение снизу — под подпись
        g.setGradientFill (juce::ColourGradient (juce::Colours::transparentBlack, 0.0f, r.getY() + h * 0.45f, juce::Colour (0xff070b18).withAlpha (0.75f), 0.0f, r.getBottom(), false));
        g.fillRect (r);
    }

    // заставка-картинка инструмента из ресурсов плагина (cover_o12.jpg — Orbit №12, v — Space VA, n — Noise); нет — пусто
    static juce::Image coverOf (const Entry& en)
    {
#if THREEBODY_FILAMENT
        static const char kinds[3] { 'v', 'n', 'o' };
        const juce::String name = "cover_" + juce::String::charToString ((juce::juce_wchar) kinds[juce::jlimit (0, 2, en.type)]) + juce::String (en.index) + "_jpg";
        int size = 0;
        if (const char* data = S3DData::getNamedResource (name.toRawUTF8(), size); data != nullptr && size > 0)
            return juce::ImageFileFormat::loadFrom (data, (size_t) size);
#else
        juce::ignoreUnused (en);
#endif
        return {};
    }

    void paintBrowser (juce::Graphics& g)
    {
        static const char* const names[kCats] { "PADS", "BASS", "RHYTHM", "KEYS", "SEQ", "NOISE", "FX", "" };
        for (int c = 0; c < kCats; ++c)
        {
            const auto r = tabArea (c);
            const bool sel = c == tab;
            const bool can = catAllowed (c); // у Space — только то, что годится для фона
            g.setColour (sel ? catColour (c).withAlpha (0.92f) : juce::Colour (0xff18223f).withAlpha (can ? 1.0f : 0.45f));
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (sel ? juce::Colour (0xff0a0f1f) : theme::text.withAlpha (can ? 0.65f : 0.16f));
            if (c == kFav) g.fillPath (heartPath (r.withSizeKeepingCentre (11.0f, 10.0f)));
            else
            {
                g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.10f));
                g.drawText (names[c], r, juce::Justification::centred, false);
            }
        }

        const auto ar = artArea();
        const int at = shown.empty() ? -1 : shown[(size_t) juce::jlimit (0, (int) shown.size() - 1, juce::roundToInt (drumPos))];
        if (at < 0)
        {
            g.setColour (juce::Colour (0xff141d38));
            g.fillRoundedRectangle (ar, 12.0f);
            g.setColour (theme::dim);
            g.setFont (theme::font (10.5f, theme::Weight::Medium, 0.04f));
            g.drawFittedText (tab == kFav ? "No favourites yet.\nOpen a sound and tap the heart" : "Nothing here yet", ar.toNearestInt(), juce::Justification::centred, 2);
            return;
        }
        const auto& en = entries[(size_t) at];
        if (artFor != at || art.isNull())
        {
            art = juce::Image (juce::Image::ARGB, juce::roundToInt (ar.getWidth() * 2.0f), juce::roundToInt (ar.getHeight() * 2.0f), true);
            juce::Graphics ig (art);
            ig.addTransform (juce::AffineTransform::scale (2.0f));
            const juce::Rectangle<float> full (0.0f, 0.0f, ar.getWidth(), ar.getHeight());
            const auto cover = coverOf (en);
            if (cover.isValid())
            {
                // готовая картинка инструмента; снизу — затемнение под подпись
                juce::Path clip; clip.addRoundedRectangle (full, 12.0f);
                ig.reduceClipRegion (clip);
                ig.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                ig.drawImage (cover, full, juce::RectanglePlacement::fillDestination);
                ig.setGradientFill (juce::ColourGradient (juce::Colours::transparentBlack, 0.0f, full.getHeight() * 0.5f,
                                                          juce::Colour (0xff070b18).withAlpha (0.8f), 0.0f, full.getBottom(), false));
                ig.fillRect (full);
            }
            else drawArt (ig, full, en);
            artFor = at;
        }
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (art, ar);
        {
            static const char* const kinds[3] { "SPACE VA", "SPACE NOISE", "ORBIT" };
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.16f));
            g.drawText (juce::String (names[juce::jlimit (0, 6, en.cat)]) + juce::String::fromUTF8 (" \xc2\xb7 ") + kinds[juce::jlimit (0, 2, en.type)],
                        ar.reduced (10.0f, 7.0f), juce::Justification::bottomLeft, false);
            const bool fav = favs.count (keyOf (en)) > 0;
            const auto hr = heartArea();
            g.setColour (juce::Colour (0xff070b18).withAlpha (0.45f));
            g.fillEllipse (hr);
            g.setColour (fav ? catColour (kFav) : juce::Colours::white.withAlpha (0.55f));
            g.fillPath (heartPath (hr.withSizeKeepingCentre (12.0f, 11.0f)));
        }

        // барабан: строка в центре — выбранный инструмент, соседние уходят вверх и вниз по цилиндру
        const auto dr = drumArea();
        const float cy = dr.getCentreY(), R = drumRadius();
        g.setColour (catColour (en.cat).withAlpha (0.16f));
        g.fillRoundedRectangle (dr.getX(), cy - 17.0f, dr.getWidth(), 34.0f, 12.0f);
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (dr.toNearestInt());
            for (int i = 0; i < (int) shown.size(); ++i)
            {
                const float d = (float) i - drumPos;
                if (std::abs (d) > 3.6f) continue;
                const float a = d * kTheta, y = cy + std::sin (a) * R, sc = std::cos (a);
                const float near = juce::jlimit (0.0f, 1.0f, 1.0f - std::abs (d));
                const auto& it = entries[(size_t) shown[(size_t) i]];
                g.setColour (theme::text.withAlpha (juce::jlimit (0.0f, 1.0f, (0.15f + 0.85f * sc * sc) * (0.62f + 0.38f * near))));
                g.setFont (theme::font (11.0f + 5.5f * near + 2.0f * sc, near > 0.5f ? theme::Weight::Bold : theme::Weight::Medium, 0.02f));
                const float hgt = 22.0f * juce::jmax (0.3f, sc);
                g.drawText (it.name, juce::Rectangle<float> (dr.getX() + 6.0f, y - hgt * 0.5f, dr.getWidth() - 12.0f, hgt), juce::Justification::centred, true);
                if (favs.count (keyOf (it)) > 0)
                {
                    g.setColour (catColour (kFav).withAlpha (0.35f + 0.6f * near));
                    g.fillPath (heartPath (juce::Rectangle<float> (dr.getX() + 6.0f, y - 3.5f, 8.0f, 7.0f)));
                }
            }
        }
        // ползунок положения в списке
        const auto sl = sliderArea();
        g.setColour (juce::Colour (0xff25304f));
        g.fillRoundedRectangle (sl.getCentreX() - 1.0f, sl.getY(), 2.0f, sl.getHeight(), 1.0f);
        const float fr = shown.size() > 1 ? drumPos / (float) (shown.size() - 1) : 0.0f;
        g.setColour (catColour (en.cat));
        g.fillEllipse (sl.getCentreX() - 4.5f, sl.getY() + sl.getHeight() * juce::jlimit (0.0f, 1.0f, fr) - 4.5f, 9.0f, 9.0f);
    }

    void browserDown (juce::Point<float> p)
    {
        drumDrag = sliderDrag = false;
        for (int c = 0; c < kCats; ++c) if (tabArea (c).contains (p)) { if (catAllowed (c)) setTab (c); return; }
        if (shown.empty()) return;
        if (heartArea().expanded (4.0f).contains (p))
        {
            const auto key = keyOf (entries[(size_t) shown[(size_t) juce::jlimit (0, (int) shown.size() - 1, juce::roundToInt (drumPos))]]);
            if (favs.count (key) > 0) favs.erase (key); else favs.insert (key);
            saveFavs();
            return;
        }
        if (sliderArea().expanded (6.0f, 8.0f).contains (p)) { sliderDrag = true; sliderTo (p.y); return; }
        if (drumArea().contains (p)) { drumDrag = true; dragStartPos = drumPos; }
    }
    void sliderTo (float y)
    {
        const auto sl = sliderArea();
        drumPos = drumTarget = juce::jlimit (0.0f, 1.0f, (y - sl.getY()) / sl.getHeight()) * (float) (shown.size() - 1);
    }
    void browserDrag (const juce::MouseEvent& e)
    {
        if (shown.empty()) return;
        if (sliderDrag) { sliderTo (e.position.y); return; }
        if (drumDrag) drumPos = drumTarget = juce::jlimit (0.0f, (float) shown.size() - 1.0f, dragStartPos - (float) e.getDistanceFromDragStartY() / 30.0f);
    }
    void browserUp (const juce::MouseEvent& e)
    {
        if (shown.empty()) { drumDrag = sliderDrag = false; return; }
        if (drumDrag && e.getDistanceFromDragStart() < 4) // клик по строке — она встаёт в центр
        {
            const float s = juce::jlimit (-1.0f, 1.0f, (e.position.y - drumArea().getCentreY()) / drumRadius());
            drumTarget = std::round (drumPos) + std::round (std::asin (s) / kTheta);
        }
        if (drumDrag || sliderDrag) { drumTarget = juce::jlimit (0.0f, (float) shown.size() - 1.0f, std::round (drumTarget)); armed = true; }
        drumDrag = sliderDrag = false;
    }

    // ── сдвиг нот тела: октавы и полутона (кнопки − и +) ──
    juce::Rectangle<float> stepArea (int half) const { const float w = ((float) getWidth() - 26.0f) / 2.0f; return { 10.0f + (float) half * (w + 6.0f), 90.0f, w, 22.0f }; }
    juce::Rectangle<float> stepButton (int q) const // 0: октава −, 1: октава +, 2: полутон −, 3: полутон +
    {
        const auto a = stepArea (q / 2);
        return { q % 2 == 0 ? a.getRight() - 62.0f : a.getRight() - 20.0f, a.getY() + 3.0f, 16.0f, 16.0f };
    }
    void paintSteppers (juce::Graphics& g)
    {
        const int t = processor.bodyTranspose (body, perField ? field : -1);
        const int vals[2] { t / 12, t % 12 };
        static const char* const labels[2] { "OCT", "SEMI" };
        for (int hf = 0; hf < 2; ++hf)
        {
            const auto a = stepArea (hf);
            g.setColour (juce::Colour (0xff161f3c).withAlpha (0.9f));
            g.fillRoundedRectangle (a, 9.0f);
            g.setColour (theme::text.withAlpha (0.6f));
            g.setFont (theme::font (9.0f, theme::Weight::Bold, 0.14f));
            g.drawText (labels[hf], a.withTrimmedLeft (9.0f), juce::Justification::centredLeft, false);
            for (int s = 0; s < 2; ++s)
            {
                const auto b = stepButton (hf * 2 + s);
                g.setColour (juce::Colour (0xff2a3b68));
                g.fillEllipse (b);
                g.setColour (theme::text.withAlpha (0.9f));
                g.fillRect (juce::Rectangle<float> (b.getCentreX() - 3.5f, b.getCentreY() - 0.75f, 7.0f, 1.5f));
                if (s == 1) g.fillRect (juce::Rectangle<float> (b.getCentreX() - 0.75f, b.getCentreY() - 3.5f, 1.5f, 7.0f));
            }
            g.setColour (vals[hf] != 0 ? green() : theme::text.withAlpha (0.7f));
            g.setFont (theme::font (11.0f, theme::Weight::Bold, 0.0f));
            g.drawText ((vals[hf] > 0 ? "+" : "") + juce::String (vals[hf]), juce::Rectangle<float> (a.getRight() - 46.0f, a.getY(), 26.0f, a.getHeight()), juce::Justification::centred, false);
        }
    }

    std::vector<Entry> entries;
    std::vector<int> shown;        // номера entries в открытом разделе
    std::set<juce::String> favs;
    juce::Image art, tileCover;
    int tileKey = -1;
    int tab = 0, artFor = -1;
    float drumPos = 0.0f, drumTarget = 0.0f, browseT = 0.0f, dragStartPos = 0.0f, wheelAcc = 0.0f;
    bool browsing = false, armed = false, drumDrag = false, sliderDrag = false;
    std::vector<int> fieldIds; juce::StringArray fieldNames; std::vector<juce::Colour> fieldCols; // поля, где у тела свой синт
    juce::RangedAudioParameter* volParam = nullptr; bool volDrag = false; // громкость показанного синта
    bool perField = false; // у тела свой синт в поле каждого носителя (иначе один на все)
    bool spaceSel = false, spaceDirty = false; // выбран Space: синт общий на систему

    // значки источников: скорость, расстояние до носителя, повороты, положение слева-справа, фаза на орбите
    static void drawSource (juce::Graphics& g, int sIdx, juce::Point<float> c, juce::Colour col)
    {
        g.setColour (col);
        const juce::PathStrokeType pen (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path p;
        switch (sIdx)
        {
            case 0: for (float dx : { -4.5f, 0.5f }) { p.startNewSubPath (c.x + dx, c.y - 4.0f); p.lineTo (c.x + dx + 3.5f, c.y); p.lineTo (c.x + dx, c.y + 4.0f); }
                    g.strokePath (p, pen); break;
            case 1: g.fillEllipse (c.x - 6.0f, c.y - 2.6f, 5.2f, 5.2f); g.drawLine (c.x - 0.5f, c.y, c.x + 3.5f, c.y, 1.2f);
                    g.fillEllipse (c.x + 3.5f, c.y - 1.5f, 3.0f, 3.0f); break;
            case 2: p.addCentredArc (c.x, c.y + 1.0f, 4.6f, 4.6f, 0.0f, -2.2f, 1.1f, true); g.strokePath (p, pen);
                    g.fillEllipse (c.x + 2.6f, c.y - 4.6f, 3.0f, 3.0f); break;
            case 3: g.drawLine (c.x - 6.0f, c.y, c.x + 6.0f, c.y, 1.2f);
                    p.startNewSubPath (c.x - 3.5f, c.y - 2.6f); p.lineTo (c.x - 6.0f, c.y); p.lineTo (c.x - 3.5f, c.y + 2.6f);
                    p.startNewSubPath (c.x + 3.5f, c.y - 2.6f); p.lineTo (c.x + 6.0f, c.y); p.lineTo (c.x + 3.5f, c.y + 2.6f);
                    g.strokePath (p, pen); break;
            default: g.drawEllipse (c.x - 6.0f, c.y - 3.6f, 12.0f, 7.2f, 1.2f); g.fillEllipse (c.x + 3.2f, c.y - 4.2f, 3.2f, 3.2f); break;
        }
    }

    void showSynthMenu()
    {
        juce::PopupMenu m;
        for (int t = 0; t < 2; ++t)
        {
            juce::Image img (juce::Image::ARGB, 44, 44, true);
            { juce::Graphics ig (img); SynthMock::drawSynthIcon (ig, { 2.0f, 2.0f, 40.0f, 40.0f }, t); }
            m.addItem (t + 1, SynthMock::synthName (t), true, t == synth, std::make_unique<juce::DrawableImage> (img));
        }
#if THREEBODY_SOUND
        // инструменты Orbit — по семействам; номер пункта = 100 + номер инструмента
        {
            auto& bank = processor.soundBank();
            static const char* const fam[] { "Pads", "Bass", "Rhythm", "Keys & Seq" };
            m.addSeparator();
            for (int f = 0; f < 4; ++f)
            {
                juce::PopupMenu sub;
                bool cur = false;
                for (int i = 0; i < bank.numPresets (SoundBank::Orbit); ++i)
                {
                    if (bank.presetFamily (SoundBank::Orbit, i) != f) continue;
                    const bool tick = synth == 2 && i == orbitIndex;
                    cur = cur || tick;
                    sub.addItem (100 + i, bank.presetName (SoundBank::Orbit, i), true, tick);
                }
                juce::Image img (juce::Image::ARGB, 44, 44, true);
                { juce::Graphics ig (img); SynthMock::drawSynthIcon (ig, { 2.0f, 2.0f, 40.0f, 40.0f }, 2, f); }
                m.addSubMenu (fam[f], sub, true, std::make_unique<juce::DrawableImage> (img), cur);
            }
        }
#endif
        juce::Component::SafePointer<SynthCorner> self (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (pickArea().toNearestInt()))
                             .withStandardItemHeight (34).withMinimumWidth (170),
                         [self] (int id)
                         {
                             if (self == nullptr || id <= 0 || (id < 100 && id - 1 == self->synth)) return;
#if THREEBODY_SOUND
                             auto& bank = self->processor.soundBank();
                             if (id >= 100)
                             {
                                 bank.applyPreset (self->body, self->field, SoundBank::Orbit, id - 100);
                                 bank.setType (self->body, self->field, SoundBank::Orbit);
                             }
                             else bank.setType (self->body, self->field, id - 1);
#endif
                             self->refresh();
                             if (self->onSynthChanged) self->onSynthChanged();
                         });
    }

    // чей синт показываем: выделенное тело — извлекатель; поле — как в карточке (выбранное или первый носитель)
    void refresh()
    {
        const auto& sys = processor.getBaseSystem();
        const int sel = processor.selectedBody();
        bool w = sel >= 0 && sel < sys.count && sys[sel].role == tb::Role::Extractor;
        // выбран Space (и он включён): колонка показывает его синт — один на всю систему. Живёт он у каждого
        // извлекателя в паре «тело + Space»; правим у первого, остальным раздаём копию (syncSpace)
        int firstEx = -1;
        for (int i = 0; i < sys.count && firstEx < 0; ++i) if (sys[i].role == tb::Role::Extractor) firstEx = i;
        const bool sp = sel == ThreeBodyMidiProcessor::kSpace && processor.spaceMode() != tb::SpaceMode::Off && firstEx >= 0;
        w = w || sp;
#if ! THREEBODY_SOUND
        w = false;
#endif
        if (sp != spaceSel) { spaceSel = sp; browsing = false; }
        if (w)
        {
            const int shownSel = sel;
            body = sp ? firstEx : sel;
            bodyName = sp ? juce::String ("Space") : juce::String (sys[sel].name);
            tint = sp ? juce::Colour (0xffd9dcf0) : juce::Colour::fromFloatRGBA (sys[sel].color[0], sys[sel].color[1], sys[sel].color[2], 1.0f);
            juce::ignoreUnused (shownSel);
#if THREEBODY_SOUND
            std::vector<int> fields;
            for (int c = 0; c < sys.count; ++c) if (sys[c].role == tb::Role::Carrier) fields.push_back (c);
            fieldIds.clear(); fieldNames.clear(); fieldCols.clear();
            if (! sp)
                for (const int c : fields)
                {
                    fieldIds.push_back (c); fieldNames.add (sys[c].name);
                    fieldCols.push_back (juce::Colour::fromFloatRGBA (sys[c].color[0], sys[c].color[1], sys[c].color[2], 1.0f));
                }
            fields.push_back (SoundBank::kSpaceField);
            {
                // один синт на все поля (обычно) или свой в поле каждого носителя (переключатель PER FIELD). Пока
                // переключатель не трогали — как звучит: синты по полям уже разные (зашитый набор) — значит, включён
                auto& bk = processor.soundBank();
                const auto v = processor.getViewState().getProperty (juce::Identifier ("synthPerField" + juce::String (sel)));
                bool differ = false;
                if (! sp && v.isVoid())
                    for (const int c : fields)
                        if (c != SoundBank::kSpaceField && c != fields.front())
                            differ = differ || bk.typeOf (sel, c) != bk.typeOf (sel, fields.front())
                                            || bk.presetOf (sel, c, bk.typeOf (sel, c)) != bk.presetOf (sel, fields.front(), bk.typeOf (sel, c));
                perField = ! sp && fields.size() > 2 && (v.isVoid() ? differ : (bool) v);
            }
            field = sp ? (int) SoundBank::kSpaceField
                  : perField ? (int) processor.getViewState().getProperty (juce::Identifier ("soundField" + juce::String (sel)), fields.front())
                             : fields.front();
            if (std::find (fields.begin(), fields.end(), field) == fields.end() || (! sp && field == SoundBank::kSpaceField)) field = fields.front();
            auto& bank = processor.soundBank();
            synth = bank.typeOf (body, field);
            orbitIndex = bank.presetOf (body, field, SoundBank::Orbit);
            family = bank.presetFamily (SoundBank::Orbit, orbitIndex);
            instrument = bank.presetName (synth, bank.presetOf (body, field, synth));
            static const char* const fam[] { "PAD", "BASS", "RHYTHM", "KEYS", "SEQ", "FX" };
            familyLabel = synth == SoundBank::Orbit ? fam[juce::jlimit (0, 5, family)] : synth == SoundBank::Noise ? "NOISE" : "SPACE VA";
            {
                auto& ps = bank.params (body, field, SoundBank::Orbit);
                const juce::String pre (SoundBank::kOrbitPrefix);
                Refs r; r.ok = true;
                for (int k = 0; k < kKnobs; ++k)
                {
                    r.k[(size_t) k] = ps.getParameter (pre + "k" + juce::String (k)); r.l[(size_t) k] = ps.getParameter (pre + "l" + juce::String (k));
                    if (k < 6) r.on[(size_t) k] = ps.getParameter (pre + "on" + juce::String (k));
                    r.ok = r.ok && r.k[(size_t) k] != nullptr && r.l[(size_t) k] != nullptr && (k >= 6 || r.on[(size_t) k] != nullptr);
                }
                {
                static const char* const pre3[] { SoundBank::kVAPrefix, SoundBank::kNoisePrefix, SoundBank::kOrbitPrefix };
                volParam = bank.params (body, field, synth).getParameter (juce::String (pre3[juce::jlimit (0, 2, synth)]) + "gain");
            }
            static const char* const tg[] { "mono", "glide", "sync" };
                for (int q = 0; q < kToggles; ++q) { r.tog[(size_t) q] = ps.getParameter (pre + tg[q]); r.ok = r.ok && r.tog[(size_t) q] != nullptr; }
                refs = r;
            }
#endif
        }
        if (! w) { refs.ok = false; browsing = false; volParam = nullptr; }
        want = w;
        const bool show = w && ! suppressed;
        if (show != shownState)
        {
            shownState = show;
            auto& an = juce::Desktop::getInstance().getAnimator();
            if (show)
            {
                hiding = false;
                shownFor = 0.0f;
                setBounds (target.translated (28, 0));
                setAlpha (0.0f);
                setVisible (true);
                an.animateComponent (this, target, 1.0f, 280, false, 0.0, 0.3);
            }
            else if (isVisible())
            {
                hiding = true;
                an.animateComponent (this, target.translated (28, 0), 0.0f, 200, false, 0.3, 0.0);
            }
            if (onShownChanged) onShownChanged();
        }
    }

    void timerCallback() override
    {
        if (++tick % 6 == 0) refresh();
        if (hiding && ! juce::Desktop::getInstance().getAnimator().isAnimating (this)) { hiding = false; setVisible (false); }
        if (! isVisible()) return;
        shownFor += 1.0f / 30.0f;
        browseT += ((browsing ? 1.0f : 0.0f) - browseT) * 0.3f;
        if (spaceDirty && (tick % 4 == 0 || ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()))
        {
            syncSpace();
            if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) spaceDirty = false;
        }
        if (browsing && ! shown.empty())
        {
            if (! drumDrag && ! sliderDrag) drumPos += (drumTarget - drumPos) * 0.32f;
            // барабан остановился на инструменте — он и звучит (после первого движения рукой)
            const int at = juce::jlimit (0, (int) shown.size() - 1, juce::roundToInt (drumTarget));
            if (armed && ! drumDrag && ! sliderDrag && std::abs (drumPos - drumTarget) < 0.04f)
            {
                const auto& en = entries[(size_t) shown[(size_t) at]];
                if (en.type != synth || en.index != currentIndex()) applyEntry (en);
            }
        }
        if (tick % 2 == 0 && body >= 0) // история полёта тела: расстояние до центра сцены и скорость
        {
            processor.copySnapshot (snap);
            if (body < snap.count)
            {
                const auto& b = snap.bodies[body];
                const float d = std::sqrt (b.x * b.x + b.y * b.y + b.z * b.z);
                const float v = havePrev ? std::sqrt ((b.x - px) * (b.x - px) + (b.y - py) * (b.y - py) + (b.z - pz) * (b.z - pz)) : 0.0f;
                px = b.x; py = b.y; pz = b.z; havePrev = true;
                histDist[(size_t) histPos] = d;
                histSpeed[(size_t) histPos] = histSpeed[(size_t) ((histPos + kHist - 1) % kHist)] * 0.6f + v * 0.4f; // слегка сгладить
                histPos = (histPos + 1) % kHist;
            }
        }
        // в покое — 15 раз в секунду (огоньки и график полёта); во время движения и под мышью — 30
        const bool busy = shownFor < 1.2f || std::abs (browseT - (browsing ? 1.0f : 0.0f)) > 0.01f || drag >= 0 || drumDrag || sliderDrag
                       || (browsing && std::abs (drumPos - drumTarget) > 0.002f) || isMouseOver (true);
        if (busy || tick % 2 == 0) repaint();
    }

    ThreeBodyMidiProcessor& processor;
    juce::String bodyName;
    juce::Colour tint { juce::Colours::white };
    juce::String instrument, familyLabel;
    Refs refs;
    int body = -1, field = 0, synth = 0, tick = 0, orbitIndex = 0, family = 0;
    int drag = -1, hoverKnob = -1, hoverSource = -1;
    float start = 0.0f;
    bool pickHover = false, suppressed = false, want = false, havePrev = false, shownState = false, hiding = false;
    float shownFor = 10.0f;
    juce::Rectangle<int> target;
    int footerH = 0, hoverToggle = -1, histPos = 0;
    float px = 0, py = 0, pz = 0;
    SceneSnapshot snap;
    std::array<float, kHist> histDist {}, histSpeed {};
};
