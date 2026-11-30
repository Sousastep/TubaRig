// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigCompiler.h"

#include "engine/graph/BlockRegistry.h"

#include <algorithm>
#include <queue>

namespace tubarig
{

RigCompiler::Result RigCompiler::compile (const RigDescription& rig, NodeCache& cache, double sampleRate, int maxBlock)
{
    Result result;
    const auto fail = [&result] (std::string message)
    {
        Result failed;
        failed.error = std::move (message);
        failed.warnings = result.warnings;
        return failed;
    };

    // 1. Nodes: reuse or create + prepare, then apply parameters
    std::vector<EffectNodePtr> nodes;
    std::vector<std::string> nodeIds;
    NodeCache newCache;

    for (const auto& desc : rig.nodes)
    {
        if (newCache.count (desc.id) > 0)
            return fail ("duplicate node id '" + desc.id + "'");

        EffectNodePtr node;
        if (auto it = cache.find (desc.id); it != cache.end())
        {
            const auto& info = it->second->getInfo();
            if (desc.type == info.type && (desc.variant.empty() || desc.variant == info.variant))
                node = it->second;
        }

        const bool isNew = node == nullptr;
        if (isNew)
        {
            node = BlockRegistry::getInstance().create (desc.type, desc.variant);
            if (node == nullptr)
            {
                result.warnings += "unknown block type '" + desc.type + "' (" + desc.id + ") skipped\n";
                continue;
            }
        }

        const auto& specs = node->getParamSpecs();
        for (int p = 0; p < node->getNumParams(); ++p)
        {
            float value = specs[static_cast<std::size_t> (p)].def;
            for (const auto& [paramId, v] : desc.params)
                if (paramId == specs[static_cast<std::size_t> (p)].id)
                    value = v;
            node->setParam (p, value);
        }

        if (isNew)
            node->prepareNode (sampleRate, maxBlock);  // after params, so smoothers start at their values

        newCache[desc.id] = node;
        nodes.push_back (node);
        nodeIds.push_back (desc.id);
    }

    const int numNodes = static_cast<int> (nodes.size());
    const auto indexOf = [&nodeIds] (const std::string& id)
    {
        const auto it = std::find (nodeIds.begin(), nodeIds.end(), id);
        return it == nodeIds.end() ? -1 : static_cast<int> (it - nodeIds.begin());
    };

    // 2. Cords
    struct Edge { int from, fromPort, to, toPort; };
    std::vector<Edge> edges;
    for (const auto& c : rig.cords)
    {
        const int from = indexOf (c.from), to = indexOf (c.to);
        if (from < 0 || to < 0)
        {
            result.warnings += "cord " + c.from + " -> " + c.to + " skipped (missing node)\n";
            continue;
        }
        const auto& fromInfo = nodes[static_cast<std::size_t> (from)]->getInfo();
        const auto& toInfo = nodes[static_cast<std::size_t> (to)]->getInfo();
        if (c.fromPort < 0 || c.fromPort >= static_cast<int> (fromInfo.outputs.size())
            || c.toPort < 0 || c.toPort >= static_cast<int> (toInfo.inputs.size()))
            return fail ("cord " + c.from + " -> " + c.to + " uses a port that doesn't exist");
        edges.push_back ({ from, c.fromPort, to, c.toPort });
    }

    // 3. Topological order (Kahn); a cycle is an error
    std::vector<int> inDegree (static_cast<std::size_t> (numNodes), 0);
    for (const auto& e : edges)
        ++inDegree[static_cast<std::size_t> (e.to)];

    std::vector<int> order;
    std::queue<int> ready;
    for (int i = 0; i < numNodes; ++i)
        if (inDegree[static_cast<std::size_t> (i)] == 0)
            ready.push (i);
    while (! ready.empty())
    {
        const int n = ready.front();
        ready.pop();
        order.push_back (n);
        for (const auto& e : edges)
            if (e.from == n && --inDegree[static_cast<std::size_t> (e.to)] == 0)
                ready.push (e.to);
    }
    if (static_cast<int> (order.size()) != numNodes)
        return fail ("the rig has a feedback loop (cords form a cycle)");

    // 4. Channels and latency, in topological order
    std::vector<std::vector<int>> outChannels (static_cast<std::size_t> (numNodes));
    std::vector<std::vector<int>> inChannels (static_cast<std::size_t> (numNodes));
    std::vector<int> arrival (static_cast<std::size_t> (numNodes), 0), outLatency (static_cast<std::size_t> (numNodes), 0);

    for (const int n : order)
    {
        const auto& info = nodes[static_cast<std::size_t> (n)]->getInfo();
        auto& ins = inChannels[static_cast<std::size_t> (n)];
        ins.assign (info.inputs.size(), 1);

        int maxArrival = 0;
        for (std::size_t p = 0; p < info.inputs.size(); ++p)
        {
            int widest = 1;
            for (const auto& e : edges)
            {
                if (e.to != n || e.toPort != static_cast<int> (p))
                    continue;
                widest = std::max (widest, outChannels[static_cast<std::size_t> (e.from)][static_cast<std::size_t> (e.fromPort)]);
                maxArrival = std::max (maxArrival, outLatency[static_cast<std::size_t> (e.from)]);
            }
            ins[p] = info.inputs[p].channels == PortSpec::autoChannels ? widest : info.inputs[p].channels;
        }

        auto& outs = outChannels[static_cast<std::size_t> (n)];
        for (const auto& port : info.outputs)
            outs.push_back (port.channels != PortSpec::autoChannels ? port.channels : (ins.empty() ? 1 : ins[0]));

        arrival[static_cast<std::size_t> (n)] = maxArrival;
        outLatency[static_cast<std::size_t> (n)] = maxArrival + nodes[static_cast<std::size_t> (n)]->latencySamples();
    }

    // 5. Build the plan
    auto plan = std::make_unique<RenderPlan>();
    plan->maxBlock = maxBlock;
    plan->sampleRate = sampleRate;

    std::vector<int> firstOutputOf (static_cast<std::size_t> (numNodes), 0);
    for (const int n : order)
    {
        firstOutputOf[static_cast<std::size_t> (n)] = static_cast<int> (plan->outputBuffers.size());
        for (const int ch : outChannels[static_cast<std::size_t> (n)])
        {
            plan->outputBuffers.emplace_back();
            plan->outputBuffers.back().allocate (ch, maxBlock);
        }
    }

    for (const int n : order)
    {
        const auto un = static_cast<std::size_t> (n);
        RenderPlan::Step step;
        step.node = nodes[un].get();
        step.latency = outLatency[un];
        step.firstInput = static_cast<int> (plan->inputPorts.size());
        step.numInputs = static_cast<int> (inChannels[un].size());
        step.firstOutput = firstOutputOf[un];
        step.numOutputs = static_cast<int> (outChannels[un].size());

        if (step.numInputs > AudioPorts::maxPorts || step.numOutputs > AudioPorts::maxPorts)
            return fail ("block '" + nodeIds[un] + "' has too many ports");

        for (std::size_t p = 0; p < inChannels[un].size(); ++p)
        {
            RenderPlan::InputPort port;
            port.mix.allocate (inChannels[un][p], maxBlock);
            port.firstSource = static_cast<int> (plan->sources.size());

            for (const auto& e : edges)
            {
                if (e.to != n || e.toPort != static_cast<int> (p))
                    continue;

                RenderPlan::Source src;
                src.buffer = firstOutputOf[static_cast<std::size_t> (e.from)] + e.fromPort;

                const int delay = arrival[un] - outLatency[static_cast<std::size_t> (e.from)];
                if (delay > 0)
                {
                    src.delay = static_cast<int> (plan->delays.size());
                    plan->delays.emplace_back();
                    plan->delays.back().allocate (outChannels[static_cast<std::size_t> (e.from)][static_cast<std::size_t> (e.fromPort)], delay, maxBlock);
                }

                plan->sources.push_back (src);
                ++port.numSources;
            }

            plan->inputPorts.push_back (std::move (port));
        }

        plan->steps.push_back (step);
        plan->nodes.push_back (nodes[un]);
        plan->nodeIds.push_back (nodeIds[un]);
    }

    cache = std::move (newCache);
    result.plan = std::move (plan);
    return result;
}

} // namespace tubarig
