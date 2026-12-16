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

Reply getRig (const RigModel& model, const std::vector<Engine::BoundParam>& bound)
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
        // Params a binding drives: the value it holds now, and which Targets write it
        auto driven = object();
        bool anyDriven = false;
        const auto nodeId = n.getProperty (ids::id).toString().toStdString();
        for (const auto& b : bound)
        {
            if (b.node != nodeId)
                continue;
            auto d = object();
            const ParamSpec* spec = nullptr;
            if (e != nullptr)
                for (const auto& sp : e->params)
                    if (b.param == sp.id)
                        spec = &sp;
            set (d, "live_value", spec != nullptr ? paramValue (*spec, b.value) : number (b.value));
            set (d, "targets", strings (b.targets));
            set (driven, b.param.c_str(), d);
            anyDriven = true;
        }
        if (anyDriven)
            set (node, "driven_by_bindings", driven);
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

Reply status (Context& context)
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
    set (r, "can_edit", "rig");
    return Reply::success (r);
}

//==============================================================================
// Rig edits

std::string str (const yup::DataTree& t, const yup::Identifier& p)
{
    return t.getProperty (p).toString().toStdString();
}

Reply noBlock (const std::string& id)
{
    return Reply::failure (yup::String ("No block \"" + id + "\" in the rig (get_rig lists the ids)."));
}

int intArg (const var& args, const char* key, int fallback)
{
    const auto v = args.getProperty (yup::Identifier (key), var());
    return v.isVoid() ? fallback : static_cast<int> (v);
}

/** The catalog entry of a block in the rig (nullptr: unknown type). */
const CatalogEntry* entryOf (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? findCatalogEntry (str (node, ids::type), str (node, ids::variant)) : nullptr;
}

std::string portLabel (const CatalogEntry& e, bool input, int port)
{
    const auto& names = input ? e.inputNames : e.outputNames;
    const auto& kinds = input ? e.inputKinds : e.outputKinds;
    const auto p = static_cast<std::size_t> (port);
    return std::string (input ? "inlet " : "outlet ") + std::to_string (port) + " (" + (p < names.size() ? names[p] : std::string()) + ", "
         + (kinds[p] == PortKind::audio ? "audio" : "modulation") + ")";
}

/** Why a cord can't be made, or "" if it can. */
std::string wireProblem (const RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    const auto* a = entryOf (model, from);
    const auto* b = entryOf (model, to);
    if (! model.findNode (yup::String (from)).isValid())
        return "No block \"" + from + "\".";
    if (! model.findNode (yup::String (to)).isValid())
        return "No block \"" + to + "\".";
    if (a == nullptr || b == nullptr)
        return "One of the blocks has an unknown type.";
    if (from == to)
        return "A block can't feed itself.";
    if (a->numOutputs == 0)
        return "\"" + from + "\" (" + a->type + ") has no outlets.";
    if (b->numInputs == 0)
        return "\"" + to + "\" (" + b->type + ") has no inlets.";
    if (fromPort < 0 || fromPort >= a->numOutputs)
        return "\"" + from + "\" has " + std::to_string (a->numOutputs) + " outlet(s) (0.." + std::to_string (a->numOutputs - 1) + ").";
    if (toPort < 0 || toPort >= b->numInputs)
        return "\"" + to + "\" has " + std::to_string (b->numInputs) + " inlet(s) (0.." + std::to_string (b->numInputs - 1) + ").";
    if (a->outputKinds[static_cast<std::size_t> (fromPort)] != b->inputKinds[static_cast<std::size_t> (toPort)])
        return "Kinds differ: " + from + " " + portLabel (*a, false, fromPort) + " can't feed " + to + " " + portLabel (*b, true, toPort) + ".";
    for (const auto& c : edits::cords (model))
        if (str (c, ids::from) == from && static_cast<int> (c.getProperty (ids::fromPort)) == fromPort
            && str (c, ids::to) == to && static_cast<int> (c.getProperty (ids::toPort)) == toPort)
            return "That cord exists already.";
    if (edits::reaches (model, to, from))
        return "That would make a loop: \"" + to + "\" already feeds \"" + from + "\".";
    if (! edits::canWire (model, from, fromPort, to, toPort))
        return "The editor refuses that cord.";
    return {};
}

/** A cord named by `index` or by its ends; -1 and `problem` set if none. */
int findCord (const RigModel& model, const var& args, std::string& problem)
{
    const auto all = edits::cords (model);
    if (args.hasProperty ("index"))
    {
        const int i = intArg (args, "index", -1);
        if (i < 0 || i >= static_cast<int> (all.size()))
            problem = "No cord " + std::to_string (i) + ": the rig has " + std::to_string (all.size()) + " (get_rig lists them).";
        return problem.empty() ? i : -1;
    }
    const auto from = argText (args, "from"), to = argText (args, "to");
    if (from.empty() || to.empty())
    {
        problem = "Name the cord by index, or by from and to.";
        return -1;
    }
    const int fromPort = intArg (args, "from_port", 0), toPort = intArg (args, "to_port", 0);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (str (all[i], ids::from) == from && static_cast<int> (all[i].getProperty (ids::fromPort)) == fromPort
            && str (all[i], ids::to) == to && static_cast<int> (all[i].getProperty (ids::toPort)) == toPort)
            return static_cast<int> (i);
    problem = "No cord from " + from + " outlet " + std::to_string (fromPort) + " to " + to + " inlet " + std::to_string (toPort) + ".";
    return -1;
}

bool hasCords (const RigModel& model, const std::string& id)
{
    for (const auto& c : edits::cords (model))
        if (str (c, ids::from) == id || str (c, ids::to) == id)
            return true;
    return false;
}

std::pair<float, float> placeFor (const RigModel& model, const var& args, std::string& problem)
{
    const auto& tree = model.getTree();
    const auto pos = [] (const yup::DataTree& n)
    {
        return std::pair<float, float> { static_cast<float> (static_cast<double> (n.getProperty (ids::x, 0.0))),
                                         static_cast<float> (static_cast<double> (n.getProperty (ids::y, 0.0))) };
    };
    if (args.hasProperty ("x") && args.hasProperty ("y"))
        return { static_cast<float> (static_cast<double> (args.getProperty ("x", 0.0))), static_cast<float> (static_cast<double> (args.getProperty ("y", 0.0))) };

    std::pair<float, float> at { 0.0f, 0.0f };
    if (const auto near = argText (args, "near"); ! near.empty())
    {
        const auto n = model.findNode (yup::String (near));
        if (! n.isValid())
        {
            problem = "No block \"" + near + "\" to place it near.";
            return at;
        }
        at = pos (n);
        at.second += 70.0f;
    }
    else
    {
        bool any = false;
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (const auto n = tree.getChild (i); n.getType() == ids::Node)
            {
                const auto p = pos (n);
                if (! any || p.second > at.second)
                    at = { p.first, p.second + 70.0f };
                any = true;
            }
    }
    // Step right past any box in the way
    const auto occupied = [&] (std::pair<float, float> p)
    {
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (const auto n = tree.getChild (i); n.getType() == ids::Node)
            {
                const auto q = pos (n);
                if (std::abs (q.first - p.first) < 150.0f && std::abs (q.second - p.second) < 45.0f)
                    return true;
            }
        return false;
    };
    for (int guard = 0; guard < 50 && occupied (at); ++guard)
        at.first += 170.0f;
    return at;
}

std::string choiceList (const ParamSpec& spec)
{
    std::string text;
    for (const auto& c : splitChoices (spec.choices))
        text += (text.empty() ? "" : ", ") + c;
    return text;
}

float storedValue (const RigModel& model, const std::string& id, const ParamSpec& spec)
{
    const auto node = model.findNode (yup::String (id));
    for (int i = 0; i < node.getNumChildren(); ++i)
        if (const auto c = node.getChild (i); c.getType() == ids::Param && str (c, ids::id) == spec.id)
            return std::clamp (static_cast<float> (static_cast<double> (c.getProperty (ids::value, 0.0))), spec.min, spec.max);
    return spec.def;
}

/** A blockCatalog param spec of a block, or nullptr (problem set). */
const ParamSpec* findParam (const RigModel& model, const std::string& id, const std::string& param, std::string& problem)
{
    const auto* e = entryOf (model, id);
    if (e == nullptr)
    {
        problem = model.findNode (yup::String (id)).isValid() ? "\"" + id + "\" has an unknown type." : "No block \"" + id + "\".";
        return nullptr;
    }
    for (const auto& s : e->params)
        if (param == s.id)
            return &s;
    problem = "\"" + id + "\" (" + e->type + (e->variant.empty() ? std::string() : " " + e->variant) + ") has no param \"" + param + "\". Its params:";
    for (const auto& s : e->params)
        problem += std::string (" ") + s.id;
    return nullptr;
}
} // namespace

//==============================================================================
Reply Controller::handle (const yup::String& tool, const yup::var& args, Context& context)
{
    if (tool == "status")
        return status (context);
    if (tool == "list_effect_blocks")
        return listEffectBlocks (args);
    if (tool == "describe_effect_block")
        return describeEffectBlock (args);
    if (tool == "get_rig")
        return getRig (context.rig(), context.boundParams());
    if (tool == "list_binding_blocks")
        return listBindingBlocks (args);
    if (tool == "describe_binding_block")
        return describeBindingBlock (args);
    if (tool == "get_bindings")
        return getBindings (context.bindings());
    if (tool == "get_meters")
        return getMeters (context);
    if (findTool (tool) != nullptr)
        return edit (tool, args, context);
    return Reply::failure ("Unknown tool: " + tool);
}

Reply Controller::edit (const yup::String& tool, const yup::var& args, Context& context)
{
    auto& model = context.rig();
    auto r = object();
    EditReport report;
    // In a batch, count the edits that change the rig, and notice edits made by hand in
    // between (YUP's transaction count isn't reliable: its grouping timer adds empty ones)
    if (batch.open && model.toJsonString() != batch.lastJson)
        batch.byHand = true;
    const auto done = [&]
    {
        if (batch.open)
        {
            batch.touched.insert (report.blocks.begin(), report.blocks.end());
            auto json = model.toJsonString();
            if (json != batch.lastJson)
                ++batch.aiSteps;
            batch.lastJson = std::move (json);
        }
        context.committed (report);
        return Reply::success (r);
    };

    if (tool == "add_block")
    {
        const auto type = argText (args, "type"), variant = argText (args, "variant");
        if (findCatalogEntry (type, variant) == nullptr)
            return describeEffectBlock (args);  // its errors name the right type or variants
        std::string problem;
        const auto [x, y] = placeFor (model, args, problem);
        if (! problem.empty())
            return Reply::failure (yup::String (problem));
        const auto id = edits::addBlock (model, type, variant, x, y);
        if (id.empty())
            return Reply::failure ("The editor refused to add it.");
        const auto* e = findCatalogEntry (type, variant);
        set (r, "id", yup::String (id));
        set (r, "type", yup::String (e->type));
        if (! e->variant.empty())
            set (r, "variant", yup::String (e->variant));
        set (r, "x", number (x));
        set (r, "y", number (y));
        set (r, "inlets", ports (*e, true));
        set (r, "outlets", ports (*e, false));
        report.blocks = { id };
        return done();
    }

    if (tool == "delete_blocks")
    {
        std::vector<std::string> ids;
        if (const auto* list = args.getProperty ("ids", var()).getArray())
            for (const auto& v : *list)
                ids.push_back (v.toString().toStdString());
        if (ids.empty())
            return Reply::failure ("Give the ids to delete.");
        for (const auto& id : ids)
            if (! model.findNode (yup::String (id)).isValid())
                return noBlock (id);
        // What fed and was fed by them: the gap-closing cords land between these
        for (const auto& c : edits::cords (model))
        {
            const auto from = str (c, ids::from), to = str (c, ids::to);
            if (std::find (ids.begin(), ids.end(), to) != ids.end() && std::find (ids.begin(), ids.end(), from) == ids.end())
                report.blocks.insert (from);
            if (std::find (ids.begin(), ids.end(), from) != ids.end() && std::find (ids.begin(), ids.end(), to) == ids.end())
                report.blocks.insert (to);
        }
        edits::deleteBlocks (model, ids);
        set (r, "deleted", strings (ids));
        set (r, "cords", static_cast<int> (edits::cords (model).size()));
        return done();
    }

    if (tool == "connect")
    {
        const auto from = argText (args, "from"), to = argText (args, "to");
        const int fromPort = intArg (args, "from_port", 0), toPort = intArg (args, "to_port", 0);
        if (const auto problem = wireProblem (model, from, fromPort, to, toPort); ! problem.empty())
            return Reply::failure (yup::String (problem));
        if (! edits::connect (model, from, fromPort, to, toPort))
            return Reply::failure ("The editor refused that cord.");
        set (r, "cord", static_cast<int> (edits::cords (model).size()) - 1);
        report.blocks = { from, to };
        return done();
    }

    if (tool == "disconnect")
    {
        std::string problem;
        const int index = findCord (model, args, problem);
        if (index < 0)
            return Reply::failure (yup::String (problem));
        const auto cord = edits::cords (model)[static_cast<std::size_t> (index)];
        report.blocks = { str (cord, ids::from), str (cord, ids::to) };
        edits::disconnect (model, index);
        set (r, "removed", index);
        set (r, "note", "Cord indices after it moved down by one.");
        return done();
    }

    if (tool == "insert_on_cord")
    {
        const auto id = argText (args, "id");
        if (! model.findNode (yup::String (id)).isValid())
            return noBlock (id);
        std::string problem;
        const int index = findCord (model, args, problem);
        if (index < 0)
            return Reply::failure (yup::String (problem));
        if (hasCords (model, id))
            return Reply::failure (yup::String ("\"" + id + "\" has cords already: insert_on_cord needs an unconnected block (use connect instead)."));
        const auto cord = edits::cords (model)[static_cast<std::size_t> (index)];
        if (! edits::insertOnCord (model, id, index))
            return Reply::failure (yup::String ("\"" + id + "\" can't go into that cord: its inlet 0 and outlet 0 must be of the cord's kind (audio or modulation)."));
        report.blocks = { str (cord, ids::from), id, str (cord, ids::to) };
        set (r, "inserted", yup::String (id));
        set (r, "between", strings ({ str (cord, ids::from), str (cord, ids::to) }));
        return done();
    }

    if (tool == "set_param")
    {
        const auto id = argText (args, "id"), param = argText (args, "param");
        std::string problem;
        const auto* spec = findParam (model, id, param, problem);
        if (spec == nullptr)
            return Reply::failure (yup::String (problem));
        const auto v = args.getProperty ("value", var());
        float value = 0.0f;
        if (v.isBool())
        {
            if (spec->taper != Taper::toggle)
                return Reply::failure (yup::String ("\"" + param + "\" isn't a toggle: give a number."));
            value = static_cast<bool> (v) ? 1.0f : 0.0f;
        }
        else if (v.isString())
        {
            const auto parsed = parseParamValue (*spec, v.toString().toStdString());
            if (! parsed)
                return Reply::failure (yup::String ("\"" + v.toString().toStdString() + "\" isn't a value of \"" + param + "\""
                                                    + (spec->choices != nullptr ? ". Its choices: " + choiceList (*spec) : std::string (": give a number."))));
            value = *parsed;
        }
        else if (v.isInt() || v.isInt64() || v.isDouble())
        {
            value = std::clamp (static_cast<float> (static_cast<double> (v)), spec->min, spec->max);
            if (spec->taper == Taper::integer || spec->taper == Taper::toggle)
                value = std::round (value);
        }
        else
            return Reply::failure ("Give value as a number, a choice name or true/false.");

        const float previous = storedValue (model, id, *spec);
        if (spec->taper == Taper::decibels && lower (param).find ("thresh") == std::string::npos && value > previous + maxRiseDb)
        {
            value = previous + maxRiseDb;
            set (r, "limited", yup::String ("Raised by " + std::to_string (static_cast<int> (maxRiseDb)) + " dB only (a safety limit per call): call again to go further."));
        }
        edits::setParam (model, id, param, value);
        set (r, "id", yup::String (id));
        set (r, "param", yup::String (param));
        set (r, "value", paramValue (*spec, value));
        set (r, "previous", paramValue (*spec, previous));
        for (const auto& b : context.boundParams())
            if (b.node == id && b.param == param)
                set (r, "warning", yup::String ("A binding drives this param (Target " + (b.targets.empty() ? std::string ("?") : b.targets.front())
                                                + "): it overwrites this value while the bindings run."));
        report.blocks = { id };
        return done();
    }

    if (tool == "set_variant")
    {
        const auto id = argText (args, "id"), variant = argText (args, "variant");
        const auto node = model.findNode (yup::String (id));
        if (! node.isValid())
            return noBlock (id);
        const auto type = str (node, ids::type);
        const auto variants = variantsOf (type);
        if (std::find (variants.begin(), variants.end(), variant) == variants.end())
        {
            std::string text = "\"" + type + "\" has no variant \"" + variant + "\".";
            if (! variants.empty())
            {
                text += " Its variants:";
                for (const auto& v : variants)
                    text += " \"" + v + "\"";
            }
            return Reply::failure (yup::String (text));
        }
        const auto* before = entryOf (model, id);
        if (before != nullptr && before->variant == variant)
        {
            set (r, "unchanged", yup::String ("It is " + variant + " already."));
            return Reply::success (r);
        }
        edits::setVariant (model, id, variant);
        set (r, "id", yup::String (id));
        set (r, "variant", yup::String (variant));
        report.blocks = { id };
        return done();
    }

    if (tool == "move_blocks")
    {
        std::vector<std::pair<std::string, std::pair<float, float>>> moves;
        if (const auto* list = args.getProperty ("moves", var()).getArray())
            for (const auto& m : *list)
            {
                const auto id = m.getProperty ("id", "").toString().toStdString();
                if (! model.findNode (yup::String (id)).isValid())
                    return noBlock (id);
                moves.push_back ({ id, { static_cast<float> (static_cast<double> (m.getProperty ("x", 0.0))),
                                         static_cast<float> (static_cast<double> (m.getProperty ("y", 0.0))) } });
                report.blocks.insert (id);
            }
        if (moves.empty())
            return Reply::failure ("Give moves: [{id, x, y}, ...].");
        edits::moveBlocks (model, moves);
        report.recompile = false;
        set (r, "moved", static_cast<int> (moves.size()));
        return done();
    }

    if (tool == "undo")
    {
        if (batch.open)
            return Reply::failure ("End the batch first (end_batch); then undo takes the whole batch back in one step.");
        const int steps = std::clamp (intArg (args, "steps", 1), 1, 50);
        int undone = 0;
        while (undone < steps && model.getUndoManager().undo())
            ++undone;
        set (r, "undone", undone);
        if (undone < steps)
            set (r, "note", "Nothing more to undo.");
        if (undone == 0)
            return Reply::success (r);
        return done();
    }

    if (tool == "begin_batch")
    {
        if (batch.open)
            return Reply::failure ("A batch is open already: end_batch first.");
        batch = {};
        batch.open = true;
        batch.label = argText (args, "label");
        if (batch.label.empty())
            batch.label = "AI edits";
        batch.startJson = batch.lastJson = model.toJsonString();
        set (r, "batch", yup::String (batch.label));
        return Reply::success (r);
    }

    if (tool == "end_batch")
        return endBatch (context);

    return Reply::failure ("Unknown tool: " + tool);
}

Reply Controller::endBatch (Context& context)
{
    if (! batch.open)
        return Reply::failure ("No batch is open.");
    auto& model = context.rig();
    auto& undo = model.getUndoManager();
    const auto b = batch;
    batch = {};
    auto r = object();
    const int steps = b.aiSteps;
    const bool byHand = b.byHand || model.toJsonString() != b.lastJson;
    set (r, "steps", steps);
    if (steps <= 1 && ! byHand)
    {
        set (r, "folded", steps == 1);
        return Reply::success (r);
    }

    // Undo the batch's steps; if that lands exactly where it began (nobody else edited),
    // replay the end state as one step. Else put everything back as it was.
    const auto end = model.getTree().clone();
    int undone = 0;
    if (byHand)
        undone = -1;  // edits by hand in between: never fold them into the AI's step
    else
        while (undone < steps && undo.undo())
            ++undone;
    if (undone == steps && model.toJsonString() == b.startJson)
    {
        edits::replaceAll (model, end, b.label);
        set (r, "folded", true);
        set (r, "undo_step", yup::String (b.label));
    }
    else
    {
        for (int i = 0; i < undone; ++i)  // undone < 0: nothing was undone
            undo.redo();
        set (r, "folded", false);
        set (r, "note", "The rig was also edited by hand during the batch, so its edits stay separate undo steps.");
    }
    EditReport report;
    report.blocks = b.touched;
    context.committed (report);
    return Reply::success (r);
}

Reply handle (const yup::String& tool, const yup::var& args, Context& context)
{
    Controller c;
    return c.handle (tool, args, context);
}

} // namespace tubarig::control
