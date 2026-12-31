// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigEdits.h"
#include "engine/core/PluginHost.h"
#include "engine/core/ScriptHost.h"
#include "engine/graph/FocusKeys.h"
#include "engine/graph/descriptions/Descriptions.h"

#include "engine/graph/BlockRegistry.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <set>

namespace tubarig
{

const std::vector<CatalogEntry>& blockCatalog()
{
    static const std::vector<CatalogEntry> catalog = []
    {
        std::vector<CatalogEntry> c;
        for (const auto& e : BlockRegistry::getInstance().getEntries())
        {
            const auto node = e.create();
            node->initialise();  // builds the parameter table (BlockRegistry::create does this too)
            const auto info = node->info();
            CatalogEntry entry { e.type, e.variant, e.category, e.experimental, static_cast<int> (info.inputs.size()), static_cast<int> (info.outputs.size()), {}, {}, info.tailPolicy, node->getParamSpecs(), info.files };
            for (const auto& p : info.inputs)
            {
                entry.inputKinds.push_back (p.kind);
                entry.inputNames.push_back (p.name);
            }
            for (const auto& p : info.outputs)
            {
                entry.outputKinds.push_back (p.kind);
                entry.outputNames.push_back (p.name);
            }

            // In trim acts only on an audio port-0 input (EffectNode::processNode); generators,
            // modulators and analysers don't show it. The node keeps the param (saved rigs and
            // indices unchanged); the catalog, so the inspector and Target menus, leave it out.
            const bool modOut = ! info.outputs.empty() && info.outputs[0].kind == PortKind::mod;
            const bool audioIn = ! info.inputs.empty() && info.inputs[0].kind == PortKind::audio && ! modOut;
            if (! audioIn)
                entry.params.erase (std::remove_if (entry.params.begin(), entry.params.end(),
                                                    [] (const ParamSpec& p) { return std::strcmp (p.id, "trim_in") == 0; }),
                                    entry.params.end());

            // A pitch outlet ignores Out trim (it would transpose the note)
            if (modOut && info.outputs[0].pitch)
                entry.params.erase (std::remove_if (entry.params.begin(), entry.params.end(),
                                                    [] (const ParamSpec& p) { return std::strcmp (p.id, "trim_out") == 0; }),
                                    entry.params.end());

            // A Plugin's controls are there once picked (edits::paramsOf)
            entry.params.erase (std::remove_if (entry.params.begin(), entry.params.end(),
                                                [] (const ParamSpec& p) { return plugincontrols::slotOf (p.id) >= 0; }),
                                entry.params.end());

            // A block whose own toggle replaces bypass (Metronome's Active) doesn't show it
            if (! info.hasBypass)
            {
                entry.params.erase (std::remove_if (entry.params.begin(), entry.params.end(),
                                                    [] (const ParamSpec& p) { return std::strcmp (p.id, "bypass") == 0; }),
                                    entry.params.end());
                entry.bypassParam = info.bypassParam;
            }

            // Hover help: the block's own text, else engine/graph/descriptions/
            entry.description = *info.description != 0 ? info.description : descriptions::blockDescription (e.type, e.variant);
            entry.sources = *info.sources != 0 ? info.sources : descriptions::blockSources (e.type, e.variant);
            for (auto& p : entry.params)
                p.description = descriptions::paramText (e.type, e.variant, p.id, p.description);
            for (auto& f : entry.files)
                f.description = descriptions::paramText (e.type, e.variant, std::string ("file:") + f.id, f.description);
            for (std::size_t i = 0; i < info.inputs.size(); ++i)
                entry.inputHelp.push_back (descriptions::portText (e.type, e.variant, true, static_cast<int> (i), info.inputs[i].name,
                                                                   info.inputs[i].kind == PortKind::mod));
            for (std::size_t i = 0; i < info.outputs.size(); ++i)
                entry.outputHelp.push_back (descriptions::portText (e.type, e.variant, false, static_cast<int> (i), info.outputs[i].name,
                                                                    info.outputs[i].kind == PortKind::mod));
            entry.dryWet = info.dryWetOutputs && info.outputs.size() > 1;
            c.push_back (std::move (entry));
        }
        return c;
    }();
    return catalog;
}

const CatalogEntry* findCatalogEntry (const std::string& type, const std::string& variant)
{
    for (const auto& e : blockCatalog())
        if (e.type == type && (variant.empty() || e.variant == variant))
            return &e;
    return nullptr;
}

std::vector<std::string> variantsOf (const std::string& type)
{
    std::vector<std::string> v;
    for (const auto& e : blockCatalog())
        if (e.type == type && ! e.variant.empty())
            v.push_back (e.variant);
    return v;
}

namespace edits
{
namespace
{
std::string str (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }
int num (const yup::DataTree& t, const yup::Identifier& p) { return static_cast<int> (t.getProperty (p)); }

struct CordRef
{
    std::string from, to;
    int fromPort = 0, toPort = 0;
    bool faded = false;
};

CordRef cordOf (const yup::DataTree& c)
{
    return { str (c, ids::from), str (c, ids::to), num (c, ids::fromPort), num (c, ids::toPort), isFaded (c) };
}

bool hasCord (const RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    for (const auto& c : cords (model))
    {
        const auto r = cordOf (c);
        if (r.from == from && r.fromPort == fromPort && r.to == to && r.toPort == toPort)
            return true;
    }
    return false;
}

const CatalogEntry* entryFor (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? findCatalogEntry (str (node, ids::type), str (node, ids::variant)) : nullptr;
}

/** The kind of a block's output port; false if the block or port doesn't exist. */
bool outKind (const RigModel& model, const std::string& id, int port, PortKind& kind)
{
    const auto* e = entryFor (model, id);
    if (e == nullptr || port < 0 || port >= e->numOutputs)
        return false;
    kind = e->outputKinds[static_cast<std::size_t> (port)];
    return true;
}

bool sameKind (const RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    PortKind a {};
    const auto* e = entryFor (model, to);
    return outKind (model, from, fromPort, a) && e != nullptr && toPort >= 0 && toPort < e->numInputs
        && e->inputKinds[static_cast<std::size_t> (toPort)] == a;
}

/** A block entry can sit on a cord carrying `kind`: inlet 0 and outlet 0 of that kind. */
bool fitsCord (const CatalogEntry& e, PortKind kind)
{
    return e.numInputs > 0 && e.numOutputs > 0 && e.inputKinds[0] == kind && e.outputKinds[0] == kind;
}

/** Inside the caller's undo transaction. */
void writeFaded (RigModel& model, yup::DataTree cord, bool on)
{
    auto tx = cord.beginTransaction (&model.getUndoManager());
    if (on)
        tx.setProperty (ids::faded, true);
    else
        tx.removeProperty (ids::faded);
}

void addCord (RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort, bool faded = false)
{
    model.connect (yup::String (from), fromPort, yup::String (to), toPort);
    if (faded)
        writeFaded (model, cords (model).back(), true);
}

/** Inside the caller's undo transaction. */
void writeCompensation (RigModel& model, yup::DataTree cord, bool on)
{
    auto tx = cord.beginTransaction (&model.getUndoManager());
    if (on)
        tx.removeProperty (ids::compensate);
    else
        tx.setProperty (ids::compensate, false);
}
} // namespace

std::vector<yup::DataTree> cords (const RigModel& model)
{
    std::vector<yup::DataTree> result;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (tree.getChild (i).getType() == ids::Cord)
            result.push_back (tree.getChild (i));
    return result;
}

bool reaches (const RigModel& model, const std::string& from, const std::string& to)
{
    std::multimap<std::string, std::string> next;
    for (const auto& c : cords (model))
        next.emplace (str (c, ids::from), str (c, ids::to));

    std::set<std::string> seen;
    std::vector<std::string> stack { from };
    while (! stack.empty())
    {
        const auto n = stack.back();
        stack.pop_back();
        if (n == to)
            return true;
        if (! seen.insert (n).second)
            continue;
        const auto [b, e] = next.equal_range (n);
        for (auto it = b; it != e; ++it)
            stack.push_back (it->second);
    }
    return false;
}

std::string uniqueId (const RigModel& model, const std::string& type)
{
    std::string base;
    for (const char ch : type)
        base += static_cast<char> (std::tolower (static_cast<unsigned char> (ch)));
    if (! model.findNode (yup::String (base)).isValid())
        return base;
    for (int i = 2;; ++i)
        if (const auto id = base + std::to_string (i); ! model.findNode (yup::String (id)).isValid())
            return id;
}

std::string addBlock (RigModel& model, const std::string& type, const std::string& variant, float x, float y)
{
    const auto* entry = findCatalogEntry (type, variant);
    if (entry == nullptr)
        return {};
    const auto id = uniqueId (model, type);
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Add block");
    model.addNode (yup::String (id), yup::String (type), yup::String (entry->variant), x, y);
    return id;
}

void deleteBlocks (RigModel& model, const std::vector<std::string>& ids)
{
    const std::set<std::string> gone (ids.begin(), ids.end());
    const auto all = cords (model);

    // Gap closing: walk through chains of deleted blocks to the surviving ends
    std::vector<CordRef> bridges;
    for (const auto& start : all)
    {
        const auto in = cordOf (start);
        if (gone.count (in.from) != 0 || gone.count (in.to) == 0)
            continue;

        std::set<std::string> visited;
        std::vector<std::string> stack { in.to };
        while (! stack.empty())
        {
            const auto n = stack.back();
            stack.pop_back();
            if (! visited.insert (n).second)
                continue;
            for (const auto& c : all)
            {
                const auto out = cordOf (c);
                if (out.from != n)
                    continue;
                if (gone.count (out.to) != 0)
                    stack.push_back (out.to);
                else
                    bridges.push_back ({ in.from, out.to, in.fromPort, out.toPort, in.faded && out.faded });
            }
        }
    }

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Delete");
    for (const auto& id : ids)
        model.removeNode (yup::String (id));
    for (const auto& b : bridges)
        if (sameKind (model, b.from, b.fromPort, b.to, b.toPort) && ! hasCord (model, b.from, b.fromPort, b.to, b.toPort) && ! reaches (model, b.to, b.from))
            addCord (model, b.from, b.fromPort, b.to, b.toPort, b.faded);
}

bool canInsertTypeOnCord (const RigModel& model, const std::string& type, int cordIndex)
{
    const auto* entry = findCatalogEntry (type, {});
    const auto all = cords (model);
    if (entry == nullptr || cordIndex < 0 || cordIndex >= static_cast<int> (all.size()))
        return false;
    const auto cord = cordOf (all[static_cast<std::size_t> (cordIndex)]);
    PortKind kind {};
    return outKind (model, cord.from, cord.fromPort, kind) && fitsCord (*entry, kind);
}

bool canInsertOnCord (const RigModel& model, const std::string& id, int cordIndex)
{
    const auto all = cords (model);
    const auto* entry = entryFor (model, id);
    if (entry == nullptr || cordIndex < 0 || cordIndex >= static_cast<int> (all.size()))
        return false;
    for (const auto& c : all)
        if (str (c, ids::from) == id || str (c, ids::to) == id)
            return false;
    const auto cord = cordOf (all[static_cast<std::size_t> (cordIndex)]);
    PortKind kind {};
    return outKind (model, cord.from, cord.fromPort, kind) && fitsCord (*entry, kind);
}

bool canExtract (const RigModel& model, const std::string& id)
{
    // A dry/wet block may have its wet outlet (1) wired too: both close onto what they fed
    const auto* entry = entryFor (model, id);
    const int lastOut = entry != nullptr && entry->dryWet ? 1 : 0;
    bool any = false;
    for (const auto& c : cords (model))
    {
        const auto r = cordOf (c);
        if ((r.from == id && r.fromPort > lastOut) || (r.to == id && r.toPort != 0))
            return false;
        any = any || r.from == id || r.to == id;
    }
    return any;
}

bool extractBlock (RigModel& model, const std::string& id)
{
    if (! canExtract (model, id))
        return false;
    std::vector<CordRef> ins, outs;
    std::vector<yup::DataTree> mine;
    for (const auto& c : cords (model))
    {
        const auto r = cordOf (c);
        if (r.to == id)
            ins.push_back (r);
        if (r.from == id)
            outs.push_back (r);
        if (r.to == id || r.from == id)
            mine.push_back (c);
    }

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Extract from cord");
    {
        auto tree = model.getTree();
        auto tx = tree.beginTransaction (&model.getUndoManager());
        for (const auto& c : mine)
            tx.removeChild (c);
    }
    for (const auto& in : ins)
        for (const auto& out : outs)
            if (sameKind (model, in.from, in.fromPort, out.to, out.toPort) && ! hasCord (model, in.from, in.fromPort, out.to, out.toPort) && ! reaches (model, out.to, in.from))
                addCord (model, in.from, in.fromPort, out.to, out.toPort, in.faded && out.faded);
    return true;
}

namespace
{
/** The touched cords a block of this kind can go into together, greedily in the given order:
    each must match the block's inlet 0 / outlet 0 kind, and the result must not loop (one of
    the cords' targets reaching one of their sources once those cords are gone). */
std::vector<int> pickCords (const RigModel& model, const CatalogEntry& entry, const std::vector<int>& touched)
{
    const auto all = cords (model);
    std::vector<CordRef> refs;
    for (const auto& c : all)
        refs.push_back (cordOf (c));

    const auto loops = [&refs] (const std::vector<int>& chosen)
    {
        const std::set<int> gone (chosen.begin(), chosen.end());
        std::multimap<std::string, std::string> next;
        for (std::size_t i = 0; i < refs.size(); ++i)
            if (gone.count (static_cast<int> (i)) == 0)
                next.emplace (refs[i].from, refs[i].to);
        std::set<std::string> sources;
        for (const int c : chosen)
            sources.insert (refs[static_cast<std::size_t> (c)].from);
        for (const int c : chosen)
        {
            std::set<std::string> seen;
            std::vector<std::string> stack { refs[static_cast<std::size_t> (c)].to };
            while (! stack.empty())
            {
                const auto n = stack.back();
                stack.pop_back();
                if (sources.count (n) != 0)
                    return true;
                if (! seen.insert (n).second)
                    continue;
                const auto [b, e] = next.equal_range (n);
                for (auto it = b; it != e; ++it)
                    stack.push_back (it->second);
            }
        }
        return false;
    };

    std::vector<int> chosen;
    for (const int c : touched)
    {
        if (c < 0 || c >= static_cast<int> (refs.size()) || std::find (chosen.begin(), chosen.end(), c) != chosen.end())
            continue;
        const auto& cord = refs[static_cast<std::size_t> (c)];
        PortKind kind {};
        if (! outKind (model, cord.from, cord.fromPort, kind) || ! fitsCord (entry, kind))
            continue;
        chosen.push_back (c);
        if (loops (chosen))
            chosen.pop_back();
    }
    return chosen;
}
} // namespace

std::vector<int> insertableCords (const RigModel& model, const std::string& id, const std::vector<int>& touched)
{
    const auto* entry = entryFor (model, id);
    if (entry == nullptr)
        return {};
    for (const auto& c : cords (model))
        if (str (c, ids::from) == id || str (c, ids::to) == id)
            return {};
    return pickCords (model, *entry, touched);
}

std::vector<int> insertableCordsForType (const RigModel& model, const std::string& type, const std::vector<int>& touched)
{
    const auto* entry = findCatalogEntry (type, {});
    return entry != nullptr ? pickCords (model, *entry, touched) : std::vector<int> {};
}

bool insertOnCords (RigModel& model, const std::string& id, const std::vector<int>& cordIndices)
{
    if (cordIndices.empty() || insertableCords (model, id, cordIndices).size() != cordIndices.size())
        return false;
    const auto all = cords (model);
    std::vector<CordRef> refs;
    for (const int c : cordIndices)
        refs.push_back (cordOf (all[static_cast<std::size_t> (c)]));

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), cordIndices.size() > 1 ? "Insert on cords" : "Insert on cord");
    {
        auto tree = model.getTree();
        auto tx = tree.beginTransaction (&model.getUndoManager());
        for (const int c : cordIndices)
            tx.removeChild (all[static_cast<std::size_t> (c)]);
    }
    // Every source into inlet 0 (they mix), outlet 0 into every target
    const auto* entry = entryFor (model, id);
    // A half that stands for several cords is faded only if all of them were
    const auto allFaded = [&refs] (auto&& sameEnd) { return std::all_of (refs.begin(), refs.end(), [&] (const CordRef& r) { return r.faded || ! sameEnd (r); }); };
    for (const auto& cord : refs)
    {
        const bool inFaded = allFaded ([&] (const CordRef& r) { return r.from == cord.from && r.fromPort == cord.fromPort; });
        const bool outFaded = allFaded ([&] (const CordRef& r) { return r.to == cord.to && r.toPort == cord.toPort; });
        if (! hasCord (model, cord.from, cord.fromPort, id, 0))
            addCord (model, cord.from, cord.fromPort, id, 0, inFaded);
        if (! hasCord (model, id, 0, cord.to, cord.toPort))
            addCord (model, id, 0, cord.to, cord.toPort, outFaded);
        // A dry/wet block (Delay, Octaver, Stutter...) sends both its dry and its wet onward
        if (entry != nullptr && entry->dryWet && sameKind (model, id, 1, cord.to, cord.toPort) && ! hasCord (model, id, 1, cord.to, cord.toPort))
            addCord (model, id, 1, cord.to, cord.toPort, outFaded);
    }
    return true;
}

bool insertOnCord (RigModel& model, const std::string& id, int cordIndex)
{
    return canInsertOnCord (model, id, cordIndex) && insertOnCords (model, id, { cordIndex });
}

bool canWire (const RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    const auto* a = entryFor (model, from);
    const auto* b = entryFor (model, to);
    if (a == nullptr || b == nullptr || from == to || ! sameKind (model, from, fromPort, to, toPort))
        return false;
    return ! hasCord (model, from, fromPort, to, toPort) && ! reaches (model, to, from);
}

bool connect (RigModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    if (! canWire (model, from, fromPort, to, toPort))
        return false;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Connect");
    addCord (model, from, fromPort, to, toPort);
    return true;
}

void disconnect (RigModel& model, int cordIndex)
{
    const auto all = cords (model);
    if (cordIndex < 0 || cordIndex >= static_cast<int> (all.size()))
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Disconnect");
    auto tree = model.getTree();
    auto tx = tree.beginTransaction (&model.getUndoManager());
    tx.removeChild (all[static_cast<std::size_t> (cordIndex)]);
}

bool compensates (const yup::DataTree& cord)
{
    return static_cast<bool> (cord.getProperty (ids::compensate, true));
}

void setCompensation (RigModel& model, int cordIndex, bool on)
{
    const auto all = cords (model);
    if (cordIndex < 0 || cordIndex >= static_cast<int> (all.size()) || compensates (all[static_cast<std::size_t> (cordIndex)]) == on)
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), on ? "Latency compensation on" : "Latency compensation off");
    writeCompensation (model, all[static_cast<std::size_t> (cordIndex)], on);
}

bool isFaded (const yup::DataTree& cord)
{
    return static_cast<bool> (cord.getProperty (ids::faded, false));
}

void setFaded (RigModel& model, int cordIndex, bool on)
{
    const auto all = cords (model);
    if (cordIndex < 0 || cordIndex >= static_cast<int> (all.size()) || isFaded (all[static_cast<std::size_t> (cordIndex)]) == on)
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), on ? "Fade cable" : "Unfade cable");
    writeFaded (model, all[static_cast<std::size_t> (cordIndex)], on);
}

void setVariant (RigModel& model, const std::string& id, const std::string& variant)
{
    auto node = model.findNode (yup::String (id));
    const auto* next = node.isValid() ? findCatalogEntry (str (node, ids::type), variant) : nullptr;
    if (next == nullptr || str (node, ids::variant) == variant)
        return;
    const auto* previous = entryFor (model, id);
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change variant");

    // Cords into an inlet the new variant has elsewhere follow it by name; into one it doesn't
    // have (only some variants follow the pitch), they go: the rig wouldn't compile with them
    for (auto cord : cords (model))
    {
        const auto c = cordOf (cord);
        if (previous == nullptr || c.to != id || c.toPort < 0 || c.toPort >= previous->numInputs)
            continue;
        const auto& name = previous->inputNames[static_cast<std::size_t> (c.toPort)];
        const auto& names = next->inputNames;
        const auto at = std::find (names.begin(), names.end(), name);
        const bool same = c.toPort < next->numInputs && next->inputKinds[static_cast<std::size_t> (c.toPort)] == previous->inputKinds[static_cast<std::size_t> (c.toPort)];
        if (at != names.end())
        {
            if (const int port = static_cast<int> (at - names.begin()); port != c.toPort)
            {
                auto tx = cord.beginTransaction (&model.getUndoManager());
                tx.setProperty (ids::toPort, port);
            }
        }
        else if (! same || name == "pitch" || names[static_cast<std::size_t> (c.toPort)] == "pitch")
        {
            auto tree = model.getTree();
            auto tx = tree.beginTransaction (&model.getUndoManager());
            tx.removeChild (cord);
        }
    }

    // Values go across by role, written into the rig: left out, they'd be the new variant's own
    // defaults, and the block would jump to them at the next recompile
    const auto valueIn = [&node] (const char* id) -> std::optional<float>
    {
        const auto p = node.findChild ([id] (const yup::DataTree& c) { return c.getType() == ids::Param && c.getProperty (ids::id).toString() == yup::String (id); });
        return p.isValid() ? std::optional<float> (static_cast<float> (static_cast<double> (p.getProperty (ids::value)))) : std::nullopt;
    };
    std::vector<std::pair<const char*, float>> carried;
    if (previous != nullptr)
        for (const auto& spec : next->params)
        {
            if (spec.role[0] == '\0' || valueIn (spec.id).has_value())
                continue;
            const auto from = std::find_if (previous->params.begin(), previous->params.end(), [&spec] (const ParamSpec& p) { return std::strcmp (p.role, spec.role) == 0; });
            if (from == previous->params.end())
                continue;
            const float value = std::clamp (valueIn (from->id).value_or (from->def), spec.min, spec.max);
            if (value != spec.def)
                carried.emplace_back (spec.id, value);
        }

    {
        auto tx = node.beginTransaction (&model.getUndoManager());
        tx.setProperty (ids::variant, yup::String (variant));
    }
    for (const auto& [param, value] : carried)
        model.setParam (yup::String (id), yup::String (param), value);
}

bool setName (RigModel& model, const std::string& id, const std::string& name)
{
    auto node = model.findNode (yup::String (id));
    const auto clean = yup::String (name).replaceCharacters ("\r\n\t", "   ").trim().substring (0, maxNameLength).trimEnd();
    if (! node.isValid() || node.getProperty (ids::name, "").toString() == clean)
        return false;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Name block");
    auto tx = node.beginTransaction (&model.getUndoManager());
    if (clean.isEmpty())
        tx.removeProperty (ids::name);
    else
        tx.setProperty (ids::name, clean);
    return true;
}

std::string nameOf (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? node.getProperty (ids::name, "").toString().toStdString() : std::string();
}

bool nameSaysType (const std::string& name, const std::string& type)
{
    return yup::String (name).containsWholeWordIgnoreCase (yup::String (type));
}

std::string spokenName (const RigModel& model, const std::string& id)
{
    const auto name = nameOf (model, id);
    if (name.empty())
        return id;
    const auto type = str (model.findNode (yup::String (id)), ids::type);
    return nameSaysType (name, type) ? name : name + " " + type;
}

void moveBlock (RigModel& model, const std::string& id, float x, float y)
{
    auto node = model.findNode (yup::String (id));
    if (! node.isValid())
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Move");
    auto tx = node.beginTransaction (&model.getUndoManager());
    tx.setProperty (ids::x, static_cast<double> (x));
    tx.setProperty (ids::y, static_cast<double> (y));
}
void moveBlocks (RigModel& model, const std::vector<std::pair<std::string, std::pair<float, float>>>& moves)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Move");
    for (const auto& [id, pos] : moves)
    {
        auto node = model.findNode (yup::String (id));
        if (! node.isValid())
            continue;
        auto tx = node.beginTransaction (&model.getUndoManager());
        tx.setProperty (ids::x, static_cast<double> (pos.first));
        tx.setProperty (ids::y, static_cast<double> (pos.second));
    }
}

void setParam (RigModel& model, const std::string& id, const std::string& param, float value, bool newTransaction)
{
    if (! model.findNode (yup::String (id)).isValid())
        return;
    if (newTransaction)
    {
        yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change parameter");
        model.setParam (yup::String (id), yup::String (param), value);
    }
    else
    {
        model.setParam (yup::String (id), yup::String (param), value);
    }
}

void setParams (RigModel& model, const std::vector<ParamValue>& values, const std::vector<std::pair<int, bool>>& compensation)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change parameters");
    for (const auto& v : values)
        setParam (model, v.id, v.param, v.value, false);
    const auto all = cords (model);
    for (const auto& [index, on] : compensation)
        if (index >= 0 && index < static_cast<int> (all.size()) && compensates (all[static_cast<std::size_t> (index)]) != on)
            writeCompensation (model, all[static_cast<std::size_t> (index)], on);
}

namespace
{
yup::DataTree paramOf (const yup::DataTree& node, const char* param)
{
    return node.findChild ([param] (const yup::DataTree& c) { return c.getType() == ids::Param && c.getProperty (ids::id).toString() == yup::String (param); });
}

/** Takes out the saved values of controls the block no longer has. */
void dropUnusedControls (RigModel& model, yup::DataTree& node)
{
    const auto controls = plugincontrols::parse (str (node, ids::plugin_controls));
    for (int slot = 0; slot < plugincontrols::count; ++slot)
        if (std::none_of (controls.begin(), controls.end(), [slot] (const auto& c) { return c.slot == slot; }))
            if (const auto saved = paramOf (node, plugincontrols::paramId (slot)); saved.isValid())
            {
                auto change = node.beginTransaction (&model.getUndoManager());
                change.removeChild (saved);
            }
}

} // namespace

std::vector<PluginControl> pluginControls (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? plugincontrols::parse (str (node, ids::plugin_controls)) : std::vector<PluginControl>();
}

bool addPluginControl (RigModel& model, const std::string& id, const PluginControl& control, float value)
{
    auto node = model.findNode (yup::String (id));
    auto controls = pluginControls (model, id);
    if (! node.isValid() || control.slot < 0 || control.slot >= plugincontrols::count || control.id.empty()
        || std::any_of (controls.begin(), controls.end(), [&] (const auto& c) { return c.slot == control.slot || c.id == control.id; }))
        return false;
    controls.push_back (control);
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Add plugin control");
    {
        auto change = node.beginTransaction (&model.getUndoManager());
        change.setProperty (ids::plugin_controls, yup::String::fromUTF8 (plugincontrols::toString (controls).c_str()));
    }
    model.setParam (yup::String (id), plugincontrols::paramId (control.slot), std::clamp (value, 0.0f, 1.0f) * 100.0f);
    return true;
}

bool removePluginControl (RigModel& model, const std::string& id, int slot)
{
    auto node = model.findNode (yup::String (id));
    auto controls = pluginControls (model, id);
    if (std::erase_if (controls, [slot] (const auto& c) { return c.slot == slot; }) == 0)
        return false;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Remove plugin control");
    {
        auto change = node.beginTransaction (&model.getUndoManager());
        change.setProperty (ids::plugin_controls, yup::String::fromUTF8 (plugincontrols::toString (controls).c_str()));
    }
    dropUnusedControls (model, node);
    return true;
}

bool followPluginControl (RigModel& model, const std::string& id, int slot, float value)
{
    const auto node = model.findNode (yup::String (id));
    auto saved = node.isValid() ? paramOf (node, plugincontrols::paramId (slot)) : yup::DataTree();
    if (! saved.isValid())
        return false;
    auto change = saved.beginTransaction();  // not an undo step
    change.setProperty (ids::value, static_cast<double> (std::clamp (value, 0.0f, 1.0f) * 100.0f));
    return true;
}

std::string script (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? str (node, ids::script) : std::string();
}

bool setScript (RigModel& model, const std::string& id, const std::string& source)
{
    auto node = model.findNode (yup::String (id));
    if (! node.isValid() || str (node, ids::type) != "Script" || script (model, id) == source)
        return false;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change script");
    {
        auto change = node.beginTransaction (&model.getUndoManager());
        change.setProperty (ids::script, yup::String::fromUTF8 (source.c_str()));
    }
    // Where scripts don't run nobody knows its params: keep them all
    const auto* host = ScriptHost::current();
    if (host == nullptr)
        return true;
    const auto params = paramsOf (node);
    std::vector<yup::DataTree> gone;
    for (int i = 0; i < node.getNumChildren(); ++i)
        if (const auto p = node.getChild (i); p.getType() == ids::Param)
            if (std::none_of (params.begin(), params.end(), [name = str (p, ids::id)] (const ParamSpec& s) { return name == s.id; }))
                gone.push_back (p);
    for (const auto& p : gone)
    {
        auto change = node.beginTransaction (&model.getUndoManager());
        change.removeChild (p);
    }
    return true;
}

std::vector<ParamSpec> paramsOf (const yup::DataTree& node)
{
    const auto* entry = node.isValid() ? findCatalogEntry (str (node, ids::type), str (node, ids::variant)) : nullptr;
    if (entry == nullptr)
        return {};
    std::vector<ParamSpec> params;
    if (const auto controls = plugincontrols::parse (str (node, ids::plugin_controls)); ! controls.empty() && entry->type == "Plugin")
    {
        static const auto all = BlockRegistry::getInstance().create ("Plugin", "")->getParamSpecs();
        for (const auto& c : controls)
        {
            auto spec = all[static_cast<std::size_t> (c.slot)];
            if (! c.name.empty())
                spec.name = scripts::kept (c.name);
            spec.def = c.def * 100.0f;
            params.push_back (spec);
        }
    }
    if (entry->type == "Script")
        if (const auto source = str (node, ids::script); ! source.empty())
            if (auto* host = ScriptHost::current())
                if (const auto info = host->describe (source); info->ok)
                    params = info->params;
    params.insert (params.end(), entry->params.begin(), entry->params.end());
    return params;
}

std::vector<ParamSpec> paramsOf (const RigModel& model, const std::string& id) { return paramsOf (model.findNode (yup::String (id))); }

std::string spokenParam (const RigModel& model, const std::string& id, const std::string& param)
{
    if (const int slot = plugincontrols::slotOf (param); slot >= 0)
        for (const auto& c : pluginControls (model, id))
            if (c.slot == slot && ! c.name.empty())
                return c.name;
    return param;
}

void setFile (RigModel& model, const std::string& id, const std::string& slot, const std::string& path)
{
    auto node = model.findNode (yup::String (id));
    if (! node.isValid())
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), PluginRef::isPlugin (path) ? "Change plugin" : "Change sample");
    if (filePath (model, id, slot) != path)  // another plugin's settings and controls mean nothing to this one
    {
        for (const auto& property : { ids::plugin_state, ids::plugin_controls })
            if (node.getProperty (property).toString().isNotEmpty())
            {
                auto change = node.beginTransaction (&model.getUndoManager());
                change.setProperty (property, yup::String());
            }
        dropUnusedControls (model, node);
    }
    model.setFile (yup::String (id), yup::String (slot), yup::String (path));
}

std::string pluginState (const RigModel& model, const std::string& id)
{
    const auto node = model.findNode (yup::String (id));
    return node.isValid() ? node.getProperty (ids::plugin_state).toString().toStdString() : std::string();
}

bool setPluginState (RigModel& model, const std::string& id, const std::string& state)
{
    auto node = model.findNode (yup::String (id));
    if (! node.isValid() || pluginState (model, id) == state)
        return false;
    auto change = node.beginTransaction();  // not an undo step
    change.setProperty (ids::plugin_state, yup::String (state));
    return true;
}

std::string filePath (const RigModel& model, const std::string& id, const std::string& slot)
{
    const auto node = model.findNode (yup::String (id));
    if (! node.isValid())
        return {};
    const auto file = node.findChild ([&] (const yup::DataTree& c)
    {
        return c.getType() == ids::File && c.getProperty (ids::id).toString() == yup::String (slot);
    });
    if (file.isValid())
        return file.getProperty (ids::path).toString().toStdString();
    if (const auto* entry = findCatalogEntry (node.getProperty (ids::type).toString().toStdString(),
                                              node.getProperty (ids::variant).toString().toStdString()))
        for (const auto& f : entry->files)
            if (slot == f.id)
                return f.def;
    return {};
}

Clip copyBlocks (const RigModel& model, const std::vector<std::string>& blockIds)
{
    const std::set<std::string> chosen (blockIds.begin(), blockIds.end());
    Clip clip;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == ids::Node && chosen.count (str (c, ids::id)) != 0)
            clip.nodes.push_back (c.clone());
    for (const auto& c : cords (model))
        if (chosen.count (str (c, ids::from)) != 0 && chosen.count (str (c, ids::to)) != 0)
            clip.cords.push_back (c.clone());
    return clip;
}

std::vector<std::string> pasteBlocks (RigModel& model, const Clip& clip, float dx, float dy)
{
    std::vector<std::string> added;
    if (clip.empty())
        return added;

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Paste");
    std::map<std::string, std::string> renamed;
    for (const auto& n : clip.nodes)
    {
        const auto newId = uniqueId (model, str (n, ids::type));
        renamed[str (n, ids::id)] = newId;
        auto copy = n.clone();
        {
            auto tx = copy.beginTransaction();
            tx.setProperty (ids::id, yup::String (newId));
            tx.removeProperty (focuskeys::property);  // the original keeps it
            tx.setProperty (ids::x, static_cast<double> (copy.getProperty (ids::x)) + static_cast<double> (dx));
            tx.setProperty (ids::y, static_cast<double> (copy.getProperty (ids::y)) + static_cast<double> (dy));
        }
        auto tree = model.getTree();
        auto tx = tree.beginTransaction (&model.getUndoManager());
        tx.addChild (copy);
        added.push_back (newId);
    }
    for (const auto& c : clip.cords)
    {
        const auto r = cordOf (c);
        addCord (model, renamed[r.from], r.fromPort, renamed[r.to], r.toPort, r.faded);
        if (! compensates (c))
            writeCompensation (model, cords (model).back(), false);
    }
    return added;
}
void replaceAll (RigModel& model, const yup::DataTree& snapshot, const std::string& name)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), yup::String (name));
    auto tree = model.getTree();
    auto tx = tree.beginTransaction (&model.getUndoManager());
    tx.removeAllChildren();
    for (int i = 0; i < snapshot.getNumChildren(); ++i)
        tx.addChild (snapshot.getChild (i).clone());
    if (snapshot.hasProperty (ids::name))
        tx.setProperty (ids::name, snapshot.getProperty (ids::name));
}
} // namespace edits

} // namespace tubarig
