#pragma once

#include <juce_core/juce_core.h>

#include <utility>
#include <vector>

namespace space::plugin
{

// Заводской пресет: имя + значения параметров в "человеческих" единицах
// (Гц, секунды, индекс варианта для выбора, 0/1 для переключателей).
// Параметры, которых нет в списке, сбрасываются к значениям по умолчанию —
// так пресет всегда звучит одинаково, независимо от того, что было до него.
struct FactoryPreset
{
    juce::String name;
    std::vector<std::pair<juce::String, float>> values;
};

} // namespace space::plugin
