// SPDX-License-Identifier: GPL-2.0-or-later
#include "PerformanceMigrations.h"

namespace tubarig::presets
{

// v2 adds the tempo defaults a Performance applies when it loads (PLAN_TEMPO §1.8). A v1
// file had none, so it gets the engine's own defaults: 120 BPM, 4/4, straight, Link off.
yup::Result perfV1ToV2 (yup::DynamicObject& root)
{
    auto* performance = root.getProperty ("performance").getDynamicObject();
    if (performance == nullptr)
        return yup::Result::fail ("performance: not an object");

    auto tempo = std::make_unique<yup::DynamicObject>();
    tempo->setProperty ("bpm", 120.0);
    tempo->setProperty ("beatsPerBar", 4);
    tempo->setProperty ("swing", 0.0);
    tempo->setProperty ("linkEnabled", false);
    performance->setProperty ("tempo", yup::var (tempo.release()));
    return yup::Result::ok();
}

} // namespace tubarig::presets
