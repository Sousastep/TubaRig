// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

// v4 splits Filter SVF out into its own type, Multimode Filter (the only filter with LP/BP/HP/Notch),
// and JB LPF becomes the default Filter variant. Every Filter whose variant is SVF, or unset (then
// the default, SVF), becomes a Multimode Filter with the same id, params, files and cords.
yup::Result rigV3ToV4 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");  // missing: the reader reports it
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = node.getProperty ("properties", {}).getDynamicObject();
        if (props == nullptr || props->getProperty ("type").toString() != "Filter")
            continue;
        const auto variant = props->getProperty ("variant").toString();
        if (variant.isNotEmpty() && variant != "SVF")
            continue;
        props->setProperty ("type", "Multimode Filter");
        props->setProperty ("variant", "");
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
