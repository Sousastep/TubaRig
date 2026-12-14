// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

// v6 drops variant names that repeated their type ("Noise Gate Gate", "Env Follower Follower",
// "Pitch Shifter Shifter", "Bitcrusher Pitch-hold crush"). Single-variant types lose the variant;
// Pitch Shifter Shifter becomes Two-tap; Bitcrusher's variant becomes Pitch-hold.
yup::Result rigV5ToV6 (yup::DynamicObject& root)
{
    struct Rename
    {
        const char* type;
        const char* from;
        const char* to;
    };
    static constexpr Rename renames[] = {
        { "Noise Gate", "Gate", "" },
        { "Env Follower", "Follower", "" },
        { "Pitch Shifter", "Shifter", "Two-tap" },
        { "Bitcrusher", "Pitch-hold crush", "Pitch-hold" },
    };

    const auto rig = root.getProperty ("rig");  // missing: the reader reports it
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = node.getProperty ("properties", {}).getDynamicObject();
        if (props == nullptr)
            continue;
        const auto type = props->getProperty ("type").toString();
        const auto variant = props->getProperty ("variant").toString();
        for (const auto& r : renames)
            if (type == r.type && variant == r.from)
                props->setProperty ("variant", yup::String (r.to));
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
