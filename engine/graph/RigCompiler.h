// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/RenderPlan.h"
#include "engine/graph/RigDescription.h"

#include <map>
#include <memory>
#include <string>

namespace tubarig
{

/** Compiles a RigDescription into a RenderPlan (PLAN.md §1.4). Runs on the engine's
    worker thread (or the caller's thread in tools and tests), never the audio thread.

    Nodes whose id, type and variant are unchanged are reused from the cache, keeping
    their state (delay lines, filter memory); new nodes are created and prepared here.
    Parameter values from the description are written to every node; parameters the
    description doesn't mention go back to their defaults. */
class RigCompiler
{
public:
    struct Result
    {
        std::unique_ptr<RenderPlan> plan;
        std::string error;      // non-empty: compile failed, plan is null
        std::string warnings;   // e.g. unknown block types that were skipped
    };

    /** Live nodes by id, owned by the engine, reused across compiles. */
    using NodeCache = std::map<std::string, EffectNodePtr>;

    static Result compile (const RigDescription& rig, NodeCache& cache, double sampleRate, int maxBlock);
};

} // namespace tubarig
