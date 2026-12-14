// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include <cmath>
#include <memory>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

/** The node's Param with this id (nullptr when the file leaves it at its default). */
yup::DynamicObject* paramOf (yup::var& node, const char* id)
{
    if (auto* children = node.getProperty ("children", {}).getArray())
        for (auto& child : *children)
            if (auto* p = propertiesOf (child); p != nullptr && child.getProperty ("type", {}).toString() == "Param"
                                                 && p->getProperty ("id").toString() == id)
                return p;
    return nullptr;
}

void setParam (yup::var& node, const char* id, double value)
{
    if (auto* p = paramOf (node, id))
    {
        p->setProperty ("value", value);
        return;
    }
    auto* children = node.getProperty ("children", {}).getArray();
    if (children == nullptr)
    {
        node.getDynamicObject()->setProperty ("children", yup::Array<yup::var>());
        children = node.getProperty ("children", {}).getArray();
    }
    auto param = std::make_unique<yup::DynamicObject>();
    auto pp = std::make_unique<yup::DynamicObject>();
    pp->setProperty ("id", id);
    pp->setProperty ("value", value);
    param->setProperty ("type", "Param");
    param->setProperty ("properties", yup::var (pp.release()));
    children->add (yup::var (param.release()));
}
} // namespace

// v7:
// - LFO Classic's Retrigger was Off|Onset|Play start|Bar|Beat; it is now Off|Every|Once|Onset|
//   Play start, with Retrig grid 1/4|1/2|Bar. Onset and Play start move; Bar becomes Every on
//   a Bar grid, Beat Every on a 1/4 grid (a beat is a quarter note).
// - Metronome has no bypass (Active does it): a bypassed Metronome becomes Active off.
yup::Result rigV6ToV7 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");  // missing: the reader reports it
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr)
            continue;
        const auto type = props->getProperty ("type").toString();
        const auto variant = props->getProperty ("variant").toString();

        if (type == "LFO" && (variant.isEmpty() || variant == "Classic"))
        {
            auto* r = paramOf (node, "retrigger");
            if (r == nullptr)
                continue;
            switch (static_cast<int> (std::lround (static_cast<double> (r->getProperty ("value")))))
            {
                case 1: r->setProperty ("value", 3.0); break;  // Onset
                case 2: r->setProperty ("value", 4.0); break;  // Play start
                case 3:
                    r->setProperty ("value", 1.0);
                    setParam (node, "retrig_grid", 2.0);  // Bar
                    break;
                case 4:
                    r->setProperty ("value", 1.0);
                    setParam (node, "retrig_grid", 0.0);  // 1/4
                    break;
                default: break;
            }
        }
        else if (type == "Metronome")
        {
            auto* b = paramOf (node, "bypass");
            if (b != nullptr && static_cast<double> (b->getProperty ("value")) >= 0.5)
            {
                b->setProperty ("value", 0.0);
                setParam (node, "active", 0.0);
            }
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
