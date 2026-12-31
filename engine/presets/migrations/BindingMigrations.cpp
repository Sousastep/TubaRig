// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingMigrations.h"

#include "RigMigrations.h"

#include <memory>
#include <set>
#include <vector>

namespace tubarig::presets
{

namespace
{
yup::DynamicObject* propertiesOf (const yup::var& tree) { return tree.getProperty ("properties", {}).getDynamicObject(); }

yup::var object (const char* type, std::initializer_list<std::pair<const char*, yup::var>> properties)
{
    auto p = std::make_unique<yup::DynamicObject>();
    for (const auto& [key, value] : properties)
        p->setProperty (key, value);
    auto o = std::make_unique<yup::DynamicObject>();
    o->setProperty ("type", type);
    o->setProperty ("properties", yup::var (p.release()));
    o->setProperty ("children", yup::Array<yup::var>());
    return yup::var (o.release());
}

// v2: EngineInput lost `is_playing`; GateState's `open` is its stand-in. The file doesn't say which
// Noise Gate, so none is named: the first in the rig is read (node_type). The trigger outlet (a note
// starts) becomes an Edge's rise after it.
yup::Result isPlayingToGateState (yup::DynamicObject& root, const char* payload)
{
    auto* children = root.getProperty (payload).getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    std::set<yup::String> ids, changed;
    for (auto& c : *children)
        if (auto* p = propertiesOf (c); p != nullptr && c.getProperty ("type", {}).toString() == "Block")
        {
            ids.insert (p->getProperty ("id").toString());
            if (p->getProperty ("type").toString() != "EngineInput" || p->getProperty ("signal").toString() != "is_playing")
                continue;
            p->setProperty ("type", "GateState");
            p->removeProperty ("signal");
            p->setProperty ("node_type", "Noise Gate");
            changed.insert (p->getProperty ("id").toString());
        }

    for (const auto& id : changed)
    {
        yup::String edge;
        double x = 0.0, y = 0.0;
        for (int i = 0; i < children->size(); ++i)
        {
            auto* p = propertiesOf ((*children)[i]);
            if (p == nullptr)
                continue;
            if (p->getProperty ("id").toString() == id)
            {
                x = p->getProperty ("x");
                y = p->getProperty ("y");
            }
            if ((*children)[i].getProperty ("type", {}).toString() != "Wire" || p->getProperty ("from").toString() != id
                || static_cast<int> (p->getProperty ("fromPort")) != 1)
                continue;
            if (edge.isEmpty())
                for (edge = id + " starts"; ids.count (edge) != 0;)
                    edge += "2";
            p->setProperty ("from", edge);
            p->setProperty ("fromPort", 0);
        }
        if (edge.isEmpty())
            continue;
        ids.insert (edge);
        children->add (object ("Block", { { "id", edge }, { "type", "Edge" }, { "x", x + 90.0 }, { "y", y + 45.0 } }));
        children->add (object ("Wire", { { "from", id }, { "fromPort", 0 }, { "to", edge }, { "toPort", 0 } }));
    }
    return yup::Result::ok();
}

// Bindings v3: a Drum Sampler's pads are Samplers of their own (rig v12). `padN` and `padN_...` were
// its params alone, so a Target on one is known by them (old files don't always say the node's type).
yup::Result drumPadsToSamplers (yup::DynamicObject& root)
{
    auto* children = root.getProperty ("bindings").getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();
    for (auto& c : *children)
    {
        auto* p = propertiesOf (c);
        if (p == nullptr || p->getProperty ("type").toString() != "Target")
            continue;
        const auto param = p->getProperty ("param").toString(), type = p->getProperty ("node_type").toString();
        if (type.isNotEmpty() && type != "Drum Sampler")
            continue;
        const int pad = param.startsWith ("pad") ? param.substring (3, 4).getIntValue() - 1 : -1;
        if (pad >= 0 && pad < 4)
        {
            p->setProperty ("node", p->getProperty ("node").toString() + drumSamplerPadSuffix (pad));
            p->setProperty ("param", param.length() == 4 ? yup::String ("pad") : param.substring (5));
        }
        else if (type.isEmpty())
            continue;
        p->setProperty ("node_type", "Sampler");
    }
    return yup::Result::ok();
}

// Bindings v4: for one day (2026-12-30) a Target could move several params, the others listed in its
// `also` ("delay2.hp_hz (Delay); delay3.hp_hz (Delay)"). Each is a Target of its own again, below the
// first, with the same settings and the same wire.
yup::Result groupedTargetsToSingles (yup::DynamicObject& root)
{
    auto* children = root.getProperty ("bindings").getProperty ("children", {}).getArray();
    if (children == nullptr)
        return yup::Result::ok();

    std::set<yup::String> ids;
    for (auto& c : *children)
        if (auto* p = propertiesOf (c); p != nullptr && c.getProperty ("type", {}).toString() == "Block")
            ids.insert (p->getProperty ("id").toString());

    const int count = children->size();  // those added below have no `also`
    for (int i = 0; i < count; ++i)
    {
        const auto tree = (*children)[i];
        auto* p = propertiesOf (tree);
        if (p == nullptr || p->getProperty ("type").toString() != "Target" || ! p->hasProperty ("also"))
            continue;
        const auto id = p->getProperty ("id").toString();
        auto rest = p->getProperty ("also").toString();
        p->removeProperty ("also");

        std::vector<yup::var> wires;  // those into it, for each of the others too
        for (int k = 0; k < count; ++k)
            if (auto* w = propertiesOf ((*children)[k]); w != nullptr && (*children)[k].getProperty ("type", {}).toString() == "Wire"
                                                         && w->getProperty ("to").toString() == id)
                wires.push_back ((*children)[k]);

        for (int n = 1; rest.isNotEmpty();)
        {
            const auto entry = rest.upToFirstOccurrenceOf (";", false, false).trim();
            rest = rest.fromFirstOccurrenceOf (";", false, false);
            const auto name = entry.upToFirstOccurrenceOf (" (", false, false);
            const auto type = entry.fromFirstOccurrenceOf (" (", false, false).upToLastOccurrenceOf (")", false, false);
            const auto node = name.upToLastOccurrenceOf (".", false, false).trim(), param = name.fromLastOccurrenceOf (".", false, false).trim();
            if (! name.containsChar ('.') || node.isEmpty() || param.isEmpty())
                continue;

            yup::String newId;
            for (int k = 2; newId.isEmpty() || ids.count (newId) != 0; ++k)
                newId = "target" + yup::String (k);
            ids.insert (newId);

            auto block = object ("Block", {});
            auto* q = propertiesOf (block);
            for (const auto& property : p->getProperties())
                if (property.name.toString() != "focus_key")
                    q->setProperty (property.name, property.value);
            q->setProperty ("id", newId);
            q->setProperty ("node", node);
            q->setProperty ("param", param);
            q->setProperty ("node_type", type);
            q->setProperty ("y", static_cast<double> (p->getProperty ("y")) + 45.0 * n++);
            children->add (block);
            for (const auto& w : wires)
            {
                const auto* from = propertiesOf (w);
                children->add (object ("Wire", { { "from", from->getProperty ("from") }, { "fromPort", from->getProperty ("fromPort") },
                                                 { "to", newId }, { "toPort", from->getProperty ("toPort") } }));
            }
        }
    }
    return yup::Result::ok();
}

constexpr const char* what = "EngineInput is_playing becomes GateState open (the first Noise Gate)";
} // namespace

const std::vector<Migration>& bindingMigrations()
{
    static const std::vector<Migration> all { { 1, what, [] (yup::DynamicObject& root) { return isPlayingToGateState (root, "bindings"); } },
                                               { 2, "Targets on a Drum Sampler's pads move to the four Samplers", drumPadsToSamplers },
                                               { 3, "A Target that moved several params becomes one Target each", groupedTargetsToSingles } };
    return all;
}

const std::vector<Migration>& visualMigrations()
{
    static const std::vector<Migration> all { { 1, what, [] (yup::DynamicObject& root) { return isPlayingToGateState (root, "visuals"); } } };
    return all;
}

} // namespace tubarig::presets
