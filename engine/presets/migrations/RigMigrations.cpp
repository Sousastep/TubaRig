// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

const std::vector<Migration>& rigMigrations()
{
    static const std::vector<Migration> all {
        { 1, "tag the file with \"kind\": \"rig\"", rigV1ToV2 },
        { 2, "DJ Filter Sweep: low-pass left, high-pass right (flip Sweep and Mod depth)", rigV2ToV3 },
    };
    return all;
}

} // namespace tubarig::presets
