// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/presets/PresetFile.h"

namespace tubarig::presets
{

/** Every Performance migration, in order. Add a step: a new perf_vN_to_vN+1.cpp here, list it
    in PerformanceMigrations.cpp, bump Performance::schemaVersion, and keep a vN fixture. */
const std::vector<Migration>& performanceMigrations();

yup::Result perfV1ToV2 (yup::DynamicObject& root);
yup::Result perfV2ToV3 (yup::DynamicObject& root);

} // namespace tubarig::presets
