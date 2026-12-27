// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <algorithm>
#include <cmath>

namespace tubarig::presets
{

// v13: Sampler's Roll had a list of its own (Off, 1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T), so the note
// length a SubdivMap sent it meant another one. It has the table every `subdiv` has now, then Off.
// A saved Roll keeps its length; one not saved was Off, which is still the default.
yup::Result rigV12ToV13 (yup::DynamicObject& root)
{
    static constexpr int newIndex[] = { 19, 4, 5, 6, 7, 14, 15 };  // the table as of v13
    const auto* children = root.getProperty ("rig").getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    for (const auto& node : *children)
    {
        if (node.getProperty ("type", {}).toString() != "Node"
            || node.getProperty ("properties", {}).getProperty ("type", {}).toString() != "Sampler")
            continue;
        if (const auto* params = node.getProperty ("children", {}).getArray())
            for (const auto& param : *params)
                if (auto* p = param.getProperty ("properties", {}).getDynamicObject();
                    p != nullptr && param.getProperty ("type", {}).toString() == "Param" && p->getProperty ("id").toString() == "roll")
                    p->setProperty ("value", static_cast<double> (newIndex[std::clamp (static_cast<int> (std::lround (static_cast<double> (p->getProperty ("value")))), 0, 6)]));
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
