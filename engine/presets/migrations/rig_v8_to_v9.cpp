// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigMigrations.h"

#include "engine/dsp/DelayFeedback.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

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

double paramValue (yup::var& node, const char* id, double fallback)
{
    if (auto* p = paramOf (node, id))
        return static_cast<double> (p->getProperty ("value"));
    return fallback;
}

struct OldFeedback
{
    const char* variant;
    double def, max;  // the old default (% of linear gain) and what the loop clamped it to
};
constexpr OldFeedback oldFeedback[] = {
    { "Digital", 40.0, 120.0 }, { "BBD", 55.0, 110.0 }, { "Reverse", 40.0, 95.0 }, { "Freq-shift spiral", 70.0, 98.0 }, { "Dub", 60.0, 95.0 },
};
} // namespace

// v9: every Delay variant takes Delay JB's feedback law: Feedback 0..100 % on the patch's curve
// (-12..0 dB, a quadratic fall to silence) times Bar boost (default 4.5 dB per bar). Their old
// Feedback was a linear gain in % (up to 120 / 110 / 95 / 98 / 95 %): it becomes the % on the
// curve with the same gain (100 % for a gain of 1 or more), and Bar boost 0, so old rigs play as
// before. Dub's wet was normalised by its loop gain (0.72 sqrt (1 - fb^2)); it is now a fixed
// 0.576, so its Out trim takes the difference.
yup::Result rigV8ToV9 (yup::DynamicObject& root)
{
    const auto rig = root.getProperty ("rig");
    auto* nodes = rig.getProperty ("children", {}).getArray();
    if (nodes == nullptr)
        return yup::Result::ok();

    for (auto& node : *nodes)
    {
        auto* props = propertiesOf (node);
        if (props == nullptr || node.getProperty ("type", {}).toString() != "Node" || props->getProperty ("type").toString() != "Delay")
            continue;
        const auto variant = props->getProperty ("variant").toString();
        for (const auto& old : oldFeedback)
        {
            if (variant != old.variant)
                continue;
            const double g = std::clamp (paramValue (node, "feedback", old.def), 0.0, old.max) * 0.01;
            setParam (node, "feedback", delayfb::percentFor (g));
            setParam (node, "bar_boost_db", 0.0);
            if (variant == "Dub")
            {
                const double oldLevel = std::sqrt (std::max (1.0 - g * g, 0.0025)) / 0.8;  // old norm / the new fixed level
                const double trim = paramValue (node, "trim_out", 0.0) + 20.0 * std::log10 (oldLevel);
                setParam (node, "trim_out", std::clamp (trim, -24.0, 24.0));
            }
        }
    }
    return yup::Result::ok();
}

} // namespace tubarig::presets
