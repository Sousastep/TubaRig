// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }
} // namespace

// v3 flips DJ Filter Sweep to low-pass left, high-pass right (Pioneer DJM, like DJ Filter JB).
// Older rigs keep their sound: on every DJ Filter whose variant is Sweep (or unset, then the
// default), Sweep and Mod depth change sign, and an unset variant is pinned to Sweep (JB is
// the default since v3). Mod depth is written even when the file left it
// at its default (+50 %), since the default now means the other direction.
yup::Result rigV2ToV3 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");  // missing: the reader reports it
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr || props->getProperty ("type").toString() != "DJ Filter")
            continue;
        const auto variant = props->getProperty ("variant").toString();
        if (variant.isNotEmpty() && variant != "Sweep")
            continue;
        props->setProperty ("variant", "Sweep");  // unset now means JB, the new default

        auto* children = node.getProperty ("children", {}).getArray();
        if (children == nullptr)
        {
            node.getDynamicObject()->setProperty ("children", yup::Array<yup::var>());
            children = node.getProperty ("children", {}).getArray();
        }
        bool sawModDepth = false;
        for (auto& child : *children)
        {
            auto* p = propertiesOf (child);
            if (p == nullptr || child.getProperty ("type", {}).toString() != "Param")
                continue;
            const auto id = p->getProperty ("id").toString();
            if (id == "sweep" || id == "mod_depth")
            {
                p->setProperty ("value", -static_cast<double> (p->getProperty ("value")));
                sawModDepth = sawModDepth || id == "mod_depth";
            }
        }
        if (! sawModDepth)
        {
            auto param = std::make_unique<yup::DynamicObject>();
            auto pp = std::make_unique<yup::DynamicObject>();
            pp->setProperty ("id", "mod_depth");
            pp->setProperty ("value", -50.0);
            param->setProperty ("type", "Param");
            param->setProperty ("properties", yup::var (pp.release()));
            children->add (yup::var (param.release()));
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
