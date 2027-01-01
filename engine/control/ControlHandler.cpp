// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/control/ControlHandler.h"
#include "engine/control/Studio.h"

#include "engine/bindings/BindingDescriptions.h"
#include "engine/bindings/BindingEdits.h"
#include "engine/core/ScriptHost.h"
#include "engine/graph/FocusKeys.h"
#include "engine/graph/BlockRegistry.h"
#include "engine/graph/LayoutModels.h"
#include "engine/graph/RigEdits.h"
#include "engine/visuals/DrawRow.h"
#include "engine/visuals/SceneBlocks.h"
#include "engine/visuals/VisualBlocks.h"
#include "engine/visuals/VisualProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <optional>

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

/** A param value as get_rig shows it: a choice by name, a toggle as a bool, a level that is off as
    "-inf" (JSON has no such number), else a number. */
var paramValue (const ParamSpec& spec, float v)
{
    if (spec.taper == Taper::toggle)
        return var (v > 0.5f);
    if (spec.choices != nullptr)
        if (const auto name = choiceName (spec, v); ! name.empty())
            return var (yup::String (std::string (name)));
    if (isOff (spec, v))
        return var ("-inf");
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

/** The help texts are written for people, whose ports count from 1. */
constexpr const char* portNumbersNote = "\"port\" counts from 0, as the tools do. In the help texts ports count from 1: (in1) is port 0, (out2) is port 1.";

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

var describeParam (const ParamSpec& s)
{
    auto p = object();
    set (p, "id", s.id);
    set (p, "name", s.name);
    set (p, "min", number (s.min));
    set (p, "max", number (s.max));
    if (s.offAtMin)
        set (p, "min_is", "-inf dB (off, silent): shown and accepted as \"-inf\"");
    set (p, "default", paramValue (s, s.def));
    if (*s.unit != 0)
        set (p, "unit", s.unit);
    set (p, "taper", taperName (s.taper));
    if (s.choices != nullptr)
        set (p, "choices", strings (splitChoices (s.choices)));
    if (s.description != nullptr && *s.description != 0)
        set (p, "help", s.description);
    return p;
}

/** What the compiler says: { line, message, warning } each. */
yup::Array<var> describeProblems (const ScriptInfo& info)
{
    yup::Array<var> list;
    for (const auto& problem : info.problems)
    {
        auto p = object();
        if (problem.line > 0)
            set (p, "line", problem.line);
        set (p, "message", yup::String::fromUTF8 (problem.message.c_str()));
        if (! problem.error)
            set (p, "warning", true);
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
    set (r, "port_numbers", portNumbersNote);
    set (r, "inputs", ports (*e, true));
    set (r, "outputs", ports (*e, false));

    yup::Array<var> params;
    for (const auto& s : e->params)
        params.add (describeParam (s));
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

Reply getRig (const RigModel& model, const std::vector<Engine::BoundParam>& bound, const std::vector<std::string>& selection)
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
        if (const auto name = n.getProperty (ids::name, "").toString(); name.isNotEmpty())
            set (node, "name", name);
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
        const auto own = edits::paramsOf (n);
        if (e != nullptr)
        {
            for (const auto& s : own)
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
        // A Plugin's controls: what each is
        if (const auto controls = plugincontrols::parse (n.getProperty (ids::plugin_controls).toString().toStdString()); ! controls.empty())
        {
            auto names = object();
            for (const auto& c : controls)
                set (names, plugincontrols::paramId (c.slot), yup::String::fromUTF8 (c.name.c_str()));
            set (node, "plugin_controls", names);
        }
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
                for (const auto& sp : own)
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
    if (! selection.empty())
        set (r, "selected", strings (selection));
    return Reply::success (r);
}

//==============================================================================
/** What the tools of the Bindings and of the Visuals canvas call things. */
struct Words
{
    const char *kind, *all, *get, *connect, *insert;
};

const Words& wordsFor (EditCanvas canvas)
{
    static const Words bindings { "binding", "bindings", "get_bindings", "connect_binding", "insert_on_wire" };
    static const Words visuals { "visual", "visuals", "get_visuals", "connect_visual", "insert_on_visual_wire" };
    return canvas == EditCanvas::visuals ? visuals : bindings;
}

/** A canvas's blocks and wires; nullptr for the Rig, and where there are no visuals. */
BindingModel* blocksOf (Context& context, EditCanvas canvas)
{
    return canvas == EditCanvas::bindings ? &context.bindings() : canvas == EditCanvas::visuals ? context.visualModel() : nullptr;
}

/** A canvas as JSON ("" where it doesn't exist), to see whether it changed. */
yup::String jsonOf (Context& context, EditCanvas canvas)
{
    if (canvas == EditCanvas::rig)
        return context.rig().toJsonString();
    const auto* blocks = blocksOf (context, canvas);
    return blocks != nullptr ? blocks->toJsonString() : yup::String();
}

/** Only for canvases that exist. */
yup::UndoManager& undoOf (Context& context, EditCanvas canvas)
{
    return canvas == EditCanvas::rig ? context.rig().getUndoManager() : blocksOf (context, canvas)->getUndoManager();
}

const yup::DataTree& treeOf (Context& context, EditCanvas canvas)
{
    return canvas == EditCanvas::rig ? context.rig().getTree() : blocksOf (context, canvas)->getTree();
}

layout::Graph graphOf (Context& context, EditCanvas canvas)
{
    return canvas == EditCanvas::rig ? layout::rigGraph (context.rig()) : layout::bindingGraph (*blocksOf (context, canvas), &context.rig());
}

void replaceAll (Context& context, EditCanvas canvas, const yup::DataTree& tree, const std::string& name)
{
    if (canvas == EditCanvas::rig)
        edits::replaceAll (context.rig(), tree, name);
    else
        bedits::replaceAll (*blocksOf (context, canvas), tree, name);
}

/** `which` of arrange and undo ("" = the rig). */
std::optional<EditCanvas> canvasNamed (const std::string& which)
{
    if (which.empty() || which == "rig")
        return EditCanvas::rig;
    if (which == "bindings")
        return EditCanvas::bindings;
    if (which == "visuals")
        return EditCanvas::visuals;
    return std::nullopt;
}

constexpr const char* whichProblem = "which: \"rig\", \"bindings\" or \"visuals\".";
constexpr const char* noVisuals = "There are no visuals here (a candidate has only a rig and bindings): edit the live ones, without target.";

const std::vector<BindingRegistry::Entry>& entriesOf (EditCanvas canvas)
{
    return canvas == EditCanvas::visuals ? VisualRegistry::entries() : BindingRegistry::entries();
}

/** A block type of this canvas; nullptr if it has none of that name. */
const BindingBlockInfo* typeInfo (EditCanvas canvas, const std::string& type)
{
    for (const auto& e : entriesOf (canvas))
        if (type == e.type)
            return bedits::infoForType (type);
    return nullptr;
}

std::vector<std::string> blockTypes (EditCanvas canvas)
{
    std::vector<std::string> types;
    for (const auto& e : entriesOf (canvas))
        types.push_back (e.type);
    return types;
}

Reply listBlocks (EditCanvas canvas, const var& args)
{
    const auto only = lower (argText (args, "group"));
    std::vector<std::string> groupNames;
    std::vector<yup::Array<var>> groupBlocks;
    for (const auto& e : entriesOf (canvas))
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
        for (const auto& e : entriesOf (canvas))
            if (const auto* info = bedits::infoForType (e.type); info != nullptr
                && std::find (all.begin(), all.end(), std::string (info->group)) == all.end())
                all.push_back (info->group);
        return unknownType (std::string (wordsFor (canvas).kind) + " block group", argText (args, "group"), all);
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

bool endsWith (const std::string& text, const std::string& end)
{
    return text.size() >= end.size() && text.compare (text.size() - end.size(), end.size(), end) == 0;
}

const char* settingKind (const SettingSpec& spec)
{
    switch (spec.kind)
    {
        case SettingSpec::Kind::choice: return "choice";
        case SettingSpec::Kind::number: return "number";
        case SettingSpec::Kind::node: return "rig block id";
        case SettingSpec::Kind::param: return "rig param id";
        case SettingSpec::Kind::arg: return "argument";
        case SettingSpec::Kind::toVisuals: return "name of a ToVisuals block in the bindings";
        case SettingSpec::Kind::row: return "row";
        case SettingSpec::Kind::slot: return "the slot's name (text)";
        case SettingSpec::Kind::button: return "button (only the user presses it)";
        case SettingSpec::Kind::hidden:
            if (endsWith (spec.key, "_looks"))
                return "look numbers: all, none, or a list like 1,3";
            return endsWith (spec.key, "_lock") ? "a look number, 0 = not locked" : "text";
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

Reply describeBlock (EditCanvas canvas, const var& args)
{
    const auto type = argText (args, "type");
    const auto* info = typeInfo (canvas, type);
    if (info == nullptr)
        return unknownType (wordsFor (canvas).kind, type, blockTypes (canvas));

    auto r = object();
    set (r, "type", info->type);
    set (r, "group", info->group);
    const auto about = bdescriptions::about (type);
    set (r, "description", yup::String (about.empty() ? std::string (info->description) : about));
    set (r, "port_numbers", portNumbersNote);
    set (r, "inputs", bindingPorts (*info, true));
    set (r, "outputs", bindingPorts (*info, false));
    yup::Array<var> settings;
    bool rows = false;
    for (const auto& s : info->settings)
    {
        auto o = object();
        set (o, "key", s.key);
        set (o, "kind", settingKind (s));
        if (const auto* row = s.kind == SettingSpec::Kind::row ? drawRow (s.key) : nullptr)
        {
            rows = true;
            set (o, "modes", strings (splitChoices (row->modes)));
            if (*row->names != 0)
                set (o, "values", strings (splitChoices (row->names)));
        }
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
    set (r, "port_types", yup::String ("Value: a number (usually 0..1). Gate: on/off held. Trigger: one tick when it fires. "
                          "Index: a whole number (a choice). Vec2: an x/y pair. ")
                          + (canvas == EditCanvas::visuals ? "Look: a whole picture, only into a Look inlet. A Gate becomes a Trigger through an Edge."
                                                                       : "A Trigger can't feed a Target directly."));
    if (rows)
        set (r, "row_format", "A row is one text, \"<mode> <value>\". fixed takes one value (fixed 0.5). song, change and random draw from a range (song 0.2..0.8) "
                              "or a list (change 3, 5, 7; 3*2 counts twice). driven, mod_1 and mod_2 take from > to (driven 0 > 1). opposite and look take no value.");
    return Reply::success (r);
}

Reply getBlocks (const BindingModel& model, const RigModel& rig)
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
            if (name == bids::id || name == bids::type || name == bids::x || name == bids::y || name == focuskeys::property)
                continue;
            const auto value = b.getProperty (name);
            set (settings, name.toString().toRawUTF8(), value.isDouble() ? number (static_cast<double> (value)) : value);
        }
        set (block, "settings", settings);
        set (block, "summary", yup::String (bedits::summary (b, &rig)));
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

Reply getMeters (Context& context)
{
    yup::Array<var> list;
    for (const auto& m : context.meters())
    {
        auto o = object();
        set (o, "id", yup::String (m.id));
        if (const auto name = edits::nameOf (context.rig(), m.id); ! name.empty())
            set (o, "name", yup::String (name));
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
    auto rigInfo = object();
    set (rigInfo, "name", rig.getProperty (ids::name, ""));
    set (rigInfo, "blocks", count (rig, ids::Node));
    set (rigInfo, "cords", count (rig, ids::Cord));
    if (const auto selected = context.selection(); ! selected.empty())
        set (rigInfo, "selected", strings (selected));
    set (r, "rig", rigInfo);
    const auto describe = [&count] (const yup::DataTree& tree)
    {
        auto o = object();
        set (o, "name", tree.getProperty (bids::name, ""));
        set (o, "blocks", count (tree, bids::Block));
        set (o, "wires", count (tree, bids::Wire));
        return o;
    };
    set (r, "bindings", describe (context.bindings().getTree()));
    const auto* visualModel = context.visualModel();
    if (visualModel != nullptr)
    {
        set (r, "visuals", describe (visualModel->getTree()));
        if (const auto e = context.visualsError(); ! e.empty())
            set (r, "visuals_error", yup::String (e));
        if (const auto missing = visuals::unresolved (*visualModel, context.rig(), context.bindings()); ! missing.empty())
            set (r, "unresolved_visuals", strings (missing));
    }
    set (r, "control_protocol", protocolVersion);
    set (r, "can_edit", visualModel != nullptr ? "rig, bindings and visuals" : "rig and bindings");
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

Reply getScript (const RigModel& model, const var& args)
{
    const auto id = argText (args, "id");
    auto r = object();
    if (id.empty())
    {
        set (r, "guide", scriptGuide());
        return Reply::success (r);
    }
    const auto node = model.findNode (yup::String (id));
    if (! node.isValid())
        return noBlock (id);
    if (str (node, ids::type) != "Script")
        return Reply::failure (yup::String ("\"" + id + "\" is a " + str (node, ids::type) + " block: only Script blocks have a script."));
    const auto source = edits::script (model, id);
    set (r, "id", yup::String (id));
    set (r, "source", yup::String::fromUTF8 (source.c_str()));
    if (source.empty())
        set (r, "note", "It has none yet: the sound passes through.");
    else if (auto* host = ScriptHost::current())
    {
        const auto info = host->describe (source);
        set (r, "runs", info->ok);
        if (! info->problems.empty())
            set (r, "problems", describeProblems (*info));
    }
    return Reply::success (r);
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

/** Where a new box goes: x/y, below `near`, else below the lowest box; stepped right past any
    box in the way. `kind` is the boxes' child type (Rig Node or Bindings Block). */
std::pair<float, float> placeIn (const yup::DataTree& tree, const yup::Identifier& kind, const var& args, std::string& problem)
{
    static const yup::Identifier idKey ("id"), xKey ("x"), yKey ("y");
    const auto pos = [] (const yup::DataTree& n)
    {
        return std::pair<float, float> { static_cast<float> (static_cast<double> (n.getProperty (xKey, 0.0))),
                                         static_cast<float> (static_cast<double> (n.getProperty (yKey, 0.0))) };
    };
    if (args.hasProperty ("x") && args.hasProperty ("y"))
        return { static_cast<float> (static_cast<double> (args.getProperty ("x", 0.0))), static_cast<float> (static_cast<double> (args.getProperty ("y", 0.0))) };

    std::pair<float, float> at { 0.0f, 0.0f };
    if (const auto near = argText (args, "near"); ! near.empty())
    {
        bool found = false;
        for (int i = 0; i < tree.getNumChildren() && ! found; ++i)
            if (const auto n = tree.getChild (i); n.getType() == kind && n.getProperty (idKey).toString().toStdString() == near)
            {
                at = pos (n);
                at.second += 70.0f;
                found = true;
            }
        if (! found)
        {
            problem = "No block \"" + near + "\" to place it near.";
            return at;
        }
    }
    else
    {
        bool any = false;
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (const auto n = tree.getChild (i); n.getType() == kind)
            {
                const auto p = pos (n);
                if (! any || p.second > at.second)
                    at = { p.first, p.second + 70.0f };
                any = true;
            }
    }
    const auto occupied = [&] (std::pair<float, float> p)
    {
        for (int i = 0; i < tree.getNumChildren(); ++i)
            if (const auto n = tree.getChild (i); n.getType() == kind)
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

std::pair<float, float> placeFor (const RigModel& model, const var& args, std::string& problem)
{
    return placeIn (model.getTree(), ids::Node, args, problem);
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

/** A param spec of a block (edits::paramsOf), or nothing (problem set). */
std::optional<ParamSpec> findParam (const RigModel& model, const std::string& id, const std::string& param, std::string& problem)
{
    const auto* e = entryOf (model, id);
    if (e == nullptr)
    {
        problem = model.findNode (yup::String (id)).isValid() ? "\"" + id + "\" has an unknown type." : "No block \"" + id + "\".";
        return std::nullopt;
    }
    const auto params = edits::paramsOf (model, id);
    for (const auto& s : params)
        if (param == s.id)
            return s;
    problem = "\"" + id + "\" (" + e->type + (e->variant.empty() ? std::string() : " " + e->variant) + ") has no param \"" + param + "\". Its params:";
    for (const auto& s : params)
        problem += std::string (" ") + s.id;
    return std::nullopt;
}

/** A tool's `value` as this param takes it (clamped); false and `problem` if it doesn't. */
bool readValue (const ParamSpec& spec, const var& v, float& value, std::string& problem)
{
    const std::string param = spec.id;
    if (v.isBool())
    {
        if (spec.taper != Taper::toggle)
            problem = "\"" + param + "\" isn't a toggle: give a number.";
        value = static_cast<bool> (v) ? 1.0f : 0.0f;
    }
    else if (v.isString())
    {
        const auto parsed = parseParamValue (spec, v.toString().toStdString());
        if (! parsed)
            problem = "\"" + v.toString().toStdString() + "\" isn't a value of \"" + param + "\""
                    + (spec.choices != nullptr ? ". Its choices: " + choiceList (spec) : std::string (": give a number."));
        else
            value = *parsed;
    }
    else if (v.isInt() || v.isInt64() || v.isDouble())
    {
        value = std::clamp (static_cast<float> (static_cast<double> (v)), spec.min, spec.max);
        if (spec.taper == Taper::integer || spec.taper == Taper::toggle)
            value = std::round (value);
    }
    else
        problem = "Give value as a number, a choice name or true/false.";
    return problem.empty();
}

/** A level the live rig's 6 dB limit guards: any decibel param but a threshold. */
bool isLevel (const ParamSpec& spec)
{
    return spec.taper == Taper::decibels && lower (spec.id).find ("thresh") == std::string::npos;
}
} // namespace

//==============================================================================
bool takesTarget (const yup::String& tool)
{
    if (tool == "get_rig" || tool == "get_bindings" || tool == "get_script")
        return true;
    const auto* t = findTool (tool);
    return t != nullptr && ! t->readOnly && ! Studio::handles (tool) && ! isVisualTool (tool);
}

Reply Controller::handle (const yup::String& tool, const yup::var& args, Context& context)
{
    const auto target = args.getProperty ("target", var()).toString();
    if (target.isNotEmpty() && target != "live" && ! takesTarget (tool))
        return Reply::failure (tool + " doesn't take a target.");
    if (Studio::handles (tool))
    {
        if (auto* s = context.studio())
            return s->handle (tool, args, context);
        return Reply::failure (tool + " isn't available here (no candidates, takes or references).");
    }
    if (target.isNotEmpty() && target != "live")
    {
        auto* s = context.studio();
        if (s == nullptr)
            return Reply::failure ("No candidates here: target must be \"live\".");
        return s->onCandidate (target, tool, args);
    }
    if (tool == "status")
        return status (context);
    if (tool == "list_effect_blocks")
        return listEffectBlocks (args);
    if (tool == "describe_effect_block")
        return describeEffectBlock (args);
    if (tool == "get_rig")
        return getRig (context.rig(), context.boundParams(), context.selection());
    if (tool == "get_script")
        return getScript (context.rig(), args);
    if (tool == "list_binding_blocks")
        return listBlocks (EditCanvas::bindings, args);
    if (tool == "describe_binding_block")
        return describeBlock (EditCanvas::bindings, args);
    if (tool == "get_bindings")
        return getBlocks (context.bindings(), context.rig());
    if (tool == "list_visual_blocks")
        return listBlocks (EditCanvas::visuals, args);
    if (tool == "describe_visual_block")
        return describeBlock (EditCanvas::visuals, args);
    if (tool == "get_visuals")
        return context.visualModel() != nullptr ? getBlocks (*context.visualModel(), context.rig()) : Reply::failure (noVisuals);
    if (tool == "get_meters")
        return getMeters (context);
    // The edits of both canvases of blocks and wires, by their names on each
    static constexpr std::pair<const char*, const char*> blockEdits[] = {
        { "add_binding_block", "add_visual_block" }, { "delete_binding_blocks", "delete_visual_blocks" }, { "connect_binding", "connect_visual" },
        { "disconnect_binding", "disconnect_visual" }, { "insert_on_wire", "insert_on_visual_wire" }, { "set_binding_settings", "set_visual_settings" },
        { "move_binding_blocks", "move_visual_blocks" },
    };
    for (const auto& [onBindings, onVisuals] : blockEdits)
        if (tool == onBindings || tool == onVisuals)
            return editBlocks (onBindings, tool == onVisuals ? EditCanvas::visuals : EditCanvas::bindings, args, context);
    if (findTool (tool) != nullptr)
        return edit (tool, args, context);
    return Reply::failure ("Unknown tool: " + tool);
}

Reply Controller::edit (const yup::String& tool, const yup::var& args, Context& context)
{
    auto& model = context.rig();
    auto r = object();
    EditReport report;
    noticeHandEdits (context);
    const auto done = [&]
    {
        noteEdit (context, report);
        return Reply::success (r);
    };

    if (tool == "add_block")
    {
        const auto type = argText (args, "type"), variant = argText (args, "variant");
        if (findCatalogEntry (type, variant) == nullptr)
            return describeEffectBlock (args);  // its errors name the right type or variants
        std::string problem;
        const bool given = args.hasProperty ("x") && args.hasProperty ("y");
        const auto [x, y] = given || ! argText (args, "near").empty() ? placeFor (model, args, problem) : provisionalPlace (context, EditCanvas::rig);
        if (! problem.empty())
            return Reply::failure (yup::String (problem));
        const auto id = edits::addBlock (model, type, variant, x, y);
        if (id.empty())
            return Reply::failure ("The editor refused to add it.");
        if (! given)
            agentPlaced[EditCanvas::rig][id] = { x, y };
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
        const auto before = model.toJsonString();
        if (! edits::connect (model, from, fromPort, to, toPort))
            return Reply::failure ("The editor refused that cord.");
        set (r, "cord", static_cast<int> (edits::cords (model).size()) - 1);
        report.blocks = { from, to };
        for (const auto& id : placeFromCords (context, EditCanvas::rig, { from, to }, before, "Connect"))
            report.blocks.insert (id);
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
        const auto before = model.toJsonString();
        if (! edits::insertOnCord (model, id, index))
            return Reply::failure (yup::String ("\"" + id + "\" can't go into that cord: its inlet 0 and outlet 0 must be of the cord's kind (audio or modulation)."));
        report.blocks = { str (cord, ids::from), id, str (cord, ids::to) };
        for (const auto& moved : placeFromCords (context, EditCanvas::rig, { id }, before, "Insert"))
            report.blocks.insert (moved);
        set (r, "inserted", yup::String (id));
        set (r, "between", strings ({ str (cord, ids::from), str (cord, ids::to) }));
        return done();
    }

    if (tool == "set_param")
    {
        const auto id = argText (args, "id"), param = argText (args, "param");
        std::string problem;
        const auto spec = findParam (model, id, param, problem);
        if (! spec)
            return Reply::failure (yup::String (problem));
        float value = 0.0f;
        if (! readValue (*spec, args.getProperty ("value", var()), value, problem))
            return Reply::failure (yup::String (problem));

        const float previous = storedValue (model, id, *spec);
        if (limitRises && isLevel (*spec) && value > previous + maxRiseDb)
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

    if (tool == "set_params")
    {
        // Everything is checked before anything changes: it all lands, in one undo step, or none
        const auto* params = args.getProperty ("params", var()).getArray();
        const auto* cordList = args.getProperty ("cords", var()).getArray();
        const auto at = [] (const char* list, int i, const std::string& problem)
        { return Reply::failure (yup::String (std::string (list) + "[" + std::to_string (i) + "]: " + problem + " Nothing was changed.")); };
        std::vector<edits::ParamValue> values;
        std::vector<std::pair<int, bool>> compensation;
        yup::Array<var> changed, changedCords, warnings;
        float rise = 0.0f;
        const auto bound = context.boundParams();
        for (int i = 0; params != nullptr && i < params->size(); ++i)
        {
            const auto& p = params->getReference (i);
            const auto id = argText (p, "id"), param = argText (p, "param");
            std::string problem;
            const auto spec = findParam (model, id, param, problem);
            float value = 0.0f;
            if (! spec || ! readValue (*spec, p.getProperty ("value", var()), value, problem))
                return at ("params", i, problem);
            for (const auto& other : values)
                if (other.id == id && other.param == param)
                    return at ("params", i, "\"" + id + "\" " + param + " is there twice.");
            const float previous = storedValue (model, id, *spec);
            if (isLevel (*spec))
                rise += std::max (0.0f, value - previous);
            values.push_back ({ id, param, value });
            auto c = object();
            set (c, "id", yup::String (id));
            set (c, "param", yup::String (param));
            set (c, "value", paramValue (*spec, value));
            set (c, "previous", paramValue (*spec, previous));
            changed.add (c);
            report.blocks.insert (id);
            for (const auto& b : bound)
                if (b.node == id && b.param == param)
                    warnings.add (yup::String (id + " " + param + " is driven by a binding (Target " + (b.targets.empty() ? std::string ("?") : b.targets.front())
                                               + "): it overwrites this value while the bindings run."));
        }
        const auto all = edits::cords (model);
        for (int i = 0; cordList != nullptr && i < cordList->size(); ++i)
        {
            const auto& c = cordList->getReference (i);
            std::string problem;
            const int index = findCord (model, c, problem);
            const auto on = c.getProperty ("latency_compensation", var());
            if (index >= 0 && ! on.isBool())
                problem = "latency_compensation is true or false.";
            for (const auto& other : compensation)
                if (index >= 0 && other.first == index)
                    problem = "that cord is there twice.";
            if (! problem.empty())
                return at ("cords", i, problem);
            compensation.push_back ({ index, static_cast<bool> (on) });
            const auto& cord = all[static_cast<std::size_t> (index)];
            auto e = object();
            set (e, "index", index);
            set (e, "from", yup::String (str (cord, ids::from)));
            set (e, "to", yup::String (str (cord, ids::to)));
            set (e, "latency_compensation", on);
            set (e, "previous", edits::compensates (cord));
            changedCords.add (e);
            report.blocks.insert (str (cord, ids::from));
            report.blocks.insert (str (cord, ids::to));
        }
        if (values.empty() && compensation.empty())
            return Reply::failure ("Give params (a list of id, param, value), cords (a list of cords with latency_compensation), or both.");
        // Blocks in series add up, so the limit is on all the rises together
        if (limitRises && rise > maxRiseDb + 1.0e-3f)
            return Reply::failure (yup::String ("Those levels rise by " + std::to_string (static_cast<int> (std::ceil (rise))) + " dB in all; on the live rig one call may raise them by "
                                                + std::to_string (static_cast<int> (maxRiseDb)) + " dB together (a safety limit). Use a candidate, or go in steps. Nothing was changed."));
        edits::setParams (model, values, compensation);
        if (! changed.isEmpty())
            set (r, "params", changed);
        if (! changedCords.isEmpty())
            set (r, "cords", changedCords);
        if (! warnings.isEmpty())
            set (r, "warnings", warnings);
        return done();
    }

    if (tool == "write_script")
    {
        const auto id = argText (args, "id"), source = argText (args, "source");
        const auto node = model.findNode (yup::String (id));
        if (! node.isValid())
            return noBlock (id);
        if (str (node, ids::type) != "Script")
            return Reply::failure (yup::String ("\"" + id + "\" is a " + str (node, ids::type) + " block: add_block type Script, then give that one the text."));
        auto* host = ScriptHost::current();
        if (host == nullptr)
            return Reply::failure ("Scripts don't run here.");
        const auto info = host->describe (source);
        if (! info->ok)
        {
            std::string text = "Nothing was changed: it doesn't compile.";
            for (const auto& p : info->problems)
                if (p.error)
                    text += "\n" + p.toString();
            return Reply::failure (yup::String::fromUTF8 (text.c_str()));
        }
        float load = 0.0f;
        if (const auto why = host->tryOut (source, &load); ! why.empty())
            return Reply::failure (yup::String::fromUTF8 (("Nothing was changed: " + why + ".").c_str()));
        const bool changed = edits::setScript (model, id, source);
        set (r, "id", yup::String (id));
        set (r, "name", yup::String::fromUTF8 (info->name.c_str()));
        yup::Array<var> params;
        for (const auto& s : info->params)
            params.add (describeParam (s));
        set (r, "params", params);
        set (r, "cpu_percent", number (load * 100.0f));
        if (info->latency > 0)
            set (r, "latency_samples", info->latency);
        if (! info->problems.empty())
            set (r, "warnings", describeProblems (*info));
        if (! changed)
        {
            set (r, "unchanged", "It has this script already.");
            return Reply::success (r);
        }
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

    if (tool == "set_block_name")
    {
        const auto id = argText (args, "id");
        if (! model.findNode (yup::String (id)).isValid())
            return noBlock (id);
        if (! args.getProperty ("name", var()).isString())
            return Reply::failure ("Give name (\"\" removes it).");
        const auto previous = edits::nameOf (model, id);
        const bool changed = edits::setName (model, id, argText (args, "name"));
        set (r, "id", yup::String (id));
        set (r, "name", yup::String (edits::nameOf (model, id)));
        set (r, "previous", yup::String (previous));
        if (! changed)
            return Reply::success (r);
        report.blocks = { id };
        report.recompile = false;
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

    if (tool == "arrange")
        return arrange (args, context);

    if (tool == "undo")
    {
        if (batch.open)
            return Reply::failure ("End the batch first (end_batch); then undo takes the whole batch back in one step.");
        const int steps = std::clamp (intArg (args, "steps", 1), 1, 50);
        const auto which = canvasNamed (argText (args, "which"));
        if (! which)
            return Reply::failure (whichProblem);
        if (*which == EditCanvas::visuals && context.visualModel() == nullptr)
            return Reply::failure (noVisuals);
        report.canvas = *which;
        auto& undoManager = undoOf (context, *which);
        int undone = 0;
        while (undone < steps && undoManager.undo())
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
        for (const auto canvas : editCanvases)
            batch.sides[canvas].startJson = batch.sides[canvas].lastJson = jsonOf (context, canvas);
        set (r, "batch", yup::String (batch.label));
        return Reply::success (r);
    }

    if (tool == "end_batch")
        return endBatch (context);

    return Reply::failure ("Unknown tool: " + tool);
}

namespace
{
std::string bstr (const yup::DataTree& t, const yup::Identifier& p)
{
    return t.getProperty (p).toString().toStdString();
}

/** A port by number or by name; -1 and problem set if none. */
int bindingPort (const BindingBlockInfo& info, const std::string& id, const var& value, bool input, std::string& problem)
{
    const auto& list = input ? info.inputs : info.outputs;
    const char* what = input ? "inlet" : "outlet";
    if (value.isVoid())
    {
        if (list.empty())
            problem = "\"" + id + "\" (" + info.type + ") has no " + what + "s.";
        return list.empty() ? -1 : 0;
    }
    if (value.isString())
    {
        const auto name = value.toString().toStdString();
        for (std::size_t i = 0; i < list.size(); ++i)
            if (name == list[i].name)
                return static_cast<int> (i);
    }
    else
    {
        const int p = static_cast<int> (value);
        if (p >= 0 && p < static_cast<int> (list.size()))
            return p;
    }
    problem = "\"" + id + "\" (" + info.type + ") has no " + what + " " + value.toString().toStdString() + ". Its " + what + "s:";
    for (std::size_t i = 0; i < list.size(); ++i)
        problem += " " + std::to_string (i) + " " + list[i].name + " (" + toString (list[i].type) + ")";
    if (list.empty())
        problem += " none";
    return -1;
}

bool bindingReaches (const BindingModel& model, const std::string& from, const std::string& to)
{
    std::vector<std::string> stack { from }, seen;
    while (! stack.empty())
    {
        const auto at = stack.back();
        stack.pop_back();
        if (at == to)
            return true;
        if (std::find (seen.begin(), seen.end(), at) != seen.end())
            continue;
        seen.push_back (at);
        for (const auto& w : bedits::wires (model))
            if (bstr (w, bids::from) == at)
                stack.push_back (bstr (w, bids::to));
    }
    return false;
}

/** A wire named by index or by its ends (ports by number or name); -1 and problem if none. */
int findWire (const BindingModel& model, const Words& words, const var& args, std::string& problem)
{
    const auto all = bedits::wires (model);
    if (args.hasProperty ("index"))
    {
        const int i = intArg (args, "index", -1);
        if (i < 0 || i >= static_cast<int> (all.size()))
            problem = "No wire " + std::to_string (i) + ": the " + words.all + " have " + std::to_string (all.size()) + " (" + words.get + " lists them).";
        return problem.empty() ? i : -1;
    }
    const auto from = argText (args, "from"), to = argText (args, "to");
    if (from.empty() || to.empty())
    {
        problem = "Name the wire by index, or by from and to.";
        return -1;
    }
    const auto* a = bedits::infoFor (model, from);
    const auto* b = bedits::infoFor (model, to);
    if (a == nullptr || b == nullptr)
    {
        problem = std::string ("No ") + words.kind + " block \"" + (a == nullptr ? from : to) + "\".";
        return -1;
    }
    const int fromPort = bindingPort (*a, from, args.getProperty ("from_port", var()), false, problem);
    const int toPort = fromPort < 0 ? -1 : bindingPort (*b, to, args.getProperty ("to_port", var()), true, problem);
    if (toPort < 0)
        return -1;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (bstr (all[i], bids::from) == from && static_cast<int> (all[i].getProperty (bids::fromPort)) == fromPort
            && bstr (all[i], bids::to) == to && static_cast<int> (all[i].getProperty (bids::toPort)) == toPort)
            return static_cast<int> (i);
    problem = "No wire from " + from + " outlet " + std::to_string (fromPort) + " to " + to + " inlet " + std::to_string (toPort) + ".";
    return -1;
}

/** Checks one setting against its spec and gives the value to store (a choice by its own
    spelling, a number as a number). */
std::optional<var> settingValue (const SettingSpec& spec, const var& value, std::string& problem)
{
    switch (spec.kind)
    {
        case SettingSpec::Kind::choice:
        {
            const auto wanted = lower (value.toString().toStdString());
            for (const auto& c : splitChoices (spec.choices))
                if (lower (c) == wanted)
                    return var (yup::String (c));
            problem = "\"" + value.toString().toStdString() + "\" isn't a choice of " + spec.key + ". Its choices:";
            for (const auto& c : splitChoices (spec.choices))
                problem += " " + c;
            return std::nullopt;
        }
        case SettingSpec::Kind::number:
        {
            if (value.isInt() || value.isInt64() || value.isDouble())
                return number (static_cast<double> (value));
            const auto text = value.toString().toStdString();
            char* end = nullptr;
            const double d = std::strtod (text.c_str(), &end);
            if (! text.empty() && end != text.c_str())
                return number (d);
            problem = spec.key + std::string (" takes a number.");
            return std::nullopt;
        }
        case SettingSpec::Kind::row:
        {
            const auto text = value.toString().trim();
            if (const auto* row = drawRow (spec.key))
            {
                DrawRow parsed;
                problem = draw::parseRow (text.toStdString(), *row, parsed);
                if (! problem.empty())
                {
                    problem += ". A row is \"<mode> <value>\", e.g. \"" + std::string (row->standard) + "\"; modes:";
                    for (const auto& mode : splitChoices (row->modes))
                        problem += " " + mode;
                    return std::nullopt;
                }
            }
            return var (text);
        }
        case SettingSpec::Kind::button:
            problem = spec.key + std::string (" is a button, not a setting: only the user presses it.");
            return std::nullopt;
        case SettingSpec::Kind::hidden:
        {
            const auto text = value.toString().trim().toStdString();
            const std::string digits = "123456";
            static_assert (scenes::numLooks == 6);
            if (endsWith (spec.key, "_looks"))
            {
                if (text != "all" && text != "none" && (text.empty() || text.find_first_not_of (digits + ", ") != std::string::npos))
                {
                    problem = spec.key + std::string (": all, none, or look numbers (1 to 6) like 1,3.");
                    return std::nullopt;
                }
                return var (yup::String (scenes::ticksText (scenes::ticksFrom (text))));
            }
            if (endsWith (spec.key, "_lock") && (text.size() != 1 || ("0" + digits).find (text) == std::string::npos))
            {
                problem = spec.key + std::string (": a look number (1 to 6), or 0 for not locked.");
                return std::nullopt;
            }
            return var (yup::String (text));
        }
        case SettingSpec::Kind::node:
        case SettingSpec::Kind::param:
        case SettingSpec::Kind::arg:
        case SettingSpec::Kind::toVisuals:
        case SettingSpec::Kind::slot:
        case SettingSpec::Kind::text:
        case SettingSpec::Kind::midiIn:
        case SettingSpec::Kind::midiOut:
            return var (value.toString());
    }
    return std::nullopt;
}

/** Applies `settings` (an object) to a block in one undo step; false and problem if any is bad
    (then nothing changes). Warnings for a Target that won't resolve go in `notes`. */
bool applySettings (Context& context, EditCanvas canvas, const std::string& id, const var& settings, std::string& problem, std::vector<std::string>& notes)
{
    auto& model = *blocksOf (context, canvas);
    const auto* info = bedits::infoFor (model, id);
    if (info == nullptr)
    {
        problem = std::string ("No ") + wordsFor (canvas).kind + " block \"" + id + "\".";
        return false;
    }
    const auto* obj = settings.getDynamicObject();
    if (obj == nullptr)
    {
        problem = "settings: an object of key: value.";
        return false;
    }
    std::vector<std::pair<std::string, var>> values;
    for (const auto& p : obj->getProperties())
    {
        const auto key = p.name.toString().toStdString();
        const SettingSpec* spec = nullptr;
        for (const auto& sp : info->settings)
            if (key == sp.key)
                spec = &sp;
        if (spec == nullptr)
        {
            problem = std::string (info->type) + " has no setting \"" + key + "\". Its settings:";
            for (const auto& sp : info->settings)
                problem += std::string (" ") + sp.key;
            if (info->settings.empty())
                problem += " none";
            return false;
        }
        const auto v = settingValue (*spec, p.value, problem);
        if (! v)
            return false;
        values.push_back ({ key, *v });
        if (spec->kind == SettingSpec::Kind::midiIn || spec->kind == SettingSpec::Kind::midiOut)
            values.push_back ({ "device_id", var (yup::String()) });  // found by name until the user picks it
    }

    // A Target's node and param: say when they won't resolve, and keep the node's type as the
    // fallback (as the settings panel does)
    const auto block = model.findBlock (yup::String (id));
    std::string node = bstr (block, yup::Identifier ("node")), param = bstr (block, yup::Identifier ("param"));
    bool nodeSet = false;
    for (const auto& [k, v] : values)
    {
        if (k == "node")
        {
            node = v.toString().toStdString();
            nodeSet = true;
        }
        if (k == "param")
            param = v.toString().toStdString();
    }
    if (nodeSet)
    {
        const auto rigNode = context.rig().findNode (yup::String (node));
        values.push_back ({ "node_type", rigNode.isValid() ? rigNode.getProperty (ids::type) : var ("") });
        if (! rigNode.isValid() && canvas == EditCanvas::bindings)
            notes.push_back ("The rig has no block \"" + node + "\": this Target does nothing until it does.");
    }
    if (! node.empty() && ! param.empty())
        if (entryOf (context.rig(), node) != nullptr)
        {
            bool found = false;
            for (const auto& sp : edits::paramsOf (context.rig(), node))
                found = found || param == sp.id;
            if (! found)
                notes.push_back ("\"" + node + "\" has no param \"" + param + "\": describe_effect_block lists them.");
        }
    if (! values.empty())
        bedits::set (model, id, values);
    if (canvas == EditCanvas::visuals)
    {
        const auto missing = visuals::unresolved (*context.visualModel(), context.rig(), context.bindings());
        if (std::find (missing.begin(), missing.end(), id) != missing.end())
        {
            const std::string type = info->type;
            if (type == "FromBindings")
            {
                std::string names;
                for (const auto& n : visuals::toVisualsNames (context.bindings()))
                    names += (names.empty() ? "" : ", ") + ("\"" + n + "\"");
                notes.push_back ("The bindings have no ToVisuals block with that name" + (names.empty() ? std::string() : " (they have " + names + ")")
                                 + ": this block gives nothing until they do (add_binding_block ToVisuals).");
            }
            else
                notes.push_back (std::string ("node isn't a ") + (type == "FromRig" ? "VFX Send" : type == "LooperState" ? "Looper" : "Noise Gate")
                                 + " in the rig: this block gives nothing until it is (get_rig lists the ids).");
        }
    }
    return true;
}
} // namespace

Reply Controller::editBlocks (const yup::String& tool, EditCanvas canvas, const yup::var& args, Context& context)
{
    auto* blocks = blocksOf (context, canvas);
    if (blocks == nullptr)
        return Reply::failure (noVisuals);
    auto& model = *blocks;
    const auto& words = wordsFor (canvas);
    auto r = object();
    EditReport report;
    report.canvas = canvas;
    noticeHandEdits (context);
    const auto done = [&]
    {
        noteEdit (context, report);
        if (canvas == EditCanvas::bindings)
            set (r, "compiles", "In the background: status shows bindings_error or unresolved_targets if something is off.");
        else if (const auto e = context.visualsError(); ! e.empty())
            set (r, "visuals_error", yup::String (e + " (until that is put right, the bell goes on with the visuals as they last ran)"));
        return Reply::success (r);
    };
    const auto noSuchBlock = [&words] (const std::string& id)
    {
        return Reply::failure (yup::String (std::string ("No ") + words.kind + " block \"" + id + "\" (" + words.get + " lists the ids)."));
    };

    if (tool == "add_binding_block")
    {
        const auto type = argText (args, "type");
        const auto* info = typeInfo (canvas, type);
        if (info == nullptr)
            return describeBlock (canvas, args);  // names the right type
        std::string problem;
        const bool given = args.hasProperty ("x") && args.hasProperty ("y");
        const auto [x, y] = given || ! argText (args, "near").empty() ? placeIn (model.getTree(), bids::Block, args, problem)
                                                                       : provisionalPlace (context, canvas);
        if (! problem.empty())
            return Reply::failure (yup::String (problem));
        // Check the settings before adding anything
        const auto settings = args.getProperty ("settings", var());
        if (const auto* obj = settings.getDynamicObject())
            for (const auto& p : obj->getProperties())
            {
                const SettingSpec* spec = nullptr;
                for (const auto& sp : info->settings)
                    if (p.name.toString().toStdString() == sp.key)
                        spec = &sp;
                if (spec == nullptr)
                {
                    std::string text = std::string (info->type) + " has no setting \"" + p.name.toString().toStdString() + "\". Its settings:";
                    for (const auto& sp : info->settings)
                        text += std::string (" ") + sp.key;
                    return Reply::failure (yup::String (text));
                }
                if (! settingValue (*spec, p.value, problem))
                    return Reply::failure (yup::String (problem));
            }
        const auto id = bedits::addBlock (model, type, x, y);
        if (id.empty())
            return Reply::failure ("The editor refused to add it.");
        if (! given)
            agentPlaced[canvas][id] = { x, y };
        std::vector<std::string> notes;
        if (settings.isObject() && ! applySettings (context, canvas, id, settings, problem, notes))
            return Reply::failure (yup::String (problem));  // checked above: shouldn't happen
        set (r, "id", yup::String (id));
        set (r, "type", info->type);
        set (r, "x", number (x));
        set (r, "y", number (y));
        set (r, "inlets", bindingPorts (*info, true));
        set (r, "outlets", bindingPorts (*info, false));
        if (! notes.empty())
            set (r, "warnings", strings (notes));
        report.blocks = { id };
        return done();
    }

    if (tool == "delete_binding_blocks")
    {
        std::vector<std::string> ids;
        if (const auto* list = args.getProperty ("ids", var()).getArray())
            for (const auto& v : *list)
                ids.push_back (v.toString().toStdString());
        if (ids.empty())
            return Reply::failure ("Give the ids to delete.");
        for (const auto& id : ids)
            if (! model.findBlock (yup::String (id)).isValid())
                return noSuchBlock (id);
        for (const auto& w : bedits::wires (model))
        {
            const auto from = bstr (w, bids::from), to = bstr (w, bids::to);
            const bool fromGone = std::find (ids.begin(), ids.end(), from) != ids.end();
            const bool toGone = std::find (ids.begin(), ids.end(), to) != ids.end();
            if (toGone && ! fromGone)
                report.blocks.insert (from);
            if (fromGone && ! toGone)
                report.blocks.insert (to);
        }
        bedits::deleteBlocks (model, ids);
        set (r, "deleted", strings (ids));
        return done();
    }

    if (tool == "connect_binding")
    {
        const auto from = argText (args, "from"), to = argText (args, "to");
        const auto* a = bedits::infoFor (model, from);
        const auto* b = bedits::infoFor (model, to);
        if (a == nullptr)
            return noSuchBlock (from);
        if (b == nullptr)
            return noSuchBlock (to);
        if (from == to)
            return Reply::failure ("A block can't feed itself.");
        std::string problem;
        const int fromPort = bindingPort (*a, from, args.getProperty ("from_port", var()), false, problem);
        if (fromPort < 0)
            return Reply::failure (yup::String (problem));
        const int toPort = bindingPort (*b, to, args.getProperty ("to_port", var()), true, problem);
        if (toPort < 0)
            return Reply::failure (yup::String (problem));
        const auto outType = a->outputs[static_cast<std::size_t> (fromPort)].type;
        const auto inType = b->inputs[static_cast<std::size_t> (toPort)].type;
        if (! canConnect (outType, inType))
            return Reply::failure (yup::String (std::string ("Types don't connect: ") + from + " " + a->outputs[static_cast<std::size_t> (fromPort)].name + " ("
                                                + toString (outType) + ") can't feed " + to + " " + b->inputs[static_cast<std::size_t> (toPort)].name + " ("
                                                + toString (inType) + ")." + (outType == PortType::trigger ? " Put a Toggle, Logic or Gate block between."
                                                                                     : inType == PortType::trigger ? " Put an Edge block between (rise or fall)." : "")));
        if (bindingReaches (model, to, from))
            return Reply::failure (yup::String ("That would make a loop: \"" + to + "\" already feeds \"" + from + "\"."));
        std::string replaced;
        for (const auto& w : bedits::wires (model))
            if (bstr (w, bids::to) == to && static_cast<int> (w.getProperty (bids::toPort)) == toPort)
                replaced = bstr (w, bids::from);
        if (replaced == from)
        {
            for (const auto& w : bedits::wires (model))
                if (bstr (w, bids::to) == to && static_cast<int> (w.getProperty (bids::toPort)) == toPort
                    && static_cast<int> (w.getProperty (bids::fromPort)) == fromPort)
                    return Reply::failure ("That wire exists already.");
        }
        const auto before = model.toJsonString();
        if (! bedits::connect (model, from, fromPort, to, toPort))
            return Reply::failure ("The editor refused that wire.");
        set (r, "from", yup::String (from + "." + a->outputs[static_cast<std::size_t> (fromPort)].name));
        set (r, "to", yup::String (to + "." + b->inputs[static_cast<std::size_t> (toPort)].name));
        if (! replaced.empty())
            set (r, "replaced", yup::String ("An inlet takes one wire: the one from " + replaced + " was removed."));
        report.blocks = { from, to };
        for (const auto& moved : placeFromCords (context, canvas, { from, to }, before, "Connect"))
            report.blocks.insert (moved);
        return done();
    }

    if (tool == "disconnect_binding")
    {
        std::string problem;
        const int index = findWire (model, words, args, problem);
        if (index < 0)
            return Reply::failure (yup::String (problem));
        const auto w = bedits::wires (model)[static_cast<std::size_t> (index)];
        report.blocks = { bstr (w, bids::from), bstr (w, bids::to) };
        bedits::disconnect (model, index);
        set (r, "removed", index);
        set (r, "note", "Wire indices after it moved down by one.");
        return done();
    }

    if (tool == "insert_on_wire")
    {
        const auto id = argText (args, "id");
        if (! model.findBlock (yup::String (id)).isValid())
            return noSuchBlock (id);
        std::string problem;
        const int index = findWire (model, words, args, problem);
        if (index < 0)
            return Reply::failure (yup::String (problem));
        for (const auto& w : bedits::wires (model))
            if (bstr (w, bids::from) == id || bstr (w, bids::to) == id)
                return Reply::failure (yup::String ("\"" + id + "\" has wires already: " + words.insert + " needs an unconnected block (use " + words.connect + ")."));
        const auto w = bedits::wires (model)[static_cast<std::size_t> (index)];
        const auto before = model.toJsonString();
        if (! bedits::insertOnCord (model, id, index))
            return Reply::failure (yup::String ("\"" + id + "\" can't go into that wire: its inlet 0 must take the wire's type and its outlet 0 must feed the target's inlet."));
        report.blocks = { bstr (w, bids::from), id, bstr (w, bids::to) };
        for (const auto& moved : placeFromCords (context, canvas, { id }, before, "Insert"))
            report.blocks.insert (moved);
        set (r, "inserted", yup::String (id));
        set (r, "between", strings ({ bstr (w, bids::from), bstr (w, bids::to) }));
        return done();
    }

    if (tool == "set_binding_settings")
    {
        const auto id = argText (args, "id");
        if (! model.findBlock (yup::String (id)).isValid())
            return noSuchBlock (id);
        std::string problem;
        std::vector<std::string> notes;
        if (! applySettings (context, canvas, id, args.getProperty ("settings", var()), problem, notes))
            return Reply::failure (yup::String (problem));
        set (r, "id", yup::String (id));
        set (r, "summary", yup::String (bedits::summary (model.findBlock (yup::String (id)), &context.rig())));
        if (! notes.empty())
            set (r, "warnings", strings (notes));
        report.blocks = { id };
        return done();
    }

    if (tool == "move_binding_blocks")
    {
        std::vector<std::pair<std::string, std::pair<float, float>>> moves;
        if (const auto* list = args.getProperty ("moves", var()).getArray())
            for (const auto& m : *list)
            {
                const auto id = m.getProperty ("id", "").toString().toStdString();
                if (! model.findBlock (yup::String (id)).isValid())
                    return noSuchBlock (id);
                moves.push_back ({ id, { static_cast<float> (static_cast<double> (m.getProperty ("x", 0.0))),
                                         static_cast<float> (static_cast<double> (m.getProperty ("y", 0.0))) } });
                report.blocks.insert (id);
            }
        if (moves.empty())
            return Reply::failure ("Give moves: [{id, x, y}, ...].");
        bedits::moveBlocks (model, moves);
        report.recompile = false;
        set (r, "moved", static_cast<int> (moves.size()));
        noteEdit (context, report);
        return Reply::success (r);
    }

    return Reply::failure ("Unknown tool: " + tool);
}

void Controller::noticeHandEdits (Context& context)
{
    // YUP's transaction count isn't reliable (its grouping timer adds empty ones), so a batch
    // tracks each model by snapshot: a change between the batch's own edits was made by hand
    for (const auto canvas : editCanvases)
        if (batch.open && ! batch.byHand && jsonOf (context, canvas) != batch.sides[canvas].lastJson)
            batch.byHand = true;
}

void Controller::noteEdit (Context& context, const EditReport& report)
{
    if (batch.open)
    {
        auto& side = batch.sides[report.canvas];
        side.touched.insert (report.blocks.begin(), report.blocks.end());
        auto json = jsonOf (context, report.canvas);
        if (json != side.lastJson)
            ++side.aiSteps;
        side.lastJson = std::move (json);
    }
    context.committed (report);
}

Reply Controller::endBatch (Context& context)
{
    if (! batch.open)
        return Reply::failure ("No batch is open.");
    noticeHandEdits (context);
    const auto b = batch;
    batch = {};
    for (const auto canvas : editCanvases)
        lastTouched[canvas] = b.sides[canvas].touched;
    auto r = object();

    // Per model: undo the batch's steps; if that lands exactly where it began, replay the end
    // state as one step. Else (edits by hand in between) put everything back as it was.
    const auto fold = [&] (EditCanvas canvas, const char* name)
    {
        const auto& side = b.sides[canvas];
        auto o = object();
        set (o, "steps", side.aiSteps);
        if (side.aiSteps == 0)
            return o;
        bool folded = side.aiSteps == 1 && ! b.byHand;
        if (side.aiSteps > 1 && ! b.byHand)
        {
            // Undo until the model is back where the batch began (an edit can be more than
            // one undo step, e.g. a block added with its settings); no hand edits came between
            auto& undo = undoOf (context, canvas);
            const auto end = treeOf (context, canvas).clone();
            int undone = 0;
            while (undone < 4 * side.aiSteps + 8 && jsonOf (context, canvas) != side.startJson && undo.undo())
                ++undone;
            if (jsonOf (context, canvas) == side.startJson)
            {
                replaceAll (context, canvas, end, b.label);
                folded = true;
            }
            else
                for (int i = 0; i < undone; ++i)
                    undo.redo();
        }
        set (o, "folded", folded);
        if (! folded && side.aiSteps > 1)
            set (o, "note", yup::String ("The ") + name + " was also edited by hand during the batch, so its edits stay separate undo steps.");
        EditReport report;
        report.blocks = side.touched;
        report.canvas = canvas;
        context.committed (report);
        return o;
    };

    set (r, "rig", fold (EditCanvas::rig, "rig"));
    set (r, "bindings", fold (EditCanvas::bindings, "bindings"));
    if (context.visualModel() != nullptr)
        set (r, "visuals", fold (EditCanvas::visuals, "visuals"));
    set (r, "undo_step", yup::String (b.label));
    set (r, "note", "cmd+Z in each editor (Rig, Bindings, Visuals) takes its part back in one step.");
    return Reply::success (r);
}

std::pair<float, float> Controller::provisionalPlace (Context& context, EditCanvas canvas) const
{
    const auto g = graphOf (context, canvas);
    if (g.nodes.empty())
        return { 0.0f, 0.0f };
    float right = std::numeric_limits<float>::lowest(), top = std::numeric_limits<float>::max();
    for (const auto& n : g.nodes)
        right = std::max (right, n.x + n.span()), top = std::min (top, n.y);
    return { std::round (right + layout::Options().componentGap), top };
}

std::vector<std::string> Controller::placeFromCords (Context& context, EditCanvas canvas, const std::set<std::string>& ends,
                                                     const yup::String& startJson, const char* label)
{
    auto& placed = agentPlaced[canvas];
    auto g = graphOf (context, canvas);
    // Forget blocks that are gone or that the user has moved since
    for (auto it = placed.begin(); it != placed.end();)
    {
        const auto n = std::find_if (g.nodes.begin(), g.nodes.end(), [&it] (const layout::Node& node) { return node.id == it->first; });
        if (n == g.nodes.end() || n->x != it->second.first || n->y != it->second.second)
            it = placed.erase (it);
        else
            ++it;
    }
    bool any = false;
    for (auto& n : g.nodes)
    {
        n.fixed = ! (ends.count (n.id) > 0 && placed.count (n.id) > 0);
        any = any || ! n.fixed;
    }
    if (! any)
        return {};
    layout::Options options;
    options.placeOnly = true;
    const auto moves = layout::movesFor (g, layout::tidy (g, options));
    if (moves.empty())
        return {};
    if (canvas == EditCanvas::rig)
        edits::moveBlocks (context.rig(), moves);
    else
        bedits::moveBlocks (*blocksOf (context, canvas), moves);
    for (const auto& [id, pos] : moves)
        if (placed.count (id) > 0)
            placed[id] = pos;

    // One undo step with the edit: outside a batch, put the model back as it was and replay the
    // end state (a batch folds its steps itself)
    if (! batch.open)
    {
        auto& undo = undoOf (context, canvas);
        const auto end = treeOf (context, canvas).clone();
        int undone = 0;
        while (undone < 8 && jsonOf (context, canvas) != startJson && undo.undo())
            ++undone;
        if (jsonOf (context, canvas) == startJson)
            replaceAll (context, canvas, end, label);
        else
            for (int i = 0; i < undone; ++i)
                undo.redo();
    }
    std::vector<std::string> ids;
    for (const auto& m : moves)
        ids.push_back (m.first);
    return ids;
}

Reply Controller::arrange (const yup::var& args, Context& context)
{
    const auto which = canvasNamed (argText (args, "which"));
    const auto scope = argText (args, "scope").empty() ? std::string ("all") : argText (args, "scope");
    if (! which)
        return Reply::failure (whichProblem);
    if (*which == EditCanvas::visuals && context.visualModel() == nullptr)
        return Reply::failure (noVisuals);
    if (scope != "all" && scope != "touched" && scope != "ids")
        return Reply::failure ("scope: \"all\", \"touched\" or \"ids\".");
    // A tidy is always its own undo step, so the human can take it back and keep the build
    if (batch.open)
        return Reply::failure ("Not inside a batch: end_batch first, then arrange (scope touched still means that batch's "
                               "blocks), so the tidy is its own undo step.");
    noticeHandEdits (context);
    const auto canvas = *which;
    auto* blocks = blocksOf (context, canvas);  // nullptr: the Rig
    const auto& words = wordsFor (canvas);
    const auto exists = [&] (const std::string& id)
    { return blocks != nullptr ? blocks->findBlock (yup::String (id)).isValid() : context.rig().findNode (yup::String (id)).isValid(); };

    std::set<std::string> only;
    if (scope == "touched")
    {
        for (const auto& id : lastTouched[canvas])
            if (exists (id))
                only.insert (id);
        if (only.empty())
            return Reply::failure (yup::String ("No ") + (blocks != nullptr ? words.kind : "Rig") + " blocks"
                                   + " touched by a batch yet: use scope \"all\", or \"ids\" with a list.");
    }
    else if (scope == "ids")
    {
        if (const auto* list = args.getProperty ("ids", var()).getArray())
            for (const auto& v : *list)
            {
                const auto id = v.toString().toStdString();
                if (! exists (id))
                    return blocks != nullptr ? Reply::failure (yup::String (std::string ("No ") + words.kind + " block \"" + id + "\" (" + words.get + " lists the ids)."))
                                             : noBlock (id);
                only.insert (id);
            }
        if (only.empty())
            return Reply::failure ("scope \"ids\": give ids, a list of block ids.");
    }

    const auto moved = blocks != nullptr ? layout::tidyBindings (*blocks, only, &context.rig()) : layout::tidyRig (context.rig(), only);
    auto r = object();
    set (r, "moved", static_cast<int> (moved.size()));
    if (moved.empty())
    {
        set (r, "note", "Already tidy: nothing moved.");
        return Reply::success (r);
    }
    EditReport report;
    report.blocks.insert (moved.begin(), moved.end());
    report.recompile = false;
    report.canvas = canvas;
    noteEdit (context, report);
    set (r, "note", yup::String ("One undo step (cmd+Z in the ") + (canvas == EditCanvas::visuals ? "Visuals" : blocks != nullptr ? "Bindings" : "Rig") + " editor).");
    return Reply::success (r);
}

//==============================================================================
namespace
{
std::string cordKey (const yup::DataTree& c)
{
    std::string k = str (c, ids::from) + ":" + str (c, ids::fromPort) + " -> " + str (c, ids::to) + ":" + str (c, ids::toPort);
    if (c.hasProperty (ids::compensate) && ! static_cast<bool> (c.getProperty (ids::compensate)))
        k += " (uncompensated)";
    return k;
}

std::string wireKey (const yup::DataTree& w)
{
    auto s = [&] (const yup::Identifier& p) { return w.getProperty (p).toString().toStdString(); };
    return s (bids::from) + ":" + s (bids::fromPort) + " -> " + s (bids::to) + ":" + s (bids::toPort);
}

std::map<std::string, yup::DataTree> childrenById (const yup::DataTree& tree, const yup::Identifier& kind, const yup::Identifier& idProp)
{
    std::map<std::string, yup::DataTree> m;
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == kind)
            m[c.getProperty (idProp).toString().toStdString()] = c;
    return m;
}

std::set<std::string> keysOf (const yup::DataTree& tree, const yup::Identifier& kind, std::string (*key) (const yup::DataTree&))
{
    std::set<std::string> s;
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == kind)
            s.insert (key (c));
    return s;
}

var listOf (const std::set<std::string>& a, const std::set<std::string>& minus)
{
    yup::Array<var> out;
    for (const auto& k : a)
        if (minus.count (k) == 0)
            out.add (yup::String (k));
    return out;
}

/** File slots: id -> path. */
std::map<std::string, std::string> filesOf (const yup::DataTree& node)
{
    std::map<std::string, std::string> m;
    for (int i = 0; i < node.getNumChildren(); ++i)
        if (const auto c = node.getChild (i); c.getType() == ids::File)
            m[str (c, ids::id)] = str (c, ids::path);
    return m;
}
} // namespace

var diffModels (const RigModel& fromRig, const BindingModel& fromBindings, const RigModel& toRig, const BindingModel& toBindings)
{
    auto r = object();
    int moved = 0;
    // Rig blocks
    {
        const auto a = childrenById (fromRig.getTree(), ids::Node, ids::id);
        const auto b = childrenById (toRig.getTree(), ids::Node, ids::id);
        yup::Array<var> added, removed, changed;
        for (const auto& [id, node] : b)
            if (a.count (id) == 0)
            {
                auto e = object();
                set (e, "id", yup::String (id));
                set (e, "type", yup::String (str (node, ids::type)));
                if (const auto v = str (node, ids::variant); ! v.empty())
                    set (e, "variant", yup::String (v));
                // Its params that aren't at their defaults
                if (findCatalogEntry (str (node, ids::type), str (node, ids::variant)) != nullptr)
                {
                    auto params = object();
                    for (const auto& spec : edits::paramsOf (node))
                        if (const float v = storedValue (toRig, id, spec); v != spec.def)
                            set (params, spec.id, paramValue (spec, v));
                    set (e, "params", params);
                }
                added.add (e);
            }
        for (const auto& [id, node] : a)
            if (b.count (id) == 0)
                removed.add (yup::String (id));
        for (const auto& [id, nb] : b)
        {
            const auto it = a.find (id);
            if (it == a.end())
                continue;
            const auto& na = it->second;
            if (str (na, ids::x) != str (nb, ids::x) || str (na, ids::y) != str (nb, ids::y))
                ++moved;
            auto e = object();
            bool any = false;
            const auto* ea = findCatalogEntry (str (na, ids::type), str (na, ids::variant));
            const auto* eb = findCatalogEntry (str (nb, ids::type), str (nb, ids::variant));
            if (ea != eb)
            {
                set (e, "variant", yup::String ((ea != nullptr ? ea->variant : std::string ("?")) + " -> " + (eb != nullptr ? eb->variant : std::string ("?"))));
                any = true;
            }
            if (eb != nullptr)
            {
                auto params = object();
                bool anyParam = false;
                const auto before = edits::paramsOf (na);
                for (const auto& spec : edits::paramsOf (nb))
                {
                    const float vb = storedValue (toRig, id, spec);
                    const ParamSpec* sa = nullptr;
                    if (ea != nullptr)
                        for (const auto& p : before)
                            if (std::string (p.id) == spec.id)
                                sa = &p;
                    const float va = sa != nullptr ? storedValue (fromRig, id, *sa) : spec.def;
                    if (va != vb)
                    {
                        auto pair = object();
                        set (pair, "from", paramValue (spec, va));
                        set (pair, "to", paramValue (spec, vb));
                        set (params, spec.id, pair);
                        anyParam = true;
                    }
                }
                if (anyParam)
                {
                    set (e, "params", params);
                    any = true;
                }
            }
            if (const auto from = str (na, ids::name), to = str (nb, ids::name); from != to)
            {
                auto pair = object();
                set (pair, "from", yup::String (from));
                set (pair, "to", yup::String (to));
                set (e, "name", pair);
                any = true;
            }
            if (filesOf (na) != filesOf (nb))
            {
                set (e, "files", "changed");
                any = true;
            }
            if (str (na, ids::plugin_controls) != str (nb, ids::plugin_controls))
            {
                set (e, "plugin_controls", "changed");
                any = true;
            }
            if (str (na, ids::script) != str (nb, ids::script))
            {
                set (e, "script", "changed (get_script shows it)");
                any = true;
            }
            if (na.getProperty (ids::plugin_state).toString() != nb.getProperty (ids::plugin_state).toString())
            {
                set (e, "plugin_settings", "changed");
                any = true;
            }
            if (any)
            {
                set (e, "id", yup::String (id));
                changed.add (e);
            }
        }
        auto rig = object();
        set (rig, "added", added);
        set (rig, "removed", removed);
        set (rig, "changed", changed);
        const auto ca = keysOf (fromRig.getTree(), ids::Cord, cordKey), cb = keysOf (toRig.getTree(), ids::Cord, cordKey);
        set (rig, "cords_added", listOf (cb, ca));
        set (rig, "cords_removed", listOf (ca, cb));
        set (r, "rig", rig);
    }
    // Binding blocks
    {
        const auto a = childrenById (fromBindings.getTree(), bids::Block, bids::id);
        const auto b = childrenById (toBindings.getTree(), bids::Block, bids::id);
        auto settingsOf = [] (const yup::DataTree& t)
        {
            std::map<std::string, std::string> m;
            for (int i = 0; i < t.getNumProperties(); ++i)
                if (const auto name = t.getPropertyName (i); name != bids::id && name != bids::x && name != bids::y && name != focuskeys::property)
                    m[name.toString().toStdString()] = t.getProperty (name).toString().toStdString();
            return m;
        };
        yup::Array<var> added, removed, changed;
        for (const auto& [id, block] : b)
        {
            const auto sb = settingsOf (block);
            const auto it = a.find (id);
            auto e = object();
            set (e, "id", yup::String (id));
            if (it == a.end())
            {
                for (const auto& [k, v] : sb)
                    set (e, k.c_str(), yup::String (v));
                added.add (e);
                continue;
            }
            if (bstr (it->second, bids::x) != bstr (block, bids::x) || bstr (it->second, bids::y) != bstr (block, bids::y))
                ++moved;
            const auto sa = settingsOf (it->second);
            if (sa == sb)
                continue;
            auto settings = object();
            std::set<std::string> keys;
            for (const auto& kv : sa)
                keys.insert (kv.first);
            for (const auto& kv : sb)
                keys.insert (kv.first);
            for (const auto& k : keys)
            {
                const auto x = sa.count (k) != 0 ? sa.at (k) : std::string ("(unset)");
                const auto y = sb.count (k) != 0 ? sb.at (k) : std::string ("(unset)");
                if (x != y)
                    set (settings, k.c_str(), yup::String (x + " -> " + y));
            }
            set (e, "settings", settings);
            changed.add (e);
        }
        for (const auto& [id, block] : a)
            if (b.count (id) == 0)
                removed.add (yup::String (id));
        auto bindings = object();
        set (bindings, "added", added);
        set (bindings, "removed", removed);
        set (bindings, "changed", changed);
        const auto wa = keysOf (fromBindings.getTree(), bids::Wire, wireKey), wb = keysOf (toBindings.getTree(), bids::Wire, wireKey);
        set (bindings, "wires_added", listOf (wb, wa));
        set (bindings, "wires_removed", listOf (wa, wb));
        set (r, "bindings", bindings);
    }
    set (r, "moved", moved);
    return r;
}

Reply handle (const yup::String& tool, const yup::var& args, Context& context)
{
    Controller c;
    return c.handle (tool, args, context);
}

} // namespace tubarig::control
