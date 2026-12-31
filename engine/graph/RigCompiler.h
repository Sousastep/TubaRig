// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/RenderPlan.h"
#include "engine/graph/RigDescription.h"

#include <map>
#include <memory>
#include <set>
#include <string>

namespace tubarig
{

/** Compiles a RigDescription into a RenderPlan (PLAN.md §1.4). Runs on the engine's
    worker thread (or the caller's thread in tools and tests), never the audio thread.

    Nodes whose id, type and variant are unchanged are reused, keeping their state (delay
    lines, filter memory); new nodes are created and prepared here. Parameter values from
    the description are written to every node; a parameter the description doesn't mention
    takes its default, so a rig sounds the same however it was reached (a variant change
    writes the values it carries over into the rig: edits::setVariant).

    Swaps (PLAN.md §6, PLAN_APPENDIX §A2): compared with the previous compile, a node that
    went away or was replaced becomes a Ghost that keeps sounding under its tail policy, and
    new nodes and new or removed cords between kept nodes get fade envelopes. */
class RigCompiler
{
public:
    struct Result
    {
        std::unique_ptr<RenderPlan> plan;
        std::string error;      // non-empty: compile failed, plan is null
        std::string warnings;   // e.g. unknown block types that were skipped
    };

    /** What the next compile needs to know about the last one. Owned by the engine. */
    struct State
    {
        struct CompiledCord
        {
            RigDescription::Cord cord;
            int delay = 0;  // compensation delay in samples
        };

        std::map<std::string, EffectNodePtr> nodes;  // live nodes by id
        std::vector<CompiledCord> cords;
        std::map<std::string, std::shared_ptr<CompensationDelay>> delays;  // by cord key
        std::vector<GhostPtr> ghosts;  // still sounding
        /** The plugins of the nodes startFresh() dropped, by node id: the next compile's new nodes
            take them over instead of loading them again. */
        std::map<std::string, std::shared_ptr<PluginSlot>> plugins;
        bool hasPrevious = false;
        bool fades = true;  // false: every change swaps hard (swap-test reference)

        void clear()
        {
            nodes.clear();
            cords.clear();
            delays.clear();
            ghosts.clear();
            plugins.clear();
            hasPrevious = false;
        }

        /** Forgets every node, as clear(), but the plugins they ran. */
        void startFresh()
        {
            std::map<std::string, std::shared_ptr<PluginSlot>> running;
            for (const auto& [id, node] : nodes)
                if (auto plugin = node->getPlugin())
                    running[id] = std::move (plugin);
            clear();
            plugins = std::move (running);
        }
    };

    static Result compile (const RigDescription& rig, State& state, double sampleRate, int maxBlock);

private:
    static Result compileOnce (const RigDescription& rig, State& state, double sampleRate, int maxBlock,
                               const std::set<std::string>& rebuild, std::set<std::string>* rebuildNext);
};

} // namespace tubarig
