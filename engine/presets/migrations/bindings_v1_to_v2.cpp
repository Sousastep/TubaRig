// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingMigrations.h"

#include <memory>
#include <set>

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

constexpr const char* what = "EngineInput is_playing becomes GateState open (the first Noise Gate)";
} // namespace

const std::vector<Migration>& bindingMigrations()
{
    static const std::vector<Migration> all { { 1, what, [] (yup::DynamicObject& root) { return isPlayingToGateState (root, "bindings"); } } };
    return all;
}

const std::vector<Migration>& visualMigrations()
{
    static const std::vector<Migration> all { { 1, what, [] (yup::DynamicObject& root) { return isPlayingToGateState (root, "visuals"); } } };
    return all;
}

} // namespace tubarig::presets
