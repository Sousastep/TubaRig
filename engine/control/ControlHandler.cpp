// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/ControlHandler.h"

#include "engine/bindings/BindingDescriptions.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace tubarig::control
{

namespace
{
using yup::var;

/** Six significant digits, so a float's 0.300000012 reads 0.3. */
var number (double v)
{
    if (! std::isfinite (v))
        return var (0.0);
    if (v == std::floor (v) && std::abs (v) < 1.0e9)
        return var (static_cast<int> (v));
    char text[32];
    std::snprintf (text, sizeof (text), "%.6g", v);
    return var (std::strtod (text, nullptr));
}

var number (float v)
{
    return number (static_cast<double> (v));
}

var db (float linear)
{
    return number (linear > 1.0e-6f ? std::round (200.0 * std::log10 (static_cast<double> (linear))) / 10.0 : -120.0);
}

var strings (const std::vector<std::string>& list)
{
    yup::Array<var> a;
    for (const auto& s : list)
        a.add (var (yup::String (s)));
    return a;
}

std::vector<std::string> splitChoices (const char* choices)
{
    std::vector<std::string> out;
    if (choices == nullptr || *choices == 0)
        return out;
    std::string all (choices);
    std::size_t start = 0;
    for (;;)
    {
        const auto bar = all.find ('|', start);
        out.push_back (all.substr (start, bar == std::string::npos ? std::string::npos : bar - start));
        if (bar == std::string::npos)
            return out;
        start = bar + 1;
    }
}

std::string lower (std::string s)
{
    for (auto& c : s)
        c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
    return s;
}

/** The first sentence (at most ~200 characters) of a description. */
std::string summary (const std::string& text)
{
    auto end = text.find (". ");
    if (end == std::string::npos)
        end = text.size();
    else
        ++end;
    if (end > 200)
    {
        end = text.rfind (' ', 197);
        return text.substr (0, end == std::string::npos ? 197 : end) + "...";
    }
    return text.substr (0, end);
}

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

/** A param value as get_rig shows it: a choice by name, a toggle as a bool, else a number. */
var paramValue (const ParamSpec& spec, float v)
{
    if (spec.taper == Taper::toggle)
        return var (v > 0.5f);
    if (spec.choices != nullptr)
        if (const auto name = choiceName (spec, v); ! name.empty())
            return var (yup::String (std::string (name)));
    return number (v);
}

Reply unknownType (const std::string& what, const std::string& type, const std::vector<std::string>& known)
{
    const auto t = lower (type);
    std::vector<std::string> close;
    for (const auto& k : known)
    {
        const auto l = lower (k);
        if (! t.empty() && (l.find (t) != std::string::npos || t.find (l) != std::string::npos))
            close.push_back (k);
    }
    std::string text = "No " + what + " type \"" + type + "\".";
    if (! close.empty())
    {
        text += " Did you mean";
        for (std::size_t i = 0; i < close.size(); ++i)
            text += (i == 0 ? " " : ", ") + ("\"" + close[i] + "\"");
        text += "?";
    }
    else
        text += " Use list_" + what + "_blocks for the names.";
    return Reply::failure (yup::String (text));
}

std::vector<std::string> effectTypes()
{
    std::vector<std::string> types;
    for (const auto& e : blockCatalog())
        if (std::find (types.begin(), types.end(), e.type) == types.end())
            types.push_back (e.type);
    return types;
}

std::string argText (const var& args, const char* key)
{
    return args.getProperty (yup::Identifier (key), "").toString().toStdString();
}

//==============================================================================
Reply listEffectBlocks (const var& args)
{
    const auto only = lower (argText (args, "category"));
    yup::Array<var> categories;
    bool matched = only.empty();
    for (const char* category : blockCategories)
    {
        if (! only.empty() && lower (category) != only)
            continue;
        matched = true;
        yup::Array<var> blocks;
        std::vector<std::string> done;
        for (const auto& e : blockCatalog())
        {
            if (e.category != category || std::find (done.begin(), done.end(), e.type) != done.end())
                continue;
            done.push_back (e.type);
            auto block = object();
            set (block, "type", yup::String (e.type));
            yup::Array<var> variants;
            for (const auto& v : blockCatalog())
            {
                if (v.type != e.type)
                    continue;
                if (v.variant.empty())
                {
                    set (block, "summary", yup::String (summary (v.description)));
                    continue;
                }
                auto variant = object();
                set (variant, "name", yup::String (v.variant));
                set (variant, "summary", yup::String (summary (v.description)));
                if (v.experimental)
                    set (variant, "experimental", true);
                variants.add (variant);
            }
            if (! variants.isEmpty())
                set (block, "variants", variants);  // the first is the default
            blocks.add (block);
        }
        auto c = object();
        set (c, "name", category);
        set (c, "blocks", blocks);
        categories.add (c);
    }
    if (! matched)
    {
        std::vector<std::string> names (std::begin (blockCategories), std::end (blockCategories));
        return unknownType ("effect block category", argText (args, "category"), names);
    }
    auto r = object();
    set (r, "categories", categories);
    set (r, "note", "Each block's first variant is its default. Every block also has trim_in (where it has an audio input), "
                    "trim_out and bypass parameters; describe_effect_block lists them.");
    return Reply::success (r);
}

var ports (const CatalogEntry& e, bool inputs)
{
    const auto& kinds = inputs ? e.inputKinds : e.outputKinds;
    const auto& names = inputs ? e.inputNames : e.outputNames;
    const auto& help = inputs ? e.inputHelp : e.outputHelp;
    yup::Array<var> list;
    for (std::size_t i = 0; i < kinds.size(); ++i)
    {
        auto p = object();
        set (p, "port", static_cast<int> (i));
        set (p, "name", yup::String (i < names.size() ? names[i] : std::string()));
        set (p, "kind", kinds[i] == PortKind::audio ? "audio" : "modulation");
        if (i < help.size())
            set (p, "help", yup::String (help[i]));
        list.add (p);
    }
    return list;
}

Reply describeEffectBlock (const var& args)
{
    const auto type = argText (args, "type");
    const auto variant = argText (args, "variant");
    const auto* e = findCatalogEntry (type, variant);
    if (e == nullptr)
    {
        if (findCatalogEntry (type, {}) != nullptr)
        {
            std::string text = "\"" + type + "\" has no variant \"" + variant + "\". Its variants:";
            for (const auto& v : variantsOf (type))
                text += " \"" + v + "\"";
            return Reply::failure (yup::String (text));
        }
        return unknownType ("effect", type, effectTypes());
    }

    auto r = object();
    set (r, "type", yup::String (e->type));
    if (! e->variant.empty())
    {
        set (r, "variant", yup::String (e->variant));
        set (r, "variants", strings (variantsOf (e->type)));
    }
    set (r, "category", yup::String (e->category));
    set (r, "description", yup::String (e->description));
    if (e->experimental)
        set (r, "experimental", true);
    if (e->dryWet)
        set (r, "dry_wet", "Outlet 0 is the dry signal, outlet 1 the wet: wire both onward (they are not summed).");
    set (r, "inputs", ports (*e, true));
    set (r, "outputs", ports (*e, false));

    yup::Array<var> params;
    for (const auto& s : e->params)
    {
        auto p = object();
        set (p, "id", s.id);
        set (p, "name", s.name);
        set (p, "min", number (s.min));
        set (p, "max", number (s.max));
        set (p, "default", paramValue (s, s.def));
        if (*s.unit != 0)
            set (p, "unit", s.unit);
        set (p, "taper", taperName (s.taper));
        if (s.choices != nullptr)
            set (p, "choices", strings (splitChoices (s.choices)));
        if (s.description != nullptr && *s.description != 0)
            set (p, "help", s.description);
        params.add (p);
    }
    set (r, "params", params);
    if (! e->bypassParam.empty())
        set (r, "bypass", yup::String ("No bypass: the " + e->bypassParam + " param switches it off."));

    if (! e->files.empty())
    {
        yup::Array<var> files;
        for (const auto& f : e->files)
        {
            auto o = object();
            set (o, "id", f.id);
            set (o, "name", f.name);
            set (o, "default", f.def);
            if (*f.description != 0)
                set (o, "help", f.description);
            files.add (o);
        }
        set (r, "files", files);
    }
    return Reply::success (r);
}

Reply getRig (const RigModel& model)
{
    const auto& tree = model.getTree();
    yup::Array<var> nodes;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto n = tree.getChild (i);
        if (n.getType() != ids::Node)
            continue;
        const auto type = n.getProperty (ids::type).toString().toStdString();
        const auto storedVariant = n.getProperty (ids::variant).toString().toStdString();
        const auto* e = findCatalogEntry (type, storedVariant);

        auto node = object();
        set (node, "id", n.getProperty (ids::id));
        set (node, "type", yup::String (type));
        if (e != nullptr && ! e->variant.empty())
            set (node, "variant", yup::String (e->variant));
        else if (! storedVariant.empty())
            set (node, "variant", yup::String (storedVariant));
        set (node, "x", number (static_cast<double> (n.getProperty (ids::x, 0.0))));
        set (node, "y", number (static_cast<double> (n.getProperty (ids::y, 0.0))));
        if (e == nullptr)
            set (node, "error", "unknown block type: it doesn't run");

        // Stored values, then every catalog param (stored or default)
        std::map<std::string, float> stored;
        auto files = object();
        bool anyFile = false;
        for (int c = 0; c < n.getNumChildren(); ++c)
        {
            const auto child = n.getChild (c);
            if (child.getType() == ids::Param)
                stored[child.getProperty (ids::id).toString().toStdString()] = static_cast<float> (child.getProperty (ids::value, 0.0));
            else if (child.getType() == ids::File)
            {
                set (files, child.getProperty (ids::id).toString().toRawUTF8(), child.getProperty (ids::path));
                anyFile = true;
            }
        }
        auto params = object();
        if (e != nullptr)
        {
            for (const auto& s : e->params)
            {
                const auto it = stored.find (s.id);
                set (params, s.id, paramValue (s, it != stored.end() ? std::clamp (it->second, s.min, s.max) : s.def));
            }
        }
        else
        {
            for (const auto& [id, value] : stored)
                set (params, id.c_str(), number (value));
        }
        set (node, "params", params);
        if (anyFile)
            set (node, "files", files);
        nodes.add (node);
    }

    yup::Array<var> cords;
    const auto all = edits::cords (model);
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const auto& c = all[i];
        auto cord = object();
        set (cord, "index", static_cast<int> (i));
        set (cord, "from", c.getProperty (ids::from));
        set (cord, "from_port", c.getProperty (ids::fromPort, 0));
        set (cord, "to", c.getProperty (ids::to));
        set (cord, "to_port", c.getProperty (ids::toPort, 0));
        if (! edits::compensates (c))
            set (cord, "latency_compensation", false);
        cords.add (cord);
    }

    auto r = object();
    set (r, "name", tree.getProperty (ids::name, ""));
    set (r, "blocks", nodes);
    set (r, "cords", cords);
    return Reply::success (r);
}

//==============================================================================
std::vector<std::string> bindingTypes()
{
    std::vector<std::string> types;
    for (const auto& e : BindingRegistry::entries())
        types.push_back (e.type);
    return types;
}

Reply listBindingBlocks (const var& args)
{
    const auto only = lower (argText (args, "group"));
    std::vector<std::string> groupNames;
    std::vector<yup::Array<var>> groupBlocks;
    for (const auto& e : BindingRegistry::entries())
    {
        const auto* info = bedits::infoForType (e.type);
        if (info == nullptr)
            continue;
        const std::string group = info->group;
        if (! only.empty() && lower (group) != only)
            continue;
        auto it = std::find (groupNames.begin(), groupNames.end(), group);
        if (it == groupNames.end())
        {
            groupNames.push_back (group);
            groupBlocks.emplace_back();
            it = groupNames.end() - 1;
        }
        auto block = object();
        set (block, "type", e.type);
        set (block, "summary", yup::String (summary (info->description)));
        groupBlocks[static_cast<std::size_t> (it - groupNames.begin())].add (block);
    }
    if (groupNames.empty() && ! only.empty())
    {
        std::vector<std::string> all;
        for (const auto& e : BindingRegistry::entries())
            if (const auto* info = bedits::infoForType (e.type); info != nullptr
                && std::find (all.begin(), all.end(), std::string (info->group)) == all.end())
                all.push_back (info->group);
        return unknownType ("binding block group", argText (args, "group"), all);
    }
    yup::Array<var> groups;
    for (std::size_t i = 0; i < groupNames.size(); ++i)
    {
        auto g = object();
        set (g, "name", yup::String (groupNames[i]));
        set (g, "blocks", groupBlocks[i]);
        groups.add (g);
    }
    auto r = object();
    set (r, "groups", groups);
    return Reply::success (r);
}

const char* settingKind (SettingSpec::Kind k)
{
    switch (k)
    {
        case SettingSpec::Kind::choice: return "choice";
        case SettingSpec::Kind::number: return "number";
        case SettingSpec::Kind::node: return "rig block id";
        case SettingSpec::Kind::param: return "rig param id";
        case SettingSpec::Kind::arg: return "argument";
        case SettingSpec::Kind::text: return "text";
        case SettingSpec::Kind::midiIn: return "MIDI input device";
        case SettingSpec::Kind::midiOut: return "MIDI output device";
    }
    return "text";
}

var bindingPorts (const BindingBlockInfo& info, bool inputs)
{
    const auto& list = inputs ? info.inputs : info.outputs;
    yup::Array<var> out;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        auto p = object();
        set (p, "port", static_cast<int> (i));
        set (p, "name", list[i].name);
        set (p, "type", toString (list[i].type));
        if (const auto help = bdescriptions::portText (info.type, inputs, list[i].name); ! help.empty())
            set (p, "help", yup::String (help));
        out.add (p);
    }
    return out;
}

Reply describeBindingBlock (const var& args)
{
    const auto type = argText (args, "type");
    const auto* info = bedits::infoForType (type);
    if (info == nullptr)
        return unknownType ("binding", type, bindingTypes());

    auto r = object();
    set (r, "type", info->type);
    set (r, "group", info->group);
    const auto about = bdescriptions::about (type);
    set (r, "description", yup::String (about.empty() ? std::string (info->description) : about));
    set (r, "inputs", bindingPorts (*info, true));
    set (r, "outputs", bindingPorts (*info, false));
    yup::Array<var> settings;
    for (const auto& s : info->settings)
    {
        auto o = object();
        set (o, "key", s.key);
        set (o, "kind", settingKind (s.kind));
        if (s.kind == SettingSpec::Kind::choice)
        {
            set (o, "choices", strings (splitChoices (s.choices)));
            set (o, "default", yup::String (s.defaultChoice()));
        }
        else if (s.kind == SettingSpec::Kind::number)
            set (o, "default", number (s.def));
        else if (s.defText != nullptr && *s.defText != 0)
            set (o, "default", s.defText);
        if (const auto help = bdescriptions::settingText (type, s.key); ! help.empty())
            set (o, "help", yup::String (help));
        settings.add (o);
    }
    set (r, "settings", settings);
    set (r, "port_types", "Value: a number (usually 0..1). Gate: on/off held. Trigger: one tick when it fires. "
                          "Index: a whole number (a choice). Vec2: an x/y pair. A Trigger can't feed a Target directly.");
    return Reply::success (r);
}

Reply getBindings (const BindingModel& model)
{
    const auto& tree = model.getTree();
    yup::Array<var> blocks;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto b = tree.getChild (i);
        if (b.getType() != bids::Block)
            continue;
        auto block = object();
        set (block, "id", b.getProperty (bids::id));
        set (block, "type", b.getProperty (bids::type));
        set (block, "x", number (static_cast<double> (b.getProperty (bids::x, 0.0))));
        set (block, "y", number (static_cast<double> (b.getProperty (bids::y, 0.0))));
        auto settings = object();
        for (int p = 0; p < b.getNumProperties(); ++p)
        {
            const auto name = b.getPropertyName (p);
            if (name == bids::id || name == bids::type || name == bids::x || name == bids::y)
                continue;
            const auto value = b.getProperty (name);
            set (settings, name.toString().toRawUTF8(), value.isDouble() ? number (static_cast<double> (value)) : value);
        }
        set (block, "settings", settings);
        set (block, "summary", yup::String (bedits::summary (b)));
        if (bedits::infoForType (b.getProperty (bids::type).toString().toStdString()) == nullptr)
            set (block, "error", "unknown block type");
        blocks.add (block);
    }

    const auto portName = [&] (const yup::String& id, int port, bool input) -> yup::String
    {
        if (const auto* info = bedits::infoFor (model, id.toStdString()))
        {
            const auto& list = input ? info->inputs : info->outputs;
            if (port >= 0 && port < static_cast<int> (list.size()))
                return list[static_cast<std::size_t> (port)].name;
        }
        return {};
    };

    yup::Array<var> wires;
    const auto all = bedits::wires (model);
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const auto& w = all[i];
        const auto from = w.getProperty (bids::from).toString(), to = w.getProperty (bids::to).toString();
        const int fromPort = static_cast<int> (w.getProperty (bids::fromPort, 0)), toPort = static_cast<int> (w.getProperty (bids::toPort, 0));
        auto wire = object();
        set (wire, "index", static_cast<int> (i));
        set (wire, "from", from);
        set (wire, "from_port", fromPort);
        set (wire, "from_name", portName (from, fromPort, false));
        set (wire, "to", to);
        set (wire, "to_port", toPort);
        set (wire, "to_name", portName (to, toPort, true));
        wires.add (wire);
    }

    auto r = object();
    set (r, "name", tree.getProperty (bids::name, ""));
    set (r, "blocks", blocks);
    set (r, "wires", wires);
    return Reply::success (r);
}

Reply getMeters (const Context& context)
{
    yup::Array<var> list;
    for (const auto& m : context.meters())
    {
        auto o = object();
        set (o, "id", yup::String (m.id));
        if (m.modulator)
            set (o, "value", number (m.value));
        else
        {
            set (o, "level_db", db (m.level));
            set (o, "hold_db", db (m.hold));
        }
        if (m.grShare >= 0.0f)
            set (o, "gain_reduction", number (std::round (static_cast<double> (m.grShare) * 100.0) / 100.0));
        if (m.clipped)
            set (o, "clipped", true);
        list.add (o);
    }
    auto r = object();
    set (r, "blocks", list);
    if (list.isEmpty())
        set (r, "why_empty", "No readings yet: the meters only run while the audio is running and power is on (see status).");
    set (r, "note", "dBFS; -120 = silence. gain_reduction is 0..1 of the block's meter (24 dB, a gate's range).");
    return Reply::success (r);
}

Reply status (const Context& context)
{
    auto r = context.status();
    if (! r.isObject())
        r = object();
    const auto count = [] (const yup::DataTree& t, const yup::Identifier& type)
    {
        int n = 0;
        for (int i = 0; i < t.getNumChildren(); ++i)
            n += t.getChild (i).getType() == type ? 1 : 0;
        return n;
    };
    const auto& rig = context.rig().getTree();
    const auto& bindings = context.bindings().getTree();
    auto rigInfo = object();
    set (rigInfo, "name", rig.getProperty (ids::name, ""));
    set (rigInfo, "blocks", count (rig, ids::Node));
    set (rigInfo, "cords", count (rig, ids::Cord));
    set (r, "rig", rigInfo);
    auto bindingInfo = object();
    set (bindingInfo, "name", bindings.getProperty (bids::name, ""));
    set (bindingInfo, "blocks", count (bindings, bids::Block));
    set (bindingInfo, "wires", count (bindings, bids::Wire));
    set (r, "bindings", bindingInfo);
    set (r, "control_protocol", protocolVersion);
    set (r, "can_edit", false);
    return Reply::success (r);
}
} // namespace

Reply handle (const yup::String& tool, const yup::var& args, const Context& context)
{
    if (tool == "status")
        return status (context);
    if (tool == "list_effect_blocks")
        return listEffectBlocks (args);
    if (tool == "describe_effect_block")
        return describeEffectBlock (args);
    if (tool == "get_rig")
        return getRig (context.rig());
    if (tool == "list_binding_blocks")
        return listBindingBlocks (args);
    if (tool == "describe_binding_block")
        return describeBindingBlock (args);
    if (tool == "get_bindings")
        return getBindings (context.bindings());
    if (tool == "get_meters")
        return getMeters (context);
    return Reply::failure ("Unknown tool: " + tool);
}

} // namespace tubarig::control
