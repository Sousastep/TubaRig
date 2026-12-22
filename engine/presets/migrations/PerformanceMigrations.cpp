// SPDX-License-Identifier: GPL-2.0-or-later
#include "PerformanceMigrations.h"

namespace tubarig::presets
{

const std::vector<Migration>& performanceMigrations()
{
    static const std::vector<Migration> all {
        { 1, "add the \"tempo\" defaults (120 BPM, 4/4, no swing, Link off)", perfV1ToV2 },
        { 2, "nothing to add: a file without \"visuals\" has an empty Visuals canvas", perfV2ToV3 },
    };
    return all;
}

} // namespace tubarig::presets
