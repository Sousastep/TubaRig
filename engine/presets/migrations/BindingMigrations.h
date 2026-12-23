// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/presets/PresetFile.h"

namespace tubarig::presets
{

/** The migrations of the bindings and of the visuals (the same blocks and wires), in order. Add a
    step as for the rig (RigMigrations.h): a new file, list it in bindings_v1_to_v2.cpp's lists, bump
    BindingModel / VisualModel::schemaVersion. */
const std::vector<Migration>& bindingMigrations();
const std::vector<Migration>& visualMigrations();

} // namespace tubarig::presets
