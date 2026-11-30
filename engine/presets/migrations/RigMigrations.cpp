// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

const std::vector<Migration>& rigMigrations()
{
    static const std::vector<Migration> all {
        { 1, "tag the file with \"kind\": \"rig\"", rigV1ToV2 },
    };
    return all;
}

} // namespace tubarig::presets
