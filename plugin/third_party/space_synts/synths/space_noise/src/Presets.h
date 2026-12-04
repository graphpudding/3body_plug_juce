#pragma once

#include "space/plugin/FactoryPreset.h"

#include <vector>

namespace space::noise_plugin
{
// Значения — по ID без префикса (см. Parameters.h).
std::vector<space::plugin::FactoryPreset> createSpaceNoisePresets();
} // namespace space::noise_plugin
