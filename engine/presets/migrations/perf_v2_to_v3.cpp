// SPDX-License-Identifier: GPL-2.0-or-later
#include "PerformanceMigrations.h"

namespace tubarig::presets
{

// v3 may hold the Visuals canvas (PLAN_VFX 14b). Older files have none, which is what leaving it
// out means; the version says that an older TubaRig, which would lose the visuals, can't read it.
yup::Result perfV2ToV3 (yup::DynamicObject&) { return yup::Result::ok(); }

} // namespace tubarig::presets
