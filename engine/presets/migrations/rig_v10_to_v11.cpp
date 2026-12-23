// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <set>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }
} // namespace

// v11: Env Follower lost Source (Tuba | Sidechain): it follows its inlet when a cord feeds it, else
// the tuba. One set to Tuba (the default) ignored its cords, so those go. One set to Sidechain with
// nothing wired was silent and follows the tuba now.
yup::Result rigV10ToV11 (yup::DynamicObject& root)
{
    auto* children = root.getProperty ("rig").getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    std::set<yup::String> followsTuba;
    for (auto& node : *children)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr || props->getProperty ("type").toString() != "Env Follower")
            continue;
        bool sidechain = false;
        if (auto* params = node.getProperty ("children", {}).getArray())
            for (int i = params->size(); --i >= 0;)
                if (auto* p = propertiesOf ((*params)[i]); p != nullptr && p->getProperty ("id").toString() == "source")
                {
                    sidechain = static_cast<double> (p->getProperty ("value")) >= 0.5;
                    params->remove (i);
                }
        if (! sidechain)
            followsTuba.insert (props->getProperty ("id").toString());
    }
    for (int i = children->size(); --i >= 0;)
        if (auto* p = propertiesOf ((*children)[i]); p != nullptr && (*children)[i].getProperty ("type", {}).toString() == "Cord"
                                                     && followsTuba.count (p->getProperty ("to").toString()) != 0)
            children->remove (i);
    return yup::Result::ok();
}

} // namespace tubarig::presets
