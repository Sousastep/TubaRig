// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/presets/PresetFile.h"

namespace tubarig::presets
{

/** Every Rig migration, in order. Add a step: a new rig_vN_to_vN+1.cpp here, list it in
    RigMigrations.cpp, bump RigModel::schemaVersion, and add a vN fixture test. */
const std::vector<Migration>& rigMigrations();

yup::Result rigV1ToV2 (yup::DynamicObject& root);
yup::Result rigV2ToV3 (yup::DynamicObject& root);
yup::Result rigV3ToV4 (yup::DynamicObject& root);
yup::Result rigV4ToV5 (yup::DynamicObject& root);
yup::Result rigV5ToV6 (yup::DynamicObject& root);
yup::Result rigV6ToV7 (yup::DynamicObject& root);
yup::Result rigV7ToV8 (yup::DynamicObject& root);
yup::Result rigV8ToV9 (yup::DynamicObject& root);
yup::Result rigV9ToV10 (yup::DynamicObject& root);
yup::Result rigV10ToV11 (yup::DynamicObject& root);
yup::Result rigV11ToV12 (yup::DynamicObject& root);
yup::Result rigV12ToV13 (yup::DynamicObject& root);

/** What v12 puts after a Drum Sampler's id for its pad 0..3 ("" for the kick). */
const char* drumSamplerPadSuffix (int pad);

} // namespace tubarig::presets
