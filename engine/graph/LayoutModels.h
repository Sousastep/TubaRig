// SPDX-License-Identifier: GPL-2.0-or-later
// The tidy layout's adapters (PLAN_AI_CONTROL.md §6, 11e): a layout::Graph from the Rig or the
// Bindings model, and the moves that put a layout back. Main thread (or a test's thread).
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/graph/Layout.h"
#include "engine/graph/RigModel.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace tubarig::layout
{

/** The label a Rig box shows: its name if it has one, its type (unless the name says it), and its variant after a space (an Output shows its
    channel pair, "1-2"). The canvas draws the same text. */
std::string rigLabel (const yup::DataTree& node);

/** Every Rig block and cord. A block with no audio outlet and at least one modulation outlet
    (LFO, Env Follower, Env Window, Mod Crossfade, Pitch Tracker) is a side node. */
Graph rigGraph (const RigModel& model);

/** Every Bindings block and wire (no side nodes). `rig`: its blocks' names show on the Targets
    (bedits::summary), so they set the boxes' widths. */
Graph bindingGraph (const BindingModel& model, const RigModel* rig = nullptr);

/** The moves (id, new top-left) for the boxes a layout changed, for edits::moveBlocks /
    bedits::moveBlocks (one undo step). */
std::vector<std::pair<std::string, std::pair<float, float>>> movesFor (const Graph& graph, const std::vector<Point>& positions);

/** Tidies the Rig in one undo step: every block, or only those in `only` (the rest stay put;
    if `only` names every block, all of them). Returns the ids it moved (none: no undo step). */
std::vector<std::string> tidyRig (RigModel& model, const std::set<std::string>& only = {});

/** The same for the Bindings. */
std::vector<std::string> tidyBindings (BindingModel& model, const std::set<std::string>& only = {}, const RigModel* rig = nullptr);

} // namespace tubarig::layout
