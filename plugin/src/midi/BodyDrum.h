#pragma once

// 3Body MIDI: «барабан» тел вдоль левого края окна. Иконка на каждое тело (маленькая планета / звезда с текстурой
// из сцены) и Space; выбранное тело — в центре барабана, крупнее, с подписью и переключателем роли. Клик по иконке
// или колесо мыши — барабан плавно поворачивается к телу. Роль (carrier / extractor / mute, у Space — режим) меняется
// прямо здесь, кнопками рядом с выбранным телом.

#include "MidiProcessor.h"
#include "ui/Theme.h"
#include "ui/SceneView.h"
#if THREEBODY_FILAMENT
 #include "ui3d/Celestial.h"
#endif

class BodyDrum : public juce::Component, private juce::Timer
{
public:
    BodyDrum (ThreeBodyMidiProcessor& p, SceneView& s) : processor (p), scene (s)
    {
        setInterceptsMouseClicks (true, false);
        startTimerHz (60);
    }
    ~BodyDrum() override { stopTimer(); }

    std::function<void()> onSelect; // выбрано другое тело или сменилась роль — панель перестраивает карточку

    static constexpr int kWidth = 290;

    // мышь ловим только на иконках и кнопках: остальное — сцене под нами
    bool hitTest (int x, int y) override
    {
        const juce::Point<float> p ((float) x, (float) y);
        for (const auto& it : items) if (it.hit.contains (p)) return true;
        for (const auto& b : pills) if (b.area.contains (p)) return true;
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& base = processor.getBaseSystem();
        const int n = base.count + 1; // + Space
        const int sel = selectedItem();
        items.clear();
        pills.clear();
        if (n <= 0) return;

        const float cy = (float) getHeight() * 0.5f;
        const float R = juce::jmin (150.0f, (float) getHeight() * 0.34f); // радиус барабана на экране
        // тел много — барабан не сжимаем (значки налезали друг на друга): шаг держим, лишние уходят за край и прокручиваются
        const float step = n <= 5 ? 0.42f : 0.36f;

        // направляющая барабана: тонкая дуга вдоль края с рисками — как шкала прибора
        {
            juce::Path arc;
            const float ax = 20.0f;
            for (int k = 0; k <= 48; ++k)
            {
                const float a = -1.35f + 2.7f * (float) k / 48.0f;
                const float x = ax - 14.0f * (1.0f - std::cos (a)), y = cy + (R + 26.0f) * std::sin (a);
                if (k == 0) arc.startNewSubPath (x, y); else arc.lineTo (x, y);
            }
            juce::ColourGradient fade (theme::accent.withAlpha (0.0f), 0, cy - R - 30, theme::accent.withAlpha (0.0f), 0, cy + R + 30, false);
            fade.addColour (0.5, theme::accent.withAlpha (0.7f));
            g.setGradientFill (fade);
            g.strokePath (arc, juce::PathStrokeType (1.0f));
            for (int k = -12; k <= 12; ++k)
            {
                const float a = ((float) k - (pos - std::floor (pos)) * 2.0f) * step * 0.5f; // риски едут вместе с барабаном
                if (std::abs (a) > 1.35f) continue;
                const float x = ax - 14.0f * (1.0f - std::cos (a)), y = cy + (R + 26.0f) * std::sin (a);
                const float len = (k % 2 == 0) ? 7.0f : 4.0f;
                g.setColour (theme::accent.withAlpha (0.65f * std::cos (a) * std::cos (a)));
                g.drawLine (x, y, x + len, y, 1.0f);
            }
            // указатель выбранного: короткая яркая риска по центру
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.drawLine (ax - 2.0f, cy, ax + 12.0f, cy, 1.5f);
        }

        // дальние — первыми, выбранное — поверх
        std::vector<int> order ((size_t) n);
        for (int k = 0; k < n; ++k) order[(size_t) k] = k;
        std::sort (order.begin(), order.end(), [this] (int a, int b) { return std::abs ((float) a - pos) > std::abs ((float) b - pos); });

        for (int k : order)
        {
            const bool centre = k == base.count;
            const float d = (float) k - pos;
            const float a = d * step;
            if (std::abs (a) > (n <= 5 ? 1.45f : 1.25f)) continue; // у края барабана значки сжимаются и налезают — их не показываем
            const float depth = std::cos (a);
            float focus = juce::jlimit (0.0f, 1.0f, 1.0f - std::abs (d));
            focus = focus * focus * (3.0f - 2.0f * focus);
            const float size = (24.0f + 14.0f * depth) * (1.0f - focus) + 64.0f * focus;
            const float x = 40.0f + 24.0f * focus - 22.0f * (1.0f - depth);
            const float y = cy + R * std::sin (a);
            const float alpha = juce::jlimit (0.0f, 1.0f, 0.45f + 0.55f * depth * depth) * (0.86f + 0.14f * focus);
            const juce::Rectangle<float> disc (x - size * 0.5f + 20.0f, y - size * 0.5f, size, size);
            const auto col = centre ? juce::Colour (0xffb9c6ee) : bodyTint (k);
            const bool hover = hoverItem == k;

            // ореол: у выбранного — заметный, у остальных — едва
            {
                const float gr = size * (0.78f + 0.22f * focus);
                juce::ColourGradient halo (col.withAlpha ((0.20f + 0.26f * focus + (hover ? 0.14f : 0.0f)) * alpha), disc.getCentreX(), disc.getCentreY(),
                                           col.withAlpha (0.0f), disc.getCentreX() + gr, disc.getCentreY(), true);
                halo.addColour (0.55, col.withAlpha (0.05f * alpha));
                g.setGradientFill (halo);
                g.fillEllipse (disc.getCentreX() - gr, disc.getCentreY() - gr, gr * 2, gr * 2);
            }
            g.setOpacity (alpha);
            if (centre) drawSpaceIcon (g, disc, col.withAlpha (alpha));
            else if (isHole (k)) drawHoleIcon (g, disc, alpha);
            else if (isRock (k)) drawRockIcon (g, disc, alpha, rockVariant (k), k);
            else if (isShip (k)) { if (! drawCraftIcon (g, disc, col, alpha, shipNumber (k))) drawShipIcon (g, disc, col, alpha); }
            else g.drawImage (iconFor (k), disc, juce::RectanglePlacement::stretchToFit);
            g.setOpacity (1.0f);

            // выбранное: тонкое кольцо-прицел с разрывами и выноска к подписи
            if (focus > 0.02f)
            {
                const float rr = size * 0.5f + 6.0f;
                juce::Path ring;
                const float spin = (float) (juce::Time::getMillisecondCounterHiRes() * 0.00012);
                for (int q = 0; q < 3; ++q)
                    ring.addCentredArc (disc.getCentreX(), disc.getCentreY(), rr, rr, spin + (float) q * 2.0944f, 0.25f, 1.75f, true);
                g.setColour (col.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.75f * focus));
                g.strokePath (ring, juce::PathStrokeType (1.1f));
            }

            Item it;
            it.index = k;
            it.hit = disc.expanded (5.0f);
            items.push_back (it);

            // подписи
            const juce::String name = juce::String (centre ? "Space" : base[k].name).toUpperCase();
            const float tx = disc.getRight() + 16.0f + 6.0f * focus;
            if (focus > 0.5f)
            {
                const float ta = (focus - 0.5f) * 2.0f;
                g.setColour (theme::text.withAlpha (ta));
                g.setFont (font (15.0f, "Demi Bold", 0.14f));
                const auto nameFont = g.getCurrentFont();
                g.drawText (name, juce::Rectangle<float> (tx, y - 44.0f, 200.0f, 20.0f), juce::Justification::centredLeft, false);
                const float nameW = juce::GlyphArrangement::getStringWidth (nameFont, name);
                g.setColour (col.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.9f * ta));
                g.setFont (font (11.5f, "Regular", 0.12f));
                // роль показывают кнопки ниже; рядом с именем — только то, что тело сейчас играет
                g.drawText (subLine (k), juce::Rectangle<float> (tx + nameW + 10.0f, y - 41.0f, 120.0f, 14.0f), juce::Justification::centredLeft, false);
                if (k == sel) layoutPills (g, k, tx, y - 18.0f, col, ta);
            }
            else
            {
                g.setColour (theme::text.withAlpha ((hover ? 1.0f : 0.72f) * alpha * (1.0f - focus * 2.0f)));
                g.setFont (font (10.5f, "Medium", 0.16f));
                g.drawText (name, juce::Rectangle<float> (tx, y - 8.0f, 160.0f, 14.0f), juce::Justification::centredLeft, false);
            }
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        int h = -1, hp = -1;
        for (const auto& it : items) if (it.hit.contains (e.position)) h = it.index;
        for (size_t i = 0; i < pills.size(); ++i) if (pills[i].area.contains (e.position)) hp = (int) i;
        if (h != hoverItem || hp != hoverPill) { hoverItem = h; hoverPill = hp; repaint(); }
        setMouseCursor (h >= 0 || hp >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { hoverItem = hoverPill = -1; repaint(); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (const auto& b : pills)
            if (b.area.contains (e.position))
            {
                const auto& base = processor.getBaseSystem();
                if (b.item == base.count) processor.setSpaceMode ((tb::SpaceMode) b.value);
                else processor.setBodyRole (b.item, (tb::Role) b.value);
                if (onSelect) onSelect();
                repaint();
                return;
            }
        // ближняя к центру иконка под курсором (выбранная перекрывает соседей)
        int best = -1; float bestD = 1e9f;
        for (const auto& it : items)
            if (it.hit.contains (e.position))
            {
                const float dd = it.hit.getCentre().getDistanceFrom (e.position);
                if (dd < bestD) { bestD = dd; best = it.index; }
            }
        if (best >= 0) selectItem (best);
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        wheelAcc += w.deltaY * (w.isReversed ? -1.0f : 1.0f);
        const int n = processor.getBaseSystem().count + 1;
        if (std::abs (wheelAcc) > 0.12f)
        {
            selectItem (juce::jlimit (0, n - 1, selectedItem() + (wheelAcc < 0 ? 1 : -1)));
            wheelAcc = 0;
        }
    }

private:
    struct Item { int index = 0; juce::Rectangle<float> hit; };
    struct Pill { juce::Rectangle<float> area; int item = 0, value = 0; };

    static juce::Font font (float h, const char* style, float kerning)
    {
        const juce::String s (style);
        return theme::font (h, s == "Demi Bold" ? theme::Weight::Bold : s == "Medium" ? theme::Weight::Medium : theme::Weight::Medium, kerning);
    }

    int selectedItem()
    {
        const int sel = processor.selectedBody();
        return sel == ThreeBodyMidiProcessor::kSpace ? processor.getBaseSystem().count : sel;
    }

    void selectItem (int k)
    {
        const auto& base = processor.getBaseSystem();
        processor.selectBody (k == base.count ? ThreeBodyMidiProcessor::kSpace : k);
        if (onSelect) onSelect();
        repaint();
    }

    juce::Colour bodyTint (int i) const
    {
        const auto& b = processor.getBaseSystem()[i];
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return juce::Colour::fromFloatRGBA (lib.assets[(size_t) a].glowColour[0], lib.assets[(size_t) a].glowColour[1],
                                                    lib.assets[(size_t) a].glowColour[2], 1.0f);
#endif
        return juce::Colour::fromFloatRGBA (b.color[0], b.color[1], b.color[2], 1.0f);
    }

    // что тело сейчас играет (извлекатель): ноты; иначе пусто
    juce::String subLine (int k)
    {
        const auto& base = processor.getBaseSystem();
        if (k >= base.count) return {};
        const auto& b = base[k];
        juce::String s;
        if (b.role == tb::Role::Extractor && k < snap.count && snap.bodies[k].sounding)
        {
            const auto& live = snap.bodies[k];
            const int count = juce::jmax (1, live.noteCount);
            for (int q = 0; q < count; ++q)
                s << (q ? " " : "") << mid::noteName (juce::roundToInt (live.noteCount > 0 ? live.pitches[q] : live.pitch));
        }
        else if (b.pinned) s = "PINNED";
        return s;
    }

    // переключатель роли под подписью выбранного тела: три маленькие кнопки, активная подсвечена цветом тела
    void layoutPills (juce::Graphics& g, int k, float x, float y, juce::Colour col, float alpha)
    {
        const auto& base = processor.getBaseSystem();
        const bool centre = k == base.count;
        if (! centre && base[k].pinned) return;
        static const char* const roles[] { "CARRIER", "EXTRACTOR", "MUTE" };
        static const char* const modes[] { "OFF", "FILL", "RINGS" };
        const int active = centre ? (int) processor.spaceMode() : (int) base[k].role;
        const auto f = font (10.0f, "Demi Bold", 0.14f);
        g.setFont (f);
        // столбцом, одной ширины; активная — зелёная (выбор читается сразу, независимо от цвета тела)
        juce::ignoreUnused (col);
        const auto green = juce::Colour (0xff4fe3a0);
        const float w = 96.0f, h = 18.0f;
        float py = y;
        for (int v = 0; v < 3; ++v)
        {
            const juce::String label (centre ? modes[v] : roles[v]);
            const juce::Rectangle<float> r (x, py, w, h);
            const bool on = v == active;
            const bool hover = hoverPill == (int) pills.size();
            // только заливки: активная — зелёный градиент, остальные — тёмная плашка, под курсором светлее
            if (on)
            {
                juce::ColourGradient fill (juce::Colour (0xff38e0a8).withAlpha (0.50f * alpha), r.getX(), r.getY(),
                                           juce::Colour (0xff0f7f86).withAlpha (0.34f * alpha), r.getRight(), r.getBottom(), false);
                g.setGradientFill (fill);
            }
            else g.setColour (juce::Colour (hover ? 0xff2a3b68 : 0xff18223f).withAlpha ((hover ? 0.9f : 0.7f) * alpha));
            g.fillRoundedRectangle (r, 9.0f);
            if (on) // маленькая точка-индикатор слева
            {
                g.setColour (green.withAlpha (alpha));
                g.fillEllipse (r.getX() + 8.0f, r.getCentreY() - 2.5f, 5.0f, 5.0f);
            }
            g.setColour ((on ? green.interpolatedWith (juce::Colours::white, 0.8f) : theme::text.withAlpha (hover ? 0.95f : 0.65f)).withMultipliedAlpha (alpha));
            g.drawText (label, r.withTrimmedLeft (20.0f), juce::Justification::centredLeft, false);
            pills.push_back ({ r, k, v });
            py += h + 4.0f;
        }
    }

    // тело на сцене — корабль или спутник (ассет библиотеки из раздела кораблей)
    bool isShip (int i) const
    {
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return lib.assets[(size_t) a].cat == celestial::Cat::Ship;
#endif
        juce::ignoreUnused (i);
        return false;
    }

    // тело на сцене — астероид (модель-камень из библиотеки)
    bool isRock (int i) const
    {
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return lib.assets[(size_t) a].rock;
#endif
        juce::ignoreUnused (i);
        return false;
    }

    // тело на сцене — чёрная дыра
    bool isHole (int i) const
    {
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return lib.assets[(size_t) a].hole;
#endif
        juce::ignoreUnused (i);
        return false;
    }

    // значок чёрной дыры: тёмный круг, яркое кольцо и наклонённый диск аккреции
    static void drawHoleIcon (juce::Graphics& g, juce::Rectangle<float> r, float alpha)
    {
        const auto c = r.getCentre();
        const float s = r.getWidth();
        const auto hot = juce::Colour (0xffffdc9a), cool = juce::Colour (0xffff5c14);
        juce::ColourGradient disc (hot.withAlpha (0.95f * alpha), c.x, c.y, cool.withAlpha (0.0f), c.x + s * 0.5f, c.y, true);
        disc.addColour (0.45, cool.withAlpha (0.75f * alpha));
        g.setGradientFill (disc);
        g.fillEllipse (c.x - s * 0.5f, c.y - s * 0.17f, s, s * 0.34f);
        g.setColour (hot.withAlpha (0.9f * alpha));
        g.drawEllipse (c.x - s * 0.22f, c.y - s * 0.22f, s * 0.44f, s * 0.44f, s * 0.035f);
        g.setColour (juce::Colours::black.withAlpha (alpha));
        g.fillEllipse (c.x - s * 0.19f, c.y - s * 0.19f, s * 0.38f, s * 0.38f);
        juce::ColourGradient front (hot.withAlpha (0.9f * alpha), c.x, c.y + s * 0.05f, cool.withAlpha (0.0f), c.x + s * 0.5f, c.y + s * 0.05f, true);
        g.setGradientFill (front);
        g.fillEllipse (c.x - s * 0.5f, c.y + s * 0.02f, s, s * 0.09f);
    }

    // какой камень у тела: 0 — пара, 1 — большой, 2 — малый (по ассету библиотеки)
    int rockVariant (int i) const
    {
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return lib.assets[(size_t) a].rocks >= 2 ? 0 : lib.assets[(size_t) a].id.endsWith ("_02") ? 2 : 1;
#endif
        juce::ignoreUnused (i);
        return 1;
    }

    // значок астероида: снимки настоящих камней библиотеки (assets3d/icons/drum_rock*.png). Чтобы камни в барабане
    // не были одинаковыми: свой снимок на вид камня, малый — мельче, и у каждого тела свой поворот (и отражение).
    static void drawRockIcon (juce::Graphics& g, juce::Rectangle<float> r, float alpha, int variant, int index)
    {
#if THREEBODY_FILAMENT
        static const juce::Image imgs[3] {
            juce::ImageFileFormat::loadFrom (S3DData::drum_rock_png, (size_t) S3DData::drum_rock_pngSize),
            juce::ImageFileFormat::loadFrom (S3DData::drum_rock_big_png, (size_t) S3DData::drum_rock_big_pngSize),
            juce::ImageFileFormat::loadFrom (S3DData::drum_rock_small_png, (size_t) S3DData::drum_rock_small_pngSize) };
        const auto& img = imgs[juce::jlimit (0, 2, variant)];
        if (img.isValid())
        {
            const juce::Graphics::ScopedSaveState state (g);
            const float k = variant == 2 ? 0.66f : variant == 1 ? 0.92f : 1.04f;
            const float side = r.getWidth() * k, sc = side / (float) img.getWidth();
            const float turn = variant == 0 ? ((index % 3) - 1) * 0.5f : (float) index * 1.13f;
            const bool flip = index % 2 == 1;
            g.setOpacity (alpha);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImageTransformed (img, juce::AffineTransform::translation (-(float) img.getWidth() * 0.5f, -(float) img.getHeight() * 0.5f)
                                             .scaled (flip ? -sc : sc, sc).rotated (turn).translated (r.getCentreX(), r.getCentreY()));
            return;
        }
#endif
        juce::ignoreUnused (variant, index);
        g.setColour (juce::Colour (0xff8a8f9c).withAlpha (alpha));
        g.fillEllipse (r.reduced (r.getWidth() * 0.2f));
    }

    // номер аппарата в библиотеке (spacecraft_NN) — у разных аппаратов разные значки
    int shipNumber (int i) const
    {
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok())
            if (const int a = scene.bodyAssetIndex (i); a >= 0 && a < (int) lib.assets.size())
                return lib.assets[(size_t) a].id.getTrailingIntValue();
#endif
        juce::ignoreUnused (i);
        return 0;
    }

    // Значки аппаратов, отличных от «обычного спутника» (его рисует drawShipIcon): зонд с тарелкой, шар с усами,
    // телескоп, станция, корабли. false — для этого номера своего значка нет.
    static bool drawCraftIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour tint, float alpha, int number)
    {
        if (number == 2 || number <= 0 || number > 11) return false;
        const juce::Graphics::ScopedSaveState state (g);
        const float s = r.getWidth();
        const auto c = r.getCentre();
        const auto metal = juce::Colour (0xffdfe6f6).withAlpha (alpha), dark = juce::Colour (0xff7d88a8).withAlpha (alpha);
        const auto blue = tint.interpolatedWith (juce::Colour (0xff3a67d8), 0.6f).withAlpha (alpha);
        const auto glow = juce::Colour (0xff4fe3a0).withAlpha (alpha), hot = juce::Colour (0xffffb45a).withAlpha (alpha);
        auto panel = [&] (float x, float y, float w, float h)
        {
            juce::ColourGradient pg (blue, x, y, juce::Colour (0xff16264f).withAlpha (alpha), x + w, y + h, false);
            g.setGradientFill (pg);
            g.fillRoundedRectangle (x, y, w, h, s * 0.015f);
        };
        auto hull = [&] (juce::Rectangle<float> b, float round)
        {
            juce::ColourGradient bg (metal, b.getX(), b.getY(), dark, b.getRight(), b.getBottom(), false);
            g.setGradientFill (bg);
            g.fillRoundedRectangle (b, round);
        };
        const float lw = juce::jmax (1.0f, s * 0.025f);
        switch (number)
        {
            case 3: // связной спутник: длинные панели крестом и маленький корпус
                g.addTransform (juce::AffineTransform::rotation (0.45f, c.x, c.y));
                panel (c.x - s * 0.44f, c.y - s * 0.07f, s * 0.30f, s * 0.14f);
                panel (c.x + s * 0.14f, c.y - s * 0.07f, s * 0.30f, s * 0.14f);
                hull ({ c.x - s * 0.13f, c.y - s * 0.13f, s * 0.26f, s * 0.26f }, s * 0.04f);
                g.setColour (glow); g.fillEllipse (c.x - s * 0.04f, c.y - s * 0.04f, s * 0.08f, s * 0.08f);
                break;
            case 4: // зонд: большая тарелка и длинная штанга
            {
                g.addTransform (juce::AffineTransform::rotation (-0.6f, c.x, c.y));
                g.setColour (dark); g.drawLine (c.x - s * 0.40f, c.y + s * 0.10f, c.x + s * 0.40f, c.y + s * 0.10f, lw);
                g.drawLine (c.x, c.y + s * 0.10f, c.x, c.y + s * 0.36f, lw);
                juce::Path dish;
                dish.addPieSegment (c.x - s * 0.30f, c.y - s * 0.40f, s * 0.60f, s * 0.60f, juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 3.0f, 0.0f);
                juce::ColourGradient dg (metal, c.x, c.y - s * 0.1f, dark, c.x, c.y + s * 0.2f, false);
                g.setGradientFill (dg); g.fillPath (dish);
                g.setColour (hot); g.fillEllipse (c.x + s * 0.34f, c.y + s * 0.06f, s * 0.08f, s * 0.08f);
                break;
            }
            case 7: // шар с четырьмя усами
            {
                g.setColour (metal.withMultipliedAlpha (0.85f));
                for (float a : { -0.55f, -0.2f, 0.2f, 0.55f })
                    g.drawLine (c.x - s * 0.05f, c.y, c.x - s * 0.05f + std::cos (a + 2.6f) * -s * 0.46f, c.y + std::sin (a) * s * 0.50f, lw * 0.8f);
                juce::ColourGradient bg (juce::Colours::white.withAlpha (alpha), c.x + s * 0.05f, c.y - s * 0.10f, dark, c.x + s * 0.30f, c.y + s * 0.22f, true);
                g.setGradientFill (bg);
                g.fillEllipse (c.x - s * 0.04f, c.y - s * 0.20f, s * 0.40f, s * 0.40f);
                break;
            }
            case 8: // телескоп: труба и две панели по бокам
                g.addTransform (juce::AffineTransform::rotation (-0.7f, c.x, c.y));
                panel (c.x - s * 0.40f, c.y - s * 0.16f, s * 0.20f, s * 0.32f);
                panel (c.x + s * 0.20f, c.y - s * 0.16f, s * 0.20f, s * 0.32f);
                hull ({ c.x - s * 0.15f, c.y - s * 0.36f, s * 0.30f, s * 0.72f }, s * 0.06f);
                g.setColour (juce::Colour (0xff10182c).withAlpha (alpha)); g.fillEllipse (c.x - s * 0.11f, c.y - s * 0.34f, s * 0.22f, s * 0.10f);
                break;
            case 9: // станция: длинная ферма, модули и четыре панели
                g.addTransform (juce::AffineTransform::rotation (0.25f, c.x, c.y));
                for (float sx : { -1.0f, 1.0f })
                    for (float sy : { -1.0f, 1.0f })
                        panel (c.x + sx * s * 0.30f - s * 0.07f, c.y + (sy < 0 ? -s * 0.34f : s * 0.08f), s * 0.14f, s * 0.26f);
                hull ({ c.x - s * 0.44f, c.y - s * 0.04f, s * 0.88f, s * 0.08f }, s * 0.02f);
                hull ({ c.x - s * 0.10f, c.y - s * 0.22f, s * 0.20f, s * 0.44f }, s * 0.05f);
                break;
            default: // корабли: корпус с носом, крылья или опоры, пламя сопла
            {
                g.addTransform (juce::AffineTransform::rotation (number == 10 ? 0.0f : 0.8f, c.x, c.y));
                const bool wings = number == 1 || number == 6, lander = number == 10, panels = number == 11;
                const float bw = (number == 1 ? 0.18f : 0.26f) * s, top = c.y - s * 0.40f, bot = c.y + s * 0.24f;
                if (! lander) { juce::ColourGradient fg (hot, c.x, bot, hot.withAlpha (0.0f), c.x, bot + s * 0.22f, false); g.setGradientFill (fg);
                                juce::Path fl; fl.addTriangle (c.x - bw * 0.35f, bot, c.x + bw * 0.35f, bot, c.x, bot + s * 0.22f); g.fillPath (fl); }
                if (wings) { juce::Path w; const float span = (number == 6 ? 0.42f : 0.30f) * s;
                             w.addTriangle (c.x, c.y - s * 0.08f, c.x - span, bot, c.x + span, bot); g.setColour (dark); g.fillPath (w); }
                if (panels) { panel (c.x - s * 0.44f, c.y - s * 0.02f, s * 0.26f, s * 0.12f); panel (c.x + s * 0.18f, c.y - s * 0.02f, s * 0.26f, s * 0.12f); }
                if (lander) { g.setColour (dark); for (float sx : { -1.0f, 1.0f }) g.drawLine (c.x + sx * bw * 0.4f, c.y + s * 0.10f, c.x + sx * s * 0.36f, c.y + s * 0.38f, lw * 1.2f); }
                juce::Path body;
                if (lander) body.addRoundedRectangle (c.x - s * 0.22f, c.y - s * 0.26f, s * 0.44f, s * 0.38f, s * 0.08f);
                else { body.startNewSubPath (c.x, top); body.quadraticTo (c.x + bw * 0.5f, top + s * 0.14f, c.x + bw * 0.5f, c.y - s * 0.10f);
                       body.lineTo (c.x + bw * 0.5f, bot); body.lineTo (c.x - bw * 0.5f, bot); body.lineTo (c.x - bw * 0.5f, c.y - s * 0.10f);
                       body.quadraticTo (c.x - bw * 0.5f, top + s * 0.14f, c.x, top); body.closeSubPath(); }
                juce::ColourGradient bg (metal, c.x - bw * 0.5f, top, dark, c.x + bw * 0.5f, bot, false);
                g.setGradientFill (bg); g.fillPath (body);
                g.setColour (number == 5 ? hot : tint.withAlpha (0.9f * alpha));
                g.fillRoundedRectangle (c.x - bw * 0.36f, c.y - s * 0.06f, bw * 0.72f, s * 0.05f, s * 0.02f);
                g.setColour (juce::Colour (0xff10182c).withAlpha (alpha)); g.fillEllipse (c.x - s * 0.045f, c.y - s * 0.22f, s * 0.09f, s * 0.09f);
                break;
            }
        }
        return true;
    }

    // значок спутника: корпус, две солнечные панели, тарелка антенны, огонёк
    static void drawShipIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour tint, float alpha)
    {
        const juce::Graphics::ScopedSaveState state (g);
        const float s = r.getWidth();
        g.addTransform (juce::AffineTransform::rotation (-0.5f, r.getCentreX(), r.getCentreY()));
        const auto c = r.getCentre();
        const auto metal = juce::Colour (0xffdfe6f6), dark = juce::Colour (0xff7d88a8);
        // панели
        for (float sgn : { -1.0f, 1.0f })
        {
            const juce::Rectangle<float> panel (c.x + sgn * s * 0.16f - (sgn < 0 ? s * 0.30f : 0.0f), c.y - s * 0.11f, s * 0.30f, s * 0.22f);
            juce::ColourGradient pg (tint.interpolatedWith (juce::Colour (0xff3a67d8), 0.6f).withAlpha (alpha), panel.getX(), panel.getY(),
                                     juce::Colour (0xff16264f).withAlpha (alpha), panel.getRight(), panel.getBottom(), false);
            g.setGradientFill (pg);
            g.fillRoundedRectangle (panel, s * 0.02f);
            g.setColour (juce::Colours::white.withAlpha (0.28f * alpha));
            for (int q = 1; q < 3; ++q) g.fillRect (juce::Rectangle<float> (panel.getX() + panel.getWidth() * (float) q / 3.0f - 0.4f, panel.getY(), 0.8f, panel.getHeight()));
            g.fillRect (juce::Rectangle<float> (panel.getX(), panel.getCentreY() - 0.4f, panel.getWidth(), 0.8f));
        }
        // корпус
        const juce::Rectangle<float> body (c.x - s * 0.12f, c.y - s * 0.17f, s * 0.24f, s * 0.34f);
        juce::ColourGradient bg (metal.withAlpha (alpha), body.getX(), body.getY(), dark.withAlpha (alpha), body.getRight(), body.getBottom(), false);
        g.setGradientFill (bg);
        g.fillRoundedRectangle (body, s * 0.05f);
        g.setColour (tint.withAlpha (0.85f * alpha));
        g.fillRoundedRectangle (body.getX() + s * 0.03f, body.getY() + s * 0.20f, body.getWidth() - s * 0.06f, s * 0.035f, s * 0.015f);
        // антенна: штанга и тарелка
        g.setColour (metal.withAlpha (alpha));
        g.drawLine (c.x, body.getY(), c.x, body.getY() - s * 0.12f, juce::jmax (1.0f, s * 0.025f));
        juce::Path dish;
        dish.addPieSegment (c.x - s * 0.11f, body.getY() - s * 0.25f, s * 0.22f, s * 0.22f, juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 3.0f, 0.0f);
        g.fillPath (dish);
        // огонёк
        g.setColour (juce::Colour (0xff4fe3a0).withAlpha (alpha));
        g.fillEllipse (c.x - s * 0.03f, body.getBottom() - s * 0.07f, s * 0.06f, s * 0.06f);
    }

    static void drawSpaceIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
    {
        // Space — поле вокруг центра сцены: вложенные орбиты под наклоном и точка в центре
        const float cx = r.getCentreX(), cy = r.getCentreY(), R = r.getWidth() * 0.5f;
        for (int q = 0; q < 3; ++q)
        {
            const float rr = R * (0.42f + 0.27f * (float) q);
            g.setColour (col.withMultipliedAlpha (0.9f - 0.25f * (float) q));
            g.drawEllipse (cx - rr, cy - rr * 0.42f, rr * 2, rr * 0.84f, 1.0f);
        }
        g.setColour (col);
        g.fillEllipse (cx - R * 0.09f, cy - R * 0.09f, R * 0.18f, R * 0.18f);
    }

    // Иконка тела: маленький шар с текстурой его ассета из сцены (свет справа — со стороны сцены, мягкая тень,
    // светящийся край цвета атмосферы); звезда — светится сама. Считается один раз на ассет.
    const juce::Image& iconFor (int i)
    {
        int asset = -1;
#if THREEBODY_FILAMENT
        asset = scene.bodyAssetIndex (i);
#endif
        auto& slot = icons[(size_t) juce::jlimit (0, tb::kMaxBodies - 1, i)];
        const auto tint = bodyTint (i);
        if (slot.image.isValid() && slot.asset == asset && slot.tint == tint) return slot.image;
        slot.asset = asset;
        slot.tint = tint;
        juce::Image tex;
        bool star = false;
#if THREEBODY_FILAMENT
        if (const auto& lib = celestial::Library::get(); lib.ok() && asset >= 0 && asset < (int) lib.assets.size())
        {
            const auto& A = lib.assets[(size_t) asset];
            star = A.cat == celestial::Cat::Star;
            if (A.cat != celestial::Cat::Ship && A.surface.existsAsFile())
                tex = juce::ImageFileFormat::loadFrom (A.surface).rescaled (512, 256, juce::Graphics::highResamplingQuality)
                          .convertedToFormat (juce::Image::ARGB);
        }
#endif
        const int S = 192;
        juce::Image out (juce::Image::ARGB, S, S, true);
        juce::Image::BitmapData dst (out, juce::Image::BitmapData::writeOnly);
        std::unique_ptr<juce::Image::BitmapData> src;
        if (tex.isValid()) src = std::make_unique<juce::Image::BitmapData> (tex, juce::Image::BitmapData::readOnly);
        const float Lx = 0.62f, Ly = 0.34f, Lz = 0.71f; // свет — справа сверху, чуть на зрителя
        const float tr = tint.getFloatRed(), tg = tint.getFloatGreen(), tb_ = tint.getFloatBlue();
        for (int py = 0; py < S; ++py)
            for (int px = 0; px < S; ++px)
            {
                const float nx = ((float) px + 0.5f) / (float) S * 2.0f - 1.0f, ny = 1.0f - ((float) py + 0.5f) / (float) S * 2.0f;
                const float r2 = nx * nx + ny * ny;
                if (r2 > 1.0f) { dst.setPixelColour (px, py, juce::Colours::transparentBlack); continue; }
                const float nz = std::sqrt (1.0f - r2);
                float cr = tr, cg = tg, cb = tb_;
                if (src != nullptr)
                {
                    const float lon = std::atan2 (nx, nz) + 0.9f, lat = std::asin (juce::jlimit (-1.0f, 1.0f, ny));
                    float u = lon / juce::MathConstants<float>::twoPi + 0.5f;
                    u -= std::floor (u);
                    const float v = 0.5f - lat / juce::MathConstants<float>::pi;
                    const auto c = src->getPixelColour (juce::jlimit (0, src->width - 1, (int) (u * (float) src->width)),
                                                        juce::jlimit (0, src->height - 1, (int) (v * (float) src->height)));
                    cr = c.getFloatRed(); cg = c.getFloatGreen(); cb = c.getFloatBlue();
                }
                const float rim = std::pow (1.0f - nz, 3.0f);
                if (star)
                {
                    const float k = 1.0f + 0.4f * nz;
                    cr = cr * k + 0.25f * rim; cg = cg * k + 0.14f * rim; cb = cb * k;
                }
                else
                {
                    const float ndl = nx * Lx + ny * Ly + nz * Lz;
                    const float diff = juce::jlimit (0.0f, 1.0f, (ndl + 0.12f) / 1.12f);
                    const float lit = 0.14f + 1.45f * diff * diff * (3.0f - 2.0f * diff);
                    const float atmo = rim * (0.12f + 0.88f * juce::jlimit (0.0f, 1.0f, ndl * 1.4f + 0.3f));
                    cr = cr * lit + tr * atmo * 1.2f; cg = cg * lit + tg * atmo * 1.2f; cb = cb * lit + tb_ * atmo * 1.2f;
                }
                const float edge = juce::jlimit (0.0f, 1.0f, (1.0f - std::sqrt (r2)) * (float) S * 0.5f); // сглаженный край
                dst.setPixelColour (px, py, juce::Colour::fromFloatRGBA (juce::jmin (1.0f, cr), juce::jmin (1.0f, cg), juce::jmin (1.0f, cb), edge));
            }
        slot.image = out;
        return slot.image;
    }

    void timerCallback() override
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const float dt = lastMs > 0 ? (float) juce::jlimit (0.0, 0.1, (now - lastMs) / 1000.0) : 0.016f;
        lastMs = now;
        if (++tick % 4 == 0) processor.copySnapshot (snap);
        const float target = (float) selectedItem();
        // плавный поворот барабана к выбранному: быстро трогается, мягко садится
        const float before = pos;
        pos += (target - pos) * (1.0f - std::exp (-dt * 9.0f));
        if (std::abs (target - pos) < 0.0015f) pos = target;
        if (std::abs (pos - before) > 0.0f || tick % 4 == 0) repaint();
    }

    ThreeBodyMidiProcessor& processor;
    SceneView& scene;
    SceneSnapshot snap;
    std::vector<Item> items;
    std::vector<Pill> pills;
    struct Icon { juce::Image image; int asset = -2; juce::Colour tint; };
    std::array<Icon, tb::kMaxBodies> icons;
    float pos = 0.0f, wheelAcc = 0.0f;
    double lastMs = 0;
    int tick = 0, hoverItem = -1, hoverPill = -1;
};
