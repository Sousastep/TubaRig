// SPDX-License-Identifier: GPL-2.0-or-later
#include "DescribeBlocks.h"

#include "engine/bindings/BindingDescriptions.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/VisualBlocks.h"

#include <cstdio>
#include <memory>

namespace
{
using namespace tubarig;
using yup::var;

/** A JSON object being filled in. */
class Object
{
public:
    void set (const char* key, const var& value) { object->setProperty (key, value); }
    void set (const char* key, const std::string& value) { set (key, var (yup::String::fromUTF8 (value.c_str()))); }
    void set (const char* key, const char* value) { set (key, std::string (value != nullptr ? value : "")); }
    void set (const char* key, float value) { set (key, var (static_cast<double> (value))); }
    void set (const char* key, bool value) { set (key, var (value)); }
    var get() const { return var (object.get()); }

private:
    yup::DynamicObject::Ptr object = new yup::DynamicObject();
};

const char* taperName (Taper t)
{
    switch (t)
    {
        case Taper::linear: return "linear";
        case Taper::logarithmic: return "logarithmic";
        case Taper::decibels: return "decibels";
        case Taper::integer: return "integer";
        case Taper::toggle: return "toggle";
    }
    return "linear";
}

var rigPorts (const std::vector<PortKind>& kinds, const std::vector<std::string>& names, const std::vector<std::string>& help)
{
    yup::Array<var> list;
    for (std::size_t i = 0; i < kinds.size(); ++i)
    {
        Object p;
        p.set ("name", i < names.size() ? names[i] : std::string());
        p.set ("kind", kinds[i] == PortKind::audio ? "audio" : "modulation");
        p.set ("help", i < help.size() ? help[i] : std::string());
        list.add (p.get());
    }
    return list;
}

var rigBlock (const CatalogEntry& e)
{
    Object b;
    b.set ("type", e.type);
    b.set ("variant", e.variant);
    b.set ("category", e.category);
    b.set ("experimental", e.experimental);
    b.set ("dry_wet", e.dryWet);
    b.set ("description", e.description);
    b.set ("sources", e.sources);
    b.set ("inputs", rigPorts (e.inputKinds, e.inputNames, e.inputHelp));
    b.set ("outputs", rigPorts (e.outputKinds, e.outputNames, e.outputHelp));
    yup::Array<var> params;
    for (const auto& s : e.params)
    {
        Object p;
        p.set ("id", s.id);
        p.set ("name", s.name);
        p.set ("min", s.min);
        p.set ("max", s.max);
        p.set ("default", s.def);
        p.set ("unit", s.unit);
        p.set ("taper", taperName (s.taper));
        p.set ("choices", s.choices);
        p.set ("off_at_min", s.offAtMin);
        p.set ("help", s.description);
        params.add (p.get());
    }
    b.set ("params", params);
    yup::Array<var> files;
    for (const auto& f : e.files)
    {
        Object o;
        o.set ("name", f.name);
        o.set ("help", f.description);
        files.add (o.get());
    }
    b.set ("files", files);
    return b.get();
}

var bindingPorts (const std::string& type, const std::vector<BindingPort>& ports, bool input)
{
    yup::Array<var> list;
    for (const auto& port : ports)
    {
        Object p;
        p.set ("name", port.name);
        p.set ("kind", toString (port.type));
        p.set ("help", bdescriptions::portText (type, input, port.name));
        list.add (p.get());
    }
    return list;
}

var bindingBlocks (const std::vector<BindingRegistry::Entry>& entries)
{
    yup::Array<var> list;
    for (const auto& entry : entries)
    {
        const auto* info = bedits::infoForType (entry.type);
        if (info == nullptr)
            continue;
        Object b;
        b.set ("type", info->type);
        b.set ("category", info->group);
        const auto about = bdescriptions::about (info->type);
        b.set ("description", about.empty() ? std::string (info->description) : about);
        b.set ("inputs", bindingPorts (info->type, info->inputs, true));
        b.set ("outputs", bindingPorts (info->type, info->outputs, false));
        yup::Array<var> settings;
        for (const auto& s : info->settings)
        {
            const auto help = bdescriptions::settingText (info->type, s.key);
            if (s.kind == SettingSpec::Kind::hidden)
                continue;
            Object o;
            o.set ("id", s.key);
            o.set ("choices", s.choices);
            o.set ("help", help);
            if (s.kind == SettingSpec::Kind::choice)
                o.set ("default", s.defaultChoice());
            else if (s.kind == SettingSpec::Kind::number)
                o.set ("default", s.def);
            else
                o.set ("default", s.defText);
            o.set ("choice", s.kind == SettingSpec::Kind::choice);
            settings.add (o.get());
        }
        b.set ("settings", settings);
        list.add (b.get());
    }
    return list;
}
} // namespace

int runDescribeBlocks (const std::string& jsonPath)
{
    yup::Array<var> rig;
    for (const auto& e : blockCatalog())
        rig.add (rigBlock (e));
    Object all;
    all.set ("rig", rig);
    all.set ("bindings", bindingBlocks (BindingRegistry::entries()));
    all.set ("visuals", bindingBlocks (VisualRegistry::entries()));
    if (! yup::File::getCurrentWorkingDirectory().getChildFile (yup::String (jsonPath)).replaceWithText (yup::JSON::toString (all.get())))
    {
        std::fprintf (stderr, "tubarig-render: can't write %s\n", jsonPath.c_str());
        return 1;
    }
    return 0;
}
