// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingEdits.h"
#include "engine/graph/FocusKeys.h"
#include "engine/visuals/VisualBlocks.h"

#include "engine/graph/RigEdits.h"

#include <cstdio>

#include <algorithm>
#include <map>
#include <set>

namespace tubarig::bedits
{

namespace
{
std::string str (const yup::DataTree& t, const yup::Identifier& p) { return t.getProperty (p).toString().toStdString(); }
int num (const yup::DataTree& t, const yup::Identifier& p) { return static_cast<int> (t.getProperty (p)); }

bool reaches (const BindingModel& model, const std::string& from, const std::string& to)
{
    std::multimap<std::string, std::string> next;
    for (const auto& w : wires (model))
        next.emplace (str (w, bids::from), str (w, bids::to));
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

void addWire (BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    model.connect (yup::String (from), fromPort, yup::String (to), toPort);
}

void removeChild (BindingModel& model, const yup::DataTree& child)
{
    auto tree = model.getTree();
    auto tx = tree.beginTransaction (&model.getUndoManager());
    tx.removeChild (child);
}
} // namespace

std::vector<yup::DataTree> wires (const BindingModel& model)
{
    std::vector<yup::DataTree> result;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (tree.getChild (i).getType() == bids::Wire)
            result.push_back (tree.getChild (i));
    return result;
}

const BindingBlockInfo* infoForType (const std::string& type)
{
    // One probe instance per type, kept for the program's life (info() is static per type)
    static std::map<std::string, BindingBlockPtr> probes;
    auto& p = probes[type];
    if (p == nullptr)
        p = BindingRegistry::create (type);
    if (p == nullptr)
        p = VisualRegistry::create (type);  // the Visuals canvas's own
    return p != nullptr ? &p->info() : nullptr;
}

const BindingBlockInfo* infoFor (const BindingModel& model, const std::string& id)
{
    const auto b = model.findBlock (yup::String (id));
    return b.isValid() ? infoForType (str (b, bids::type)) : nullptr;
}

std::string uniqueId (const BindingModel& model, const std::string& type)
{
    std::string base;
    for (const char ch : type)
        base += static_cast<char> (std::tolower (static_cast<unsigned char> (ch)));
    if (! model.findBlock (yup::String (base)).isValid())
        return base;
    for (int i = 2;; ++i)
        if (const auto id = base + std::to_string (i); ! model.findBlock (yup::String (id)).isValid())
            return id;
}

std::string addBlock (BindingModel& model, const std::string& type, float x, float y)
{
    if (infoForType (type) == nullptr)
        return {};
    const auto id = uniqueId (model, type);
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Add block");
    model.addBlock (yup::String (id), yup::String (type), x, y);
    return id;
}

void deleteBlocks (BindingModel& model, const std::vector<std::string>& ids)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Delete");
    for (const auto& id : ids)
        model.removeBlock (yup::String (id));
}

namespace
{
/** Can a block of this kind sit in this wire (types at both ends)? */
bool fitsWire (const BindingModel& model, const BindingBlockInfo& info, int wireIndex)
{
    const auto all = wires (model);
    if (info.inputs.empty() || info.outputs.empty() || wireIndex < 0 || wireIndex >= static_cast<int> (all.size()))
        return false;
    const auto& w = all[static_cast<std::size_t> (wireIndex)];
    const auto* src = infoFor (model, str (w, bids::from));
    const auto* dst = infoFor (model, str (w, bids::to));
    const int fp = num (w, bids::fromPort), tp = num (w, bids::toPort);
    if (src == nullptr || dst == nullptr || fp < 0 || fp >= static_cast<int> (src->outputs.size()) || tp < 0
        || tp >= static_cast<int> (dst->inputs.size()))
        return false;
    return tubarig::canConnect (src->outputs[static_cast<std::size_t> (fp)].type, info.inputs[0].type)
        && tubarig::canConnect (info.outputs[0].type, dst->inputs[static_cast<std::size_t> (tp)].type);
}
} // namespace

bool canInsertTypeOnCord (const BindingModel& model, const std::string& type, int wireIndex)
{
    const auto* info = infoForType (type);
    return info != nullptr && fitsWire (model, *info, wireIndex);
}

bool canInsertOnCord (const BindingModel& model, const std::string& id, int wireIndex)
{
    const auto* info = infoFor (model, id);
    if (info == nullptr)
        return false;
    for (const auto& w : wires (model))
        if (str (w, bids::from) == id || str (w, bids::to) == id)
            return false;
    return fitsWire (model, *info, wireIndex);
}

namespace
{
/** The touched wires a block of this kind can go into together: each must fit, and all must
    come from the same outlet (an inlet takes one wire, so the block's inlet 0 has one source;
    its outlet 0 then feeds every target). Greedy, in the given order. */
std::vector<int> pickWires (const BindingModel& model, const BindingBlockInfo& info, const std::vector<int>& touched)
{
    const auto all = wires (model);
    std::vector<int> chosen;
    for (const int w : touched)
    {
        if (std::find (chosen.begin(), chosen.end(), w) != chosen.end() || ! fitsWire (model, info, w))
            continue;
        const auto& wire = all[static_cast<std::size_t> (w)];
        if (! chosen.empty())
        {
            const auto& first = all[static_cast<std::size_t> (chosen.front())];
            if (str (wire, bids::from) != str (first, bids::from) || num (wire, bids::fromPort) != num (first, bids::fromPort))
                continue;
        }
        chosen.push_back (w);
    }
    return chosen;
}
} // namespace

std::vector<int> insertableCords (const BindingModel& model, const std::string& id, const std::vector<int>& touched)
{
    const auto* info = infoFor (model, id);
    if (info == nullptr)
        return {};
    for (const auto& w : wires (model))
        if (str (w, bids::from) == id || str (w, bids::to) == id)
            return {};
    return pickWires (model, *info, touched);
}

std::vector<int> insertableCordsForType (const BindingModel& model, const std::string& type, const std::vector<int>& touched)
{
    const auto* info = infoForType (type);
    return info != nullptr ? pickWires (model, *info, touched) : std::vector<int> {};
}

bool insertOnCords (BindingModel& model, const std::string& id, const std::vector<int>& wireIndices)
{
    if (wireIndices.empty() || insertableCords (model, id, wireIndices).size() != wireIndices.size())
        return false;
    const auto all = wires (model);
    const auto from = str (all[static_cast<std::size_t> (wireIndices.front())], bids::from);
    const int fp = num (all[static_cast<std::size_t> (wireIndices.front())], bids::fromPort);
    std::vector<std::pair<std::string, int>> targets;
    for (const int w : wireIndices)
        targets.emplace_back (str (all[static_cast<std::size_t> (w)], bids::to), num (all[static_cast<std::size_t> (w)], bids::toPort));

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), wireIndices.size() > 1 ? "Insert on wires" : "Insert on wire");
    for (const int w : wireIndices)
        removeChild (model, all[static_cast<std::size_t> (w)]);
    addWire (model, from, fp, id, 0);
    for (const auto& [to, tp] : targets)
        addWire (model, id, 0, to, tp);
    return true;
}

bool insertOnCord (BindingModel& model, const std::string& id, int wireIndex)
{
    return canInsertOnCord (model, id, wireIndex) && insertOnCords (model, id, { wireIndex });
}

bool canExtract (const BindingModel& model, const std::string& id)
{
    bool any = false;
    for (const auto& w : wires (model))
    {
        if ((str (w, bids::from) == id && num (w, bids::fromPort) != 0) || (str (w, bids::to) == id && num (w, bids::toPort) != 0))
            return false;
        any = any || str (w, bids::from) == id || str (w, bids::to) == id;
    }
    return any;
}

bool extractBlock (BindingModel& model, const std::string& id)
{
    if (! canExtract (model, id))
        return false;
    struct End { std::string block; int port; };
    std::vector<End> ins, outs;
    std::vector<yup::DataTree> mine;
    for (const auto& w : wires (model))
    {
        if (str (w, bids::to) == id)
            ins.push_back ({ str (w, bids::from), num (w, bids::fromPort) });
        if (str (w, bids::from) == id)
            outs.push_back ({ str (w, bids::to), num (w, bids::toPort) });
        if (str (w, bids::to) == id || str (w, bids::from) == id)
            mine.push_back (w);
    }

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Extract from wire");
    for (const auto& w : mine)
        removeChild (model, w);
    for (const auto& in : ins)
        for (const auto& out : outs)
            if (canWire (model, in.block, in.port, out.block, out.port))
                addWire (model, in.block, in.port, out.block, out.port);
    return true;
}

bool canWire (const BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    const auto* a = infoFor (model, from);
    const auto* b = infoFor (model, to);
    if (a == nullptr || b == nullptr || from == to || fromPort < 0 || fromPort >= static_cast<int> (a->outputs.size())
        || toPort < 0 || toPort >= static_cast<int> (b->inputs.size()))
        return false;
    return tubarig::canConnect (a->outputs[static_cast<std::size_t> (fromPort)].type, b->inputs[static_cast<std::size_t> (toPort)].type)
        && ! reaches (model, to, from);
}

bool connect (BindingModel& model, const std::string& from, int fromPort, const std::string& to, int toPort)
{
    if (! canWire (model, from, fromPort, to, toPort))
        return false;

    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Connect");
    for (const auto& w : wires (model))
        if (str (w, bids::to) == to && num (w, bids::toPort) == toPort)
            removeChild (model, w);  // one wire per input: the new one replaces it
    addWire (model, from, fromPort, to, toPort);
    return true;
}

void disconnect (BindingModel& model, int wireIndex)
{
    const auto all = wires (model);
    if (wireIndex < 0 || wireIndex >= static_cast<int> (all.size()))
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Disconnect");
    removeChild (model, all[static_cast<std::size_t> (wireIndex)]);
}

void moveBlock (BindingModel& model, const std::string& id, float x, float y)
{
    auto b = model.findBlock (yup::String (id));
    if (! b.isValid())
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Move");
    auto tx = b.beginTransaction (&model.getUndoManager());
    tx.setProperty (bids::x, static_cast<double> (x));
    tx.setProperty (bids::y, static_cast<double> (y));
}

void moveBlocks (BindingModel& model, const std::vector<std::pair<std::string, std::pair<float, float>>>& moves)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Move");
    for (const auto& [id, pos] : moves)
    {
        auto b = model.findBlock (yup::String (id));
        if (! b.isValid())
            continue;
        auto tx = b.beginTransaction (&model.getUndoManager());
        tx.setProperty (bids::x, static_cast<double> (pos.first));
        tx.setProperty (bids::y, static_cast<double> (pos.second));
    }
}

void set (BindingModel& model, const std::string& id, const std::string& key, const yup::var& value)
{
    if (! model.findBlock (yup::String (id)).isValid())
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change setting");
    model.set (yup::String (id), yup::String (key), value);
}

void set (BindingModel& model, const std::string& id, const std::vector<std::pair<std::string, yup::var>>& settings)
{
    if (! model.findBlock (yup::String (id)).isValid())
        return;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Change setting");
    for (const auto& [key, value] : settings)
        model.set (yup::String (id), yup::String (key), value);
}

/** Whether a wire of the block's canvas goes into its inlet `port`. */
static bool isWired (const yup::DataTree& block, int port)
{
    const auto canvas = block.getParent();
    const auto id = str (block, bids::id);
    for (int i = 0; canvas.isValid() && i < canvas.getNumChildren(); ++i)
        if (const auto c = canvas.getChild (i); c.getType() == bids::Wire && str (c, bids::to) == id && num (c, bids::toPort) == port)
            return true;
    return false;
}

std::string summary (const yup::DataTree& block, const RigModel* rig)
{
    const auto* info = infoForType (str (block, bids::type));
    if (info == nullptr)
        return {};
    std::string s;
    for (const auto& spec : info->settings)
    {
        if (! spec.inLabel || (spec.unlessWired >= 0 && isWired (block, spec.unlessWired)))
            continue;
        auto v = str (block, yup::Identifier (spec.key));
        if (v.empty() && spec.kind == SettingSpec::Kind::choice)
            v = spec.defaultChoice();
        if (v.empty() && (spec.kind == SettingSpec::Kind::midiIn || spec.kind == SettingSpec::Kind::midiOut || spec.kind == SettingSpec::Kind::text))
            v = spec.defText;
        if (spec.kind == SettingSpec::Kind::number && (v.empty() || block.getProperty (yup::Identifier (spec.key)).isDouble()))
        {
            char text[32];
            std::snprintf (text, sizeof (text), "%g", v.empty() ? static_cast<double> (spec.def) : static_cast<double> (block.getProperty (yup::Identifier (spec.key))));
            v = text;
        }
        if (v.empty())
            continue;
        if (spec.kind == SettingSpec::Kind::node && rig != nullptr)
            v = edits::spokenName (*rig, v);
        if (spec.kind == SettingSpec::Kind::param && rig != nullptr)
            v = edits::spokenParam (*rig, str (block, "node"), v);
        s += (s.empty() || spec.kind == SettingSpec::Kind::param ? (s.empty() ? "" : ".") : " ") + v;
    }
    return s;
}

std::string rigBlockRead (const yup::DataTree& block, const RigModel& rig)
{
    const auto type = str (block, bids::type);
    const std::string wanted = type == "LooperState" ? "Looper" : type == "DelayState" ? "Delay" : "";
    if (wanted.empty())
        return {};
    const auto node = str (block, "node"), fallback = str (block, "node_type");
    if (node.empty() && fallback.empty())
        return {};
    if (const auto chosen = rig.findNode (yup::String (node)); chosen.isValid() && str (chosen, ids::type) == wanted)
        return node;
    if (fallback == wanted)
    {
        const auto& nodes = rig.getTree();
        for (int i = 0; i < nodes.getNumChildren(); ++i)
            if (const auto child = nodes.getChild (i); child.getType() == ids::Node && str (child, ids::type) == wanted)
                return str (child, ids::id);
    }
    return node;
}

PortType outputType (const BindingModel& model, const std::string& id, int port)
{
    const auto* info = infoFor (model, id);
    return info != nullptr && port >= 0 && port < static_cast<int> (info->outputs.size()) ? info->outputs[static_cast<std::size_t> (port)].type
                                                                                           : PortType::value;
}

Clip copyBlocks (const BindingModel& model, const std::vector<std::string>& ids)
{
    const std::set<std::string> chosen (ids.begin(), ids.end());
    Clip clip;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
        if (const auto c = tree.getChild (i); c.getType() == bids::Block && chosen.count (str (c, bids::id)) != 0)
            clip.blocks.push_back (c.clone());
    for (const auto& w : wires (model))
        if (chosen.count (str (w, bids::from)) != 0 && chosen.count (str (w, bids::to)) != 0)
            clip.wires.push_back (w.clone());
    return clip;
}

std::vector<std::string> pasteBlocks (BindingModel& model, const Clip& clip, float dx, float dy)
{
    std::vector<std::string> added;
    if (clip.empty())
        return added;
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), "Paste");
    std::map<std::string, std::string> renamed;
    for (const auto& b : clip.blocks)
    {
        const auto newId = uniqueId (model, str (b, bids::type));
        renamed[str (b, bids::id)] = newId;
        auto copy = b.clone();
        {
            auto tx = copy.beginTransaction();
            tx.setProperty (bids::id, yup::String (newId));
            tx.removeProperty (focuskeys::property);  // the original keeps it
            tx.setProperty (bids::x, static_cast<double> (copy.getProperty (bids::x)) + static_cast<double> (dx));
            tx.setProperty (bids::y, static_cast<double> (copy.getProperty (bids::y)) + static_cast<double> (dy));
        }
        auto tree = model.getTree();
        auto tx = tree.beginTransaction (&model.getUndoManager());
        tx.addChild (copy);
        added.push_back (newId);
    }
    for (const auto& w : clip.wires)
        addWire (model, renamed[str (w, bids::from)], num (w, bids::fromPort), renamed[str (w, bids::to)], num (w, bids::toPort));
    return added;
}

void replaceAll (BindingModel& model, const yup::DataTree& snapshot, const std::string& name)
{
    yup::UndoManager::ScopedTransaction t (model.getUndoManager(), yup::String (name));
    auto tree = model.getTree();
    auto tx = tree.beginTransaction (&model.getUndoManager());
    tx.removeAllChildren();
    for (int i = 0; i < snapshot.getNumChildren(); ++i)
        tx.addChild (snapshot.getChild (i).clone());
    if (snapshot.hasProperty (bids::name))
        tx.setProperty (bids::name, snapshot.getProperty (bids::name));
}

} // namespace tubarig::bedits
