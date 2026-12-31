// SPDX-License-Identifier: GPL-2.0-or-later
#include "LayoutModels.h"

#include "engine/bindings/BindingEdits.h"
#include "engine/core/ScriptHost.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace tubarig::layout
{

namespace
{
std::string text (const yup::DataTree& t, const yup::Identifier& key) { return t.getProperty (key).toString().toStdString(); }

float number (const yup::DataTree& t, const yup::Identifier& key)
{
    return static_cast<float> (static_cast<double> (t.getProperty (key, 0.0)));
}

int integer (const yup::DataTree& t, const yup::Identifier& key) { return static_cast<int> (t.getProperty (key, 0)); }

/** The live values the Bindings canvas draws right of a box (BindingEditor::paintValues): one
    cell per outlet (per inlet when it has none), 14 units square for an on/off, else text 6 units
    a character + 8, 3 apart, starting 5 from the box. Room for typical text: an index of 2
    characters, a value of 5 ("-0.50"), an x/y pair of 11. */
float readoutWidth (const BindingBlockInfo& info)
{
    const auto& ports = info.outputs.empty() ? info.inputs : info.outputs;
    if (ports.empty())
        return 0.0f;
    float w = 5.0f;
    for (const auto& p : ports)
    {
        if (p.type == PortType::look)
            continue;
        const int chars = p.type == PortType::index ? 2 : (p.type == PortType::vec2 ? 11 : 5);
        w += (p.type == PortType::gate || p.type == PortType::trigger ? 14.0f : static_cast<float> (chars) * 6.0f + 8.0f) + 3.0f;
    }
    return w;
}

/** Characters, not UTF-8 bytes (a block's name may hold any letters). */
std::size_t chars (const std::string& s) { return static_cast<std::size_t> (yup::String (s).length()); }

std::size_t labelChars (const std::string& label, const std::string& variant)
{
    return chars (label) + (variant.empty() ? 0 : chars (variant) + 1);
}
} // namespace

std::string rigLabel (const yup::DataTree& node)
{
    const auto type = text (node, ids::type);
    const auto name = text (node, ids::name);
    const auto label = name.empty() ? type : (edits::nameSaysType (name, type) ? name : name + " " + type);
    if (type == "Output")
    {
        int first = 0;
        for (int i = 0; i < node.getNumChildren(); ++i)
            if (const auto p = node.getChild (i); p.getType() == ids::Param && text (p, ids::id) == "first_channel")
                first = static_cast<int> (std::lround (static_cast<double> (p.getProperty (ids::value, 0.0))));
        return label + " " + std::to_string (first + 1) + "-" + std::to_string (first + 2);
    }
    if (type == "Script")
        if (const auto script = scripts::declared (text (node, ids::script), "name"); ! script.empty())
            return label + " " + script;
    const auto* entry = findCatalogEntry (type, text (node, ids::variant));
    const auto variant = entry != nullptr ? entry->variant : text (node, ids::variant);
    return variant.empty() ? label : label + " " + variant;
}

Graph rigGraph (const RigModel& model)
{
    Graph g;
    std::map<std::string, int> index;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() != ids::Node)
            continue;
        Node n;
        n.id = text (c, ids::id);
        n.x = number (c, ids::x);
        n.y = number (c, ids::y);
        const auto* entry = findCatalogEntry (text (c, ids::type), text (c, ids::variant));
        n.numInputs = entry != nullptr ? entry->numInputs : 1;
        n.numOutputs = entry != nullptr ? entry->numOutputs : 1;
        if (entry != nullptr && ! entry->outputKinds.empty())
            n.side = std::none_of (entry->outputKinds.begin(), entry->outputKinds.end(), [] (PortKind k) { return k == PortKind::audio; });
        n.w = boxWidth (chars (rigLabel (c)), n.numInputs, n.numOutputs);
        index[n.id] = static_cast<int> (g.nodes.size());
        g.nodes.push_back (std::move (n));
    }
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() != ids::Cord)
            continue;
        const auto from = index.find (text (c, ids::from)), to = index.find (text (c, ids::to));
        if (from != index.end() && to != index.end())
            g.edges.push_back ({ from->second, integer (c, ids::fromPort), to->second, integer (c, ids::toPort) });
    }
    return g;
}

Graph bindingGraph (const BindingModel& model, const RigModel* rig)
{
    Graph g;
    std::map<std::string, int> index;
    const auto& tree = model.getTree();
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() != bids::Block)
            continue;
        Node n;
        n.id = text (c, bids::id);
        n.x = number (c, bids::x);
        n.y = number (c, bids::y);
        const auto type = text (c, bids::type);
        if (const auto* info = bedits::infoForType (type))
        {
            n.numInputs = static_cast<int> (info->inputs.size());
            n.numOutputs = static_cast<int> (info->outputs.size());
            n.readout = readoutWidth (*info);
        }
        n.w = boxWidth (labelChars (type, bedits::summary (c, rig)), n.numInputs, n.numOutputs);
        index[n.id] = static_cast<int> (g.nodes.size());
        g.nodes.push_back (std::move (n));
    }
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (c.getType() != bids::Wire)
            continue;
        const auto from = index.find (text (c, bids::from)), to = index.find (text (c, bids::to));
        if (from != index.end() && to != index.end())
            g.edges.push_back ({ from->second, integer (c, bids::fromPort), to->second, integer (c, bids::toPort) });
    }
    return g;
}

std::vector<std::pair<std::string, std::pair<float, float>>> movesFor (const Graph& graph, const std::vector<Point>& positions)
{
    std::vector<std::pair<std::string, std::pair<float, float>>> moves;
    for (std::size_t i = 0; i < graph.nodes.size() && i < positions.size(); ++i)
        if (positions[i].x != graph.nodes[i].x || positions[i].y != graph.nodes[i].y)
            moves.push_back ({ graph.nodes[i].id, { positions[i].x, positions[i].y } });
    return moves;
}

namespace
{
std::vector<std::string> apply (Graph g, const std::set<std::string>& only,
                                const std::function<void (const std::vector<std::pair<std::string, std::pair<float, float>>>&)>& move)
{
    if (! only.empty())
    {
        const bool every = std::all_of (g.nodes.begin(), g.nodes.end(), [&only] (const Node& n) { return only.count (n.id) > 0; });
        if (! every)
            for (auto& n : g.nodes)
                n.fixed = only.count (n.id) == 0;
    }
    const auto moves = movesFor (g, tidy (g));
    if (! moves.empty())
        move (moves);
    std::vector<std::string> ids;
    for (const auto& m : moves)
        ids.push_back (m.first);
    return ids;
}
} // namespace

std::vector<std::string> tidyRig (RigModel& model, const std::set<std::string>& only)
{
    return apply (rigGraph (model), only, [&model] (const auto& moves) { edits::moveBlocks (model, moves); });
}

std::vector<std::string> tidyBindings (BindingModel& model, const std::set<std::string>& only, const RigModel* rig)
{
    return apply (bindingGraph (model, rig), only, [&model] (const auto& moves) { bedits::moveBlocks (model, moves); });
}

} // namespace tubarig::layout
