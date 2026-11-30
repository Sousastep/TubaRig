// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

// v2 tags every preset with its kind, so loading a Bindings or Performance file as a Rig
// (Step 5c) gives a clear error instead of a schema failure. v1 files were always Rigs.
yup::Result rigV1ToV2 (yup::DynamicObject& root)
{
    root.setProperty ("kind", "rig");
    return yup::Result::ok();
}

} // namespace tubarig::presets
