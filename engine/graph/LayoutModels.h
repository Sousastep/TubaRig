// SPDX-License-Identifier: GPL-2.0-or-later
// The tidy layout's adapters (PLAN_AI_CONTROL.md §6, 11e): a layout::Graph from the Rig or the
// Bindings model, and the moves that put a layout back. Main thread (or a test's thread).
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/graph/Layout.h"
#include "engine/graph/RigModel.h"

#include <string>
#include <utility>
#include <vector>

namespace tubarig::layout
{

/** The label a Rig box shows: its type, and its variant after a space (an Output shows its
    channel pair, "1-2"). The canvas draws the same text. */
std::string rigLabel (const yup::DataTree& node);

/** Every Rig block and cord. A block with no audio outlet and at least one modulation outlet
    (LFO, Env Follower, Env Window, Mod Crossfade, Pitch Tracker) is a side node. */
Graph rigGraph (const RigModel& model);

/** Every Bindings block and wire (no side nodes). */
Graph bindingGraph (const BindingModel& model);

/** The moves (id, new top-left) for the boxes a layout changed, for edits::moveBlocks /
    bedits::moveBlocks (one undo step). */
std::vector<std::pair<std::string, std::pair<float, float>>> movesFor (const Graph& graph, const std::vector<Point>& positions);

} // namespace tubarig::layout
