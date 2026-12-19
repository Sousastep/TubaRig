// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <cmath>
#include <memory>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

void addParam (yup::Array<yup::var>& children, const char* id, double value)
{
    auto param = std::make_unique<yup::DynamicObject>();
    auto pp = std::make_unique<yup::DynamicObject>();
    pp->setProperty ("id", id);
    pp->setProperty ("value", value);
    param->setProperty ("type", "Param");
    param->setProperty ("properties", yup::var (pp.release()));
    children.add (yup::var (param.release()));
}
} // namespace

// v10: Crossfade A/B's Fade mode (Equal power | Linear | JB) becomes Fade A and Fade B (Equal
// power | Linear each): Equal power both, Linear both, and JB A Linear, B Equal power (JB's B
// was sqrt (p); it is now sin (p x 90 degrees)). A file that leaves Fade mode at its default
// (Equal power) needs nothing: both default to Equal power.
yup::Result rigV9ToV10 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr || props->getProperty ("type").toString() != "Crossfade")
            continue;
        auto* children = node.getProperty ("children", {}).getArray();
        if (children == nullptr)
            continue;
        for (int i = children->size(); --i >= 0;)
        {
            auto* p = propertiesOf ((*children)[i]);
            if (p == nullptr || (*children)[i].getProperty ("type", {}).toString() != "Param" || p->getProperty ("id").toString() != "fade_mode")
                continue;
            const int mode = static_cast<int> (std::lround (static_cast<double> (p->getProperty ("value"))));
            children->remove (i);
            if (mode == 1)
            {
                addParam (*children, "fade_a", 1.0);
                addParam (*children, "fade_b", 1.0);
            }
            else if (mode == 2)
                addParam (*children, "fade_a", 1.0);
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
