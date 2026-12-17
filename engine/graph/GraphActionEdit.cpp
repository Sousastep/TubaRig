// SPDX-License-Identifier: GPL-2.0-or-later
#include "GraphActionEdit.h"

#include "engine/graph/RigEdits.h"

#include <algorithm>

namespace tubarig
{

GraphActionEdit applyGraphAction (RigModel& model, const GraphAction& action)
{
    GraphActionEdit result;
    const std::string node (action.node.data()), arg (action.arg.data());
    switch (action.kind)
    {
        case GraphAction::Kind::bypass:
        {
            const auto n = model.findNode (yup::String (node));
            if (! n.isValid())
                return result;
            // A block without bypass (Metronome) switches its own toggle off instead
            const auto* entry = findCatalogEntry (n.getProperty (ids::type).toString().toStdString(),
                                                  n.getProperty (ids::variant).toString().toStdString());
            const bool inverted = entry != nullptr && ! entry->bypassParam.empty();
            const std::string pid = inverted ? entry->bypassParam : std::string ("bypass");
            double value = 0.0;
            if (entry != nullptr)
                for (const auto& spec : entry->params)
                    if (pid == spec.id)
                        value = static_cast<double> (spec.def);
            const auto p = n.findChild ([&pid] (const yup::DataTree& c) { return c.getProperty (ids::id).toString() == yup::String (pid); });
            if (p.isValid())
                value = static_cast<double> (p.getProperty (ids::value));
            const bool bypassed = inverted ? value < 0.5 : value > 0.5;
            const bool want = arg == "on" || (arg == "toggle" && ! bypassed);
            edits::setParam (model, node, pid, want != inverted ? 1.0f : 0.0f);
            result.commit = true;
            return result;
        }
        case GraphAction::Kind::variant:
        {
            const auto n = model.findNode (yup::String (node));
            if (! n.isValid())
                return result;
            const auto variants = variantsOf (n.getProperty (ids::type).toString().toStdString());
            if (variants.empty())
                return result;
            const auto current = std::find (variants.begin(), variants.end(), n.getProperty (ids::variant).toString().toStdString());
            const auto at = static_cast<int> (current == variants.end() ? 0 : current - variants.begin());
            const int count = static_cast<int> (variants.size());
            std::string chosen = arg;
            if (arg == "next" || arg == "prev")
                chosen = variants[static_cast<std::size_t> (((at + (arg == "next" ? 1 : -1)) % count + count) % count)];
            edits::setVariant (model, node, chosen);
            result.commit = true;
            return result;
        }
        case GraphAction::Kind::preset:
            result.presetName = arg;
            return result;
    }
    return result;
}

} // namespace tubarig
