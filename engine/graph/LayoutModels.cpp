// SPDX-License-Identifier: GPL-2.0-or-later
#include "LayoutModels.h"

#include "engine/bindings/BindingEdits.h"
#include "engine/graph/RigEdits.h"

#include <algorithm>
#include <cmath>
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

std::size_t labelChars (const std::string& label, const std::string& variant)
{
    return label.size() + (variant.empty() ? 0 : variant.size() + 1);
}
} // namespace

std::string rigLabel (const yup::DataTree& node)
{
    const auto type = text (node, ids::type);
    if (type == "Output")
    {
        int first = 0;
        for (int i = 0; i < node.getNumChildren(); ++i)
            if (const auto p = node.getChild (i); p.getType() == ids::Param && text (p, ids::id) == "first_channel")
                first = static_cast<int> (std::lround (static_cast<double> (p.getProperty (ids::value, 0.0))));
        return type + " " + std::to_string (first + 1) + "-" + std::to_string (first + 2);
    }
    const auto* entry = findCatalogEntry (type, text (node, ids::variant));
    const auto variant = entry != nullptr ? entry->variant : text (node, ids::variant);
    return variant.empty() ? type : type + " " + variant;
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
        n.w = boxWidth (rigLabel (c).size(), n.numInputs, n.numOutputs);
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

Graph bindingGraph (const BindingModel& model)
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
        }
        n.w = boxWidth (labelChars (type, bedits::summary (c)), n.numInputs, n.numOutputs);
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

} // namespace tubarig::layout
