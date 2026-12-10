#pragma once

// Шрифт интерфейса: Quicksand (округлый гротеск, SIL Open Font License — assets3d/fonts/Quicksand-OFL.txt),
// вшит в плагин — одинаковый на macOS и Windows. theme::font — для своих подписей; всё остальное (кнопки, списки,
// подписи панели) получает его через ThemeLookAndFeel::getTypefaceForFont.

#include <JuceHeader.h>
#if THREEBODY_FILAMENT
 #include "Scene3DData.h"
#endif

namespace theme {

enum class Weight { Light = 0, Regular, Medium, Bold };

inline juce::Typeface::Ptr typeface (Weight w)
{
#if THREEBODY_FILAMENT
    static const juce::Typeface::Ptr faces[4] {
        juce::Typeface::createSystemTypefaceFor (S3DData::QuicksandLight_ttf, (size_t) S3DData::QuicksandLight_ttfSize),
        juce::Typeface::createSystemTypefaceFor (S3DData::QuicksandRegular_ttf, (size_t) S3DData::QuicksandRegular_ttfSize),
        juce::Typeface::createSystemTypefaceFor (S3DData::QuicksandMedium_ttf, (size_t) S3DData::QuicksandMedium_ttfSize),
        juce::Typeface::createSystemTypefaceFor (S3DData::QuicksandBold_ttf, (size_t) S3DData::QuicksandBold_ttfSize) };
    return faces[(int) w];
#else
    juce::ignoreUnused (w);
    return {};
#endif
}

inline juce::Font font (float height, Weight w = Weight::Regular, float kerning = 0.0f)
{
    if (auto t = typeface (w))
        return juce::Font (juce::FontOptions (t).withHeight (height).withKerningFactor (kerning));
    return juce::Font (juce::FontOptions (height, w == Weight::Bold ? juce::Font::bold : juce::Font::plain).withKerningFactor (kerning));
}

} // namespace theme
