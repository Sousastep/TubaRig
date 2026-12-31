// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/graph/BoundParams.h"

#include "engine/bindings/TargetParams.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>

namespace tubarig
{

namespace
{
struct Found
{
    std::string node;
    const ParamSpec* spec = nullptr;
};

std::string text (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }

const CatalogEntry* entryOf (const yup::DataTree& node)
{
    return findCatalogEntry (text (node, ids::type), text (node, ids::variant));
}

const ParamSpec* findSpec (const CatalogEntry* entry, const std::string& paramId, bool orRole)
{
    if (entry == nullptr)
        return nullptr;
    for (const auto& s : entry->params)
        if (paramId == s.id)
            return &s;
    if (orRole)
        for (const auto& s : entry->params)
            if (paramId == s.role)
                return &s;
    return nullptr;
}

/** resolveTarget() (BindingProgram.cpp) on the model instead of compiled nodes. */
Found resolve (const RigModel& rig, const std::string& nodeId, const std::string& paramId, const std::string& type)
{
    if (const auto node = rig.findNode (yup::String (nodeId)); node.isValid())
        if (const auto* spec = findSpec (entryOf (node), paramId, false))
            return { nodeId, spec };
    if (type.empty())
        return {};

    // The first block of that type in signal order: one no other candidate feeds
    std::vector<Found> candidates;
    const auto& tree = rig.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto node = tree.getChild (i); node.getType() == ids::Node && text (node, ids::type) == type)
            if (const auto* spec = findSpec (entryOf (node), paramId, true))
                candidates.push_back ({ text (node, ids::id), spec });
    for (const auto& c : candidates)
        if (std::none_of (candidates.begin(), candidates.end(), [&] (const Found& other)
                          { return other.node != c.node && edits::reaches (rig, other.node, c.node); }))
            return c;
    return {};
}

float savedValue (const RigModel& rig, const Found& f)
{
    const auto node = rig.findNode (yup::String (f.node));
    for (int i = 0; i < node.getNumChildren(); ++i)
        if (const auto p = node.getChild (i); p.getType() == ids::Param && text (p, ids::id) == f.spec->id)
            return static_cast<float> (static_cast<double> (p.getProperty (ids::value)));
    return f.spec->def;
}
} // namespace

std::vector<TargetParam> missingParams (const RigModel& rig, const BindingSettings& target)
{
    auto all = targetParams (target);
    all.erase (std::remove_if (all.begin(), all.end(), [&rig] (const TargetParam& p) { return resolve (rig, p.node, p.param, p.type).spec != nullptr; }), all.end());
    return all;
}

std::vector<Engine::BoundParam> boundParamsOf (const RigModel& rig, const BindingModel& bindings)
{
    std::vector<Engine::BoundParam> bound;
    for (const auto& block : BindingDescription::fromModel (bindings).blocks)
    {
        if (block.type != "Target")
            continue;
        for (const auto& target : targetParams (block.settings))
        {
            const auto found = resolve (rig, target.node, target.param, target.type);
            if (found.spec == nullptr)
                continue;
            const auto same = std::find_if (bound.begin(), bound.end(), [&] (const auto& b) { return b.node == found.node && b.param == found.spec->id; });
            if (same != bound.end())
            {
                same->targets.push_back (block.id);
                continue;
            }
            Engine::BoundParam b;
            b.node = found.node;
            b.param = found.spec->id;
            b.name = found.spec->name;
            b.unit = found.spec->unit;
            b.value = savedValue (rig, found);
            b.normalized = toNormalized (*found.spec, b.value);
            b.off = isOff (*found.spec, b.value);
            b.targets.push_back (block.id);
            bound.push_back (std::move (b));
        }
    }
    return bound;
}

} // namespace tubarig
