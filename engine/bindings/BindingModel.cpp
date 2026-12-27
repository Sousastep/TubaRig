// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingModel.h"

#include "engine/graph/FocusKeys.h"
#include "engine/presets/PresetFile.h"
#include "engine/presets/migrations/BindingMigrations.h"
#include "engine/visuals/VisualBlocks.h"

#include <set>

namespace tubarig
{

const presets::Kind& BindingModel::presetKind()
{
    static const presets::Kind kind { "bindings", schemaVersion, presets::bindingMigrations() };
    return kind;
}

const presets::Kind& VisualModel::presetKind()
{
    static const presets::Kind kind { "visuals", schemaVersion, presets::visualMigrations() };
    return kind;
}

std::uint64_t VisualModel::getSeed() const
{
    return static_cast<std::uint64_t> (getTree().getProperty ("seed", 1).toString().getLargeIntValue());
}

BindingModel::BindingModel (Canvas c)
    : canvas (c)
    , tree (c == Canvas::visuals ? bids::Visuals : bids::Bindings)
{
}

const presets::Kind& BindingModel::kind() const
{
    return canvas == Canvas::visuals ? VisualModel::presetKind() : presetKind();
}

yup::Result BindingModel::fromJsonString (const yup::String& json, BindingModel& result)
{
    yup::var payload;
    if (auto r = presets::read (json, result.kind(), payload); r.failed())
        return r;
    BindingModel model (result.canvas);
    model.tree = yup::DataTree::fromJson (payload);
    if (auto r = model.validate(); r.failed())
        return r;
    result.tree = model.tree;
    result.undoManager.clear();
    return yup::Result::ok();
}

yup::Result BindingModel::loadFromFile (const yup::File& file, BindingModel& result)
{
    if (! file.existsAsFile())
        return yup::Result::fail ("no such file: " + file.getFullPathName());
    return fromJsonString (file.loadFileAsString(), result);
}

yup::String BindingModel::toJsonString() const
{
    return presets::write (kind(), tree.createJson());
}

yup::Result BindingModel::saveToFile (const yup::File& file) const
{
    return file.replaceWithText (toJsonString()) ? yup::Result::ok() : yup::Result::fail ("could not write " + file.getFullPathName());
}

yup::Result BindingModel::validate() const
{
    const auto& root = canvas == Canvas::visuals ? bids::Visuals : bids::Bindings;
    if (! tree.isValid() || tree.getType() != root)
        return yup::Result::fail ("root is not " + root.toString());

    std::set<yup::String> blockIds;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() == bids::Block)
        {
            const auto id = c.getProperty (bids::id).toString();
            if (id.isEmpty() || ! blockIds.insert (id).second)
                return yup::Result::fail ("missing or duplicate block id '" + id + "'");
            const auto type = c.getProperty (bids::type).toString().toStdString();
            if ((canvas == Canvas::visuals ? VisualRegistry::create (type) : BindingRegistry::create (type)) == nullptr)
                return yup::Result::fail (yup::String (canvas == Canvas::visuals ? "unknown visuals block type '" : "unknown binding block type '") + c.getProperty (bids::type).toString() + "'");
        }
        else if (c.getType() != bids::Wire)
        {
            return yup::Result::fail ("unexpected " + c.getType().toString());
        }
    }
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == bids::Wire)
            for (auto end : { bids::from, bids::to })
                if (blockIds.count (c.getProperty (end).toString()) == 0)
                    return yup::Result::fail ("wire refers to unknown block '" + c.getProperty (end).toString() + "'");
    return yup::Result::ok();
}

yup::DataTree BindingModel::addBlock (const yup::String& id, const yup::String& type, float x, float y)
{
    yup::DataTree b (bids::Block);
    {
        auto t = b.beginTransaction();
        t.setProperty (bids::id, id);
        t.setProperty (bids::type, type);
        t.setProperty (bids::x, static_cast<double> (x));
        t.setProperty (bids::y, static_cast<double> (y));
    }
    auto t = tree.beginTransaction (&undoManager);
    t.addChild (b);
    return b;
}

void BindingModel::removeBlock (const yup::String& id)
{
    auto t = tree.beginTransaction (&undoManager);
    for (int i = tree.getNumChildren(); --i >= 0;)
    {
        const auto c = tree.getChild (i);
        if ((c.getType() == bids::Block && c.getProperty (bids::id).toString() == id)
            || (c.getType() == bids::Wire && (c.getProperty (bids::from).toString() == id || c.getProperty (bids::to).toString() == id)))
            t.removeChild (i);
    }
}

void BindingModel::set (const yup::String& id, const yup::String& setting, const yup::var& value)
{
    auto b = findBlock (id);
    if (! b.isValid())
        return;
    auto t = b.beginTransaction (&undoManager);
    t.setProperty (yup::Identifier (setting), value);
}

void BindingModel::connect (const yup::String& from, int fromPort, const yup::String& to, int toPort)
{
    yup::DataTree w (bids::Wire);
    {
        auto t = w.beginTransaction();
        t.setProperty (bids::from, from);
        t.setProperty (bids::fromPort, fromPort);
        t.setProperty (bids::to, to);
        t.setProperty (bids::toPort, toPort);
    }
    auto t = tree.beginTransaction (&undoManager);
    t.addChild (w);
}

yup::DataTree BindingModel::findBlock (const yup::String& id) const
{
    return tree.findChild ([&] (const yup::DataTree& c) { return c.getType() == bids::Block && c.getProperty (bids::id).toString() == id; });
}

BindingDescription BindingDescription::fromModel (const BindingModel& model)
{
    BindingDescription d;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() == bids::Block)
        {
            Block b;
            for (int p = 0; p < c.getNumProperties(); ++p)
            {
                const auto name = c.getPropertyName (p);
                const auto value = c.getProperty (name).toString().toStdString();
                if (name == bids::id)
                    b.id = value;
                else if (name == bids::type)
                    b.type = value;
                else if (name != bids::x && name != bids::y && name != focuskeys::property)
                    b.settings.values[name.toString().toStdString()] = value;
            }
            d.blocks.push_back (std::move (b));
        }
        else if (c.getType() == bids::Wire)
        {
            d.wires.push_back ({ c.getProperty (bids::from).toString().toStdString(), c.getProperty (bids::to).toString().toStdString(),
                                 static_cast<int> (c.getProperty (bids::fromPort)), static_cast<int> (c.getProperty (bids::toPort)) });
        }
    }
    return d;
}

} // namespace tubarig
