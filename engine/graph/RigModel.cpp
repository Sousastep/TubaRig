// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigModel.h"

#include "engine/core/PluginHost.h"
#include "engine/presets/migrations/RigMigrations.h"

namespace tubarig
{

namespace
{
const char* schemaJson = R"({
  "nodeTypes": {
    "Rig": {
      "properties": { "name": { "type": "string", "default": "Untitled" } },
      "children": { "allowedTypes": ["Node", "Cord"] }
    },
    "Node": {
      "properties": {
        "id": { "type": "string", "required": true },
        "type": { "type": "string", "required": true },
        "variant": { "type": "string", "default": "" },
        "name": { "type": "string", "default": "" },
        "focus_key": { "type": "string", "default": "" },
        "plugin_state": { "type": "string", "default": "" },
        "plugin_controls": { "type": "string", "default": "" },
        "script": { "type": "string", "default": "" },
        "x": { "type": "number", "default": 0 },
        "y": { "type": "number", "default": 0 }
      },
      "children": { "allowedTypes": ["Param", "File"] }
    },
    "File": {
      "properties": {
        "id": { "type": "string", "required": true },
        "path": { "type": "string", "required": true }
      }
    },
    "Param": {
      "properties": {
        "id": { "type": "string", "required": true },
        "value": { "type": "number", "required": true }
      }
    },
    "Cord": {
      "properties": {
        "from": { "type": "string", "required": true },
        "fromPort": { "type": "number", "default": 0, "minimum": 0 },
        "to": { "type": "string", "required": true },
        "toPort": { "type": "number", "default": 0, "minimum": 0 },
        "compensate": { "type": "boolean", "default": true },
        "faded": { "type": "boolean", "default": false }
      }
    }
  }
})";
} // namespace

const yup::DataTreeSchema::Ptr& RigModel::getSchema()
{
    static const auto schema = yup::DataTreeSchema::fromJsonSchemaString (schemaJson);
    return schema;
}

RigModel::RigModel()
    : tree (ids::Rig)
{
}

RigModel::RigModel (yup::DataTree t)
    : tree (std::move (t))
{
}

yup::Result RigModel::validate() const
{
    if (! tree.isValid() || tree.getType() != ids::Rig)
        return yup::Result::fail ("root is not a Rig");

    if (auto r = getSchema()->validate (tree); r.failed())
        return r;

    // Structural checks the schema can't express
    yup::StringArray nodeIds;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto child = tree.getChild (i);
        if (child.getType() != ids::Node)
            continue;
        const auto nodeId = child.getProperty (ids::id).toString();
        if (nodeIds.contains (nodeId))
            return yup::Result::fail ("duplicate node id '" + nodeId + "'");
        nodeIds.add (nodeId);
    }

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto child = tree.getChild (i);
        if (child.getType() != ids::Cord)
            continue;
        for (auto end : { ids::from, ids::to })
            if (! nodeIds.contains (child.getProperty (end).toString()))
                return yup::Result::fail ("cord refers to unknown node '" + child.getProperty (end).toString() + "'");
    }

    return yup::Result::ok();
}

const presets::Kind& RigModel::presetKind()
{
    static const presets::Kind kind { "rig", schemaVersion, presets::rigMigrations() };
    return kind;
}

yup::Result RigModel::fromJsonString (const yup::String& json, RigModel& result)
{
    yup::var payload;
    if (auto r = presets::read (json, presetKind(), payload); r.failed())
        return r;

    RigModel model (yup::DataTree::fromJson (payload));
    if (auto r = model.validate(); r.failed())
        return r;

    result.tree = model.tree;
    result.undoManager.clear();
    return yup::Result::ok();
}

yup::Result RigModel::loadFromFile (const yup::File& file, RigModel& result)
{
    if (! file.existsAsFile())
        return yup::Result::fail ("no such file: " + file.getFullPathName());
    if (auto r = fromJsonString (file.loadFileAsString(), result); r.failed())
        return r;
    result.resolveFiles (file.getParentDirectory());
    return yup::Result::ok();
}

void RigModel::resolveFiles (const yup::File& folder)
{
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto node = tree.getChild (i);
        if (node.getType() != ids::Node)
            continue;
        for (int k = 0; k < node.getNumChildren(); ++k)
        {
            auto file = node.getChild (k);
            if (file.getType() != ids::File)
                continue;
            const auto path = file.getProperty (ids::path).toString();
            if (path.isEmpty() || path.startsWith ("builtin:") || PluginRef::isPlugin (path.toStdString()) || yup::File::isAbsolutePath (path))
                continue;
            auto t = file.beginTransaction();
            t.setProperty (ids::path, folder.getChildFile (path).getFullPathName());
        }
    }
}

yup::String RigModel::toJsonString() const
{
    return presets::write (presetKind(), tree.createJson());
}

yup::Result RigModel::saveToFile (const yup::File& file) const
{
    return file.replaceWithText (toJsonString()) ? yup::Result::ok()
                                                  : yup::Result::fail ("could not write " + file.getFullPathName());
}

yup::DataTree RigModel::findNode (const yup::String& nodeId) const
{
    return tree.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::Node && c.getProperty (ids::id).toString() == nodeId;
    });
}

yup::DataTree RigModel::addNode (const yup::String& nodeId, const yup::String& type, const yup::String& variant, float x, float y)
{
    yup::DataTree node (ids::Node);
    {
        auto t = node.beginTransaction();
        t.setProperty (ids::id, nodeId);
        t.setProperty (ids::type, type);
        t.setProperty (ids::variant, variant);
        t.setProperty (ids::x, static_cast<double> (x));
        t.setProperty (ids::y, static_cast<double> (y));
    }
    auto t = tree.beginTransaction (&undoManager);
    t.addChild (node);
    return node;
}

void RigModel::removeNode (const yup::String& nodeId)
{
    auto t = tree.beginTransaction (&undoManager);
    for (int i = tree.getNumChildren(); --i >= 0;)
    {
        const auto c = tree.getChild (i);
        const bool isNode = c.getType() == ids::Node && c.getProperty (ids::id).toString() == nodeId;
        const bool isCord = c.getType() == ids::Cord
                         && (c.getProperty (ids::from).toString() == nodeId || c.getProperty (ids::to).toString() == nodeId);
        if (isNode || isCord)
            t.removeChild (i);
    }
}

void RigModel::connect (const yup::String& from, int fromPort, const yup::String& to, int toPort)
{
    yup::DataTree cord (ids::Cord);
    {
        auto t = cord.beginTransaction();
        t.setProperty (ids::from, from);
        t.setProperty (ids::fromPort, fromPort);
        t.setProperty (ids::to, to);
        t.setProperty (ids::toPort, toPort);
    }
    auto t = tree.beginTransaction (&undoManager);
    t.addChild (cord);
}

void RigModel::setParam (const yup::String& nodeId, const yup::String& paramId, float value)
{
    auto node = findNode (nodeId);
    if (! node.isValid())
        return;

    auto param = node.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::Param && c.getProperty (ids::id).toString() == paramId;
    });

    if (param.isValid())
    {
        auto t = param.beginTransaction (&undoManager);
        t.setProperty (ids::value, static_cast<double> (value));
        return;
    }

    yup::DataTree p (ids::Param);
    {
        auto t = p.beginTransaction();
        t.setProperty (ids::id, paramId);
        t.setProperty (ids::value, static_cast<double> (value));
    }
    auto t = node.beginTransaction (&undoManager);
    t.addChild (p);
}

void RigModel::setFile (const yup::String& nodeId, const yup::String& fileId, const yup::String& path)
{
    auto node = findNode (nodeId);
    if (! node.isValid())
        return;

    auto file = node.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::File && c.getProperty (ids::id).toString() == fileId;
    });

    if (file.isValid())
    {
        auto t = file.beginTransaction (&undoManager);
        t.setProperty (ids::path, path);
        return;
    }

    yup::DataTree f (ids::File);
    {
        auto t = f.beginTransaction();
        t.setProperty (ids::id, fileId);
        t.setProperty (ids::path, path);
    }
    auto t = node.beginTransaction (&undoManager);
    t.addChild (f);
}

} // namespace tubarig

//==============================================================================
#include "RigDescription.h"

namespace tubarig
{

RigDescription RigDescription::fromModel (const RigModel& model)
{
    RigDescription d;
    const auto& tree = model.getTree();

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);

        if (c.getType() == ids::Node)
        {
            Node n;
            n.id = c.getProperty (ids::id).toString().toStdString();
            n.type = c.getProperty (ids::type).toString().toStdString();
            n.variant = c.getProperty (ids::variant).toString().toStdString();
            n.pluginState = c.getProperty (ids::plugin_state).toString().toStdString();
            n.pluginControls = c.getProperty (ids::plugin_controls).toString().toStdString();
            n.script = c.getProperty (ids::script).toString().toStdString();
            for (int p = 0; p < c.getNumChildren(); ++p)
            {
                const auto param = c.getChild (p);
                if (param.getType() == ids::Param)
                    n.params.emplace_back (param.getProperty (ids::id).toString().toStdString(),
                                           static_cast<float> (static_cast<double> (param.getProperty (ids::value))));
                else if (param.getType() == ids::File)
                    n.files.emplace_back (param.getProperty (ids::id).toString().toStdString(),
                                          param.getProperty (ids::path).toString().toStdString());
            }
            d.nodes.push_back (std::move (n));
        }
        else if (c.getType() == ids::Cord)
        {
            Cord cord;
            cord.from = c.getProperty (ids::from).toString().toStdString();
            cord.to = c.getProperty (ids::to).toString().toStdString();
            cord.fromPort = static_cast<int> (c.getProperty (ids::fromPort, 0));
            cord.toPort = static_cast<int> (c.getProperty (ids::toPort, 0));
            cord.compensate = static_cast<bool> (c.getProperty (ids::compensate, true));
            d.cords.push_back (std::move (cord));
        }
    }

    return d;
}

} // namespace tubarig
