// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

// v8: Delay JB is the default Delay variant (first in the registry). A Delay saved with no
// variant meant Digital, so it gets Digital. (The app always writes the variant; this is for
// hand-written files.)
yup::Result rigV7ToV8 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = node.getProperty ("properties", {}).getDynamicObject();
        if (props == nullptr || node.getProperty ("type", {}).toString() != "Node")
            continue;
        if (props->getProperty ("type").toString() == "Delay" && props->getProperty ("variant").toString().isEmpty())
            props->setProperty ("variant", "Digital");
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
