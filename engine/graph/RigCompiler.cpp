// SPDX-License-Identifier: GPL-2.0-or-later
#include "RigCompiler.h"

#include "engine/graph/BlockRegistry.h"

#include <algorithm>
#include <string_view>
#include <cmath>
#include <cstring>
#include <queue>
#include <set>

namespace tubarig
{

namespace
{
int msToSamples (double ms, double sampleRate)
{
    return std::max (1, static_cast<int> (std::lround (ms * 0.001 * sampleRate)));
}

/** The fade a tail policy uses on the incoming (fadeIn) or outgoing side. */
SwapEnvelope fadeFor (TailPolicy policy, bool fadeIn, double sampleRate, const SwapClock* clock)
{
    SwapEnvelope e;
    e.clock = clock;
    switch (policy)
    {
        case TailPolicy::ringOut:
            e.shape = fadeIn ? FadeShape::unitySumIn : FadeShape::unitySumOut;
            e.length = msToSamples (SwapTimes::ringOutInputMs, sampleRate);
            break;
        case TailPolicy::instant:
            e.shape = fadeIn ? FadeShape::equalPowerIn : FadeShape::equalPowerOut;
            e.length = msToSamples (SwapTimes::instantMs, sampleRate);
            break;
        case TailPolicy::crossfade:
            e.shape = fadeIn ? FadeShape::equalPowerIn : FadeShape::equalPowerOut;
            e.length = msToSamples (SwapTimes::crossfadeMs, sampleRate);
            break;
    }
    return e;
}

bool sameCord (const RigDescription::Cord& a, const RigDescription::Cord& b)
{
    return a.from == b.from && a.to == b.to && a.fromPort == b.fromPort && a.toPort == b.toPort;
}

std::string delayKey (const RigDescription::Cord& c, int delay)
{
    return c.from + ":" + std::to_string (c.fromPort) + ">" + c.to + ":" + std::to_string (c.toPort) + "#" + std::to_string (delay);
}
} // namespace

RigCompiler::Result RigCompiler::compile (const RigDescription& rig, State& state, double sampleRate, int maxBlock)
{
    // A rewire that reorders blocks (a -> b becomes b -> a) would loop old cords into new
    // ones. The kept blocks on such a loop are then rebuilt as fresh instances: the old
    // ones ghost out along the old wiring while the new ones fade in along the new.
    std::set<std::string> rebuild;
    for (int attempt = 0;; ++attempt)
    {
        std::set<std::string> more;
        auto result = compileOnce (rig, state, sampleRate, maxBlock, rebuild, attempt < 4 ? &more : nullptr);
        if (more.empty())
            return result;
        rebuild.insert (more.begin(), more.end());
    }
}

RigCompiler::Result RigCompiler::compileOnce (const RigDescription& rig, State& state, double sampleRate, int maxBlock,
                                              const std::set<std::string>& rebuild, std::set<std::string>* rebuildNext)
{
    Result result;
    const auto fail = [&result] (std::string message)
    {
        Result failed;
        failed.error = std::move (message);
        failed.warnings = result.warnings;
        return failed;
    };

    const bool swapping = state.fades && state.hasPrevious && ! state.nodes.empty();  // something was playing
    auto plan = std::make_unique<RenderPlan>();
    plan->maxBlock = maxBlock;
    plan->sampleRate = sampleRate;
    const SwapClock* planClock = &plan->clock;

    // 1. Nodes: reuse or create + prepare, then apply parameters
    std::vector<EffectNodePtr> nodes;
    std::vector<std::string> nodeIds;
    std::vector<char> isNew;
    std::vector<std::vector<float>> nodeValues;  // the params each node will have (its latency follows them)
    std::vector<TailPolicy> incomingPolicy;  // fade policy of a new node: the outgoing node's, else its own
    std::map<std::string, EffectNodePtr> newNodes;

    for (const auto& desc : rig.nodes)
    {
        if (newNodes.count (desc.id) > 0)
            return fail ("duplicate node id '" + desc.id + "'");

        EffectNodePtr previous, node;
        if (auto it = state.nodes.find (desc.id); it != state.nodes.end())
        {
            previous = it->second;
            const auto& info = previous->getInfo();
            if (desc.type == info.type && (desc.variant.empty() || desc.variant == info.variant) && rebuild.count (desc.id) == 0
                && EffectNode::normaliseFiles (info, desc.files) == previous->getFiles())  // a new file: a new instance
                node = previous;
        }

        const bool created = node == nullptr;
        if (created)
        {
            node = BlockRegistry::getInstance().create (desc.type, desc.variant);
            if (node == nullptr)
            {
                result.warnings += "unknown block type '" + desc.type + "' (" + desc.id + ") skipped\n";
                continue;
            }
        }

        // A replaced node of the same family hands its values over by role tag
        const EffectNode* donor = created && previous != nullptr && std::strcmp (previous->getInfo().type, node->getInfo().type) == 0
                                    ? previous.get()
                                    : nullptr;

        const auto& specs = node->getParamSpecs();
        std::vector<float> values (static_cast<std::size_t> (node->getNumParams()), 0.0f);
        for (int p = 0; p < node->getNumParams(); ++p)
        {
            const auto& spec = specs[static_cast<std::size_t> (p)];
            float value = spec.def;
            bool given = false;
            for (const auto& [paramId, v] : desc.params)
                if (paramId == spec.id)
                {
                    value = v;
                    given = true;
                }

            if (! given && donor != nullptr && spec.role[0] != '\0')
            {
                const auto& donorSpecs = donor->getParamSpecs();
                const auto compiled = state.values.find (desc.id);
                for (int q = 0; q < donor->getNumParams(); ++q)
                    if (std::strcmp (donorSpecs[static_cast<std::size_t> (q)].role, spec.role) == 0)
                    {
                        // The value it was compiled with, not its live one (a binding may be moving it)
                        value = compiled != state.values.end() && static_cast<int> (compiled->second.size()) == donor->getNumParams()
                                    ? compiled->second[static_cast<std::size_t> (q)]
                                    : donor->getParam (q);
                        break;
                    }
            }
            values[static_cast<std::size_t> (p)] = value;
            if (created)
                node->setParam (p, value);
            else
                plan->paramWrites.push_back ({ node.get(), p, value });  // the audio thread writes it (RenderPlan)
        }

        if (created)
        {
            node->setFiles (desc.files);
            node->prepareNode (sampleRate, maxBlock);  // after params, so smoothers start at their values; loads the files
        }

        newNodes[desc.id] = node;
        nodes.push_back (node);
        nodeIds.push_back (desc.id);
        isNew.push_back (created ? 1 : 0);
        nodeValues.push_back (std::move (values));
        incomingPolicy.push_back (previous != nullptr && created ? previous->getInfo().tailPolicy : node->getInfo().tailPolicy);
    }

    const int numNodes = static_cast<int> (nodes.size());
    const auto indexOf = [&nodeIds] (const std::string& id)
    {
        const auto it = std::find (nodeIds.begin(), nodeIds.end(), id);
        return it == nodeIds.end() ? -1 : static_cast<int> (it - nodeIds.begin());
    };
    const auto kept = [&] (const std::string& id)
    {
        const auto a = state.nodes.find (id);
        const auto b = newNodes.find (id);
        return a != state.nodes.end() && b != newNodes.end() && a->second == b->second;
    };

    // 2. Ghosts: still-sounding ones carry over; replaced or deleted nodes join them
    std::vector<GhostPtr> ghosts, newGhosts;
    if (swapping)
    {
        for (const auto& g : state.ghosts)
            if (! g->finished.load (std::memory_order_relaxed))
                ghosts.push_back (g);

        for (const auto& [id, old] : state.nodes)
        {
            if (kept (id))
                continue;

            auto g = std::make_shared<Ghost>();
            g->node = old;
            g->id = id;
            g->policy = old->getInfo().tailPolicy;
            for (const auto& oc : state.cords)
            {
                std::shared_ptr<CompensationDelay> delay;
                if (oc.delay > 0)
                    if (auto it = state.delays.find (delayKey (oc.cord, oc.delay)); it != state.delays.end())
                        delay = it->second;
                if (oc.cord.to == id)
                    g->inputs.push_back ({ oc.cord.from, oc.cord.fromPort, oc.cord.toPort, {}, false, delay });
                if (oc.cord.from == id)
                    g->outputs.push_back ({ oc.cord.fromPort, oc.cord.to, oc.cord.toPort, {}, false, delay });
            }

            if (g->policy == TailPolicy::ringOut)
            {
                g->inEnv = fadeFor (g->policy, false, sampleRate, &g->clock);
                // The cap follows the tail it has when the plan lands (the audio thread asks it
                // then: Ghost::afterProcess), not when this compile happened to run
                g->capPending = true;
                g->capSampleRate = sampleRate;
                g->retireFadeLength = msToSamples (SwapTimes::retireFadeMs, sampleRate);
                g->quietFadeLength = msToSamples (SwapTimes::quietFadeMs, sampleRate);
                g->silenceHold = msToSamples (SwapTimes::silenceHoldMs, sampleRate);
            }
            else
            {
                g->outEnv = fadeFor (g->policy, false, sampleRate, &g->clock);
            }
            ghosts.push_back (g);
            newGhosts.push_back (g);
        }

        // Ghosts that went out together keep their old wiring between them
        for (const auto& g : newGhosts)
            for (const auto& peer : newGhosts)
            {
                if (peer == g)
                    continue;
                for (auto& l : g->inputs)
                    if (l.fromId == peer->id)
                    {
                        l.peer = peer;
                        l.hasPeer = true;
                    }
                for (auto& l : g->outputs)
                    if (l.toId == peer->id)
                    {
                        l.peer = peer;
                        l.hasPeer = true;
                    }
            }
    }

    // Vertices: nodes [0, numNodes), then ghosts
    const auto infoOf = [&] (int v) -> const BlockInfo& {
        return v < numNodes ? nodes[static_cast<std::size_t> (v)]->getInfo()
                            : ghosts[static_cast<std::size_t> (v - numNodes)]->node->getInfo();
    };
    const auto ghostVertex = [&] (const GhostPtr& g)
    {
        for (std::size_t i = 0; i < ghosts.size(); ++i)
            if (ghosts[i] == g)
                return numNodes + static_cast<int> (i);
        return -1;
    };
    const auto portsOk = [&] (int from, int fromPort, int to, int toPort)
    {
        return from >= 0 && to >= 0 && fromPort >= 0 && fromPort < static_cast<int> (infoOf (from).outputs.size())
            && toPort >= 0 && toPort < static_cast<int> (infoOf (to).inputs.size())
            && infoOf (from).outputs[static_cast<std::size_t> (fromPort)].kind == infoOf (to).inputs[static_cast<std::size_t> (toPort)].kind;
    };

    // 3. Edges
    enum class Kind { graph, removed, ghost };
    struct Edge
    {
        int from, fromPort, to, toPort;
        Kind kind = Kind::graph;
        SwapEnvelope env;
        std::shared_ptr<CompensationDelay> delay;
        int cord = -1;  // graph edges: index into rig.cords
    };
    std::vector<Edge> edges;

    for (std::size_t ci = 0; ci < rig.cords.size(); ++ci)
    {
        const auto& c = rig.cords[ci];
        const int from = indexOf (c.from), to = indexOf (c.to);
        if (from < 0 || to < 0)
        {
            result.warnings += "cord " + c.from + " -> " + c.to + " skipped (missing node)\n";
            continue;
        }
        if (! portsOk (from, c.fromPort, to, c.toPort))
        {
            const bool exist = c.fromPort >= 0 && c.fromPort < static_cast<int> (infoOf (from).outputs.size())
                            && c.toPort >= 0 && c.toPort < static_cast<int> (infoOf (to).inputs.size());
            return fail ("cord " + c.from + " -> " + c.to + (exist ? " connects audio and modulation ports" : " uses a port that doesn't exist"));
        }
        edges.push_back ({ from, c.fromPort, to, c.toPort, Kind::graph, {}, nullptr, static_cast<int> (ci) });
    }

    const auto addSwapEdges = [&]
    {
        if (! swapping)
            return;

        // Ghost links. A link between two ghosts is added once, from the sending side.
        for (int gi = 0; gi < static_cast<int> (ghosts.size()); ++gi)
        {
            auto& g = *ghosts[static_cast<std::size_t> (gi)];  // link bookkeeping is the compiler's alone
            const int self = numNodes + gi;
            for (const auto& l : g.inputs)
            {
                const int from = l.hasPeer ? -1 : indexOf (l.fromId);
                if (! portsOk (from, l.fromPort, self, l.toPort))
                    continue;
                // Ring-out fades what live blocks feed in; a ghost feeding a ghost (a delay
                // into a reverb, both deleted) passes at unity, so the chain rings out together
                edges.push_back ({ from, l.fromPort, self, l.toPort, Kind::ghost, g.inEnv, l.delay, -1 });
            }
            for (auto& l : g.outputs)
            {
                const int live = indexOf (l.toId);
                const int peer = l.hasPeer ? ghostVertex (l.peer.lock()) : -1;
                // Only the old cord's own target keeps its compensation delay (one reader per line)
                const auto link = [&] (int to, std::shared_ptr<CompensationDelay> delay) {
                    if (portsOk (self, l.fromPort, to, l.toPort))
                        edges.push_back ({ self, l.fromPort, to, l.toPort, Kind::ghost, {}, std::move (delay), -1 });
                };
                if (peer >= 0)
                {
                    link (peer, l.delay);
                    // A tail must outlive a short crossfade: also send it to the replacement,
                    // which fades in as the peer fades out
                    if (g.policy == TailPolicy::ringOut && ghosts[static_cast<std::size_t> (peer - numNodes)]->policy != TailPolicy::ringOut)
                        link (live, nullptr);
                }
                else if (live >= 0 && ! l.followed)
                {
                    link (live, l.delay);
                }
                else if (! l.hasPeer)
                {
                    // Its block went away after this ghost was made: follow it into its ghost,
                    // and stay there. A new block that takes the id later must not grab the
                    // tail mid-flight (a step in both reverbs' inputs; found by the edit test)
                    l.followed = true;
                    for (int k = static_cast<int> (ghosts.size()); k-- > 0;)
                        if (ghosts[static_cast<std::size_t> (k)]->id == l.toId && numNodes + k != self)
                        {
                            link (numNodes + k, nullptr);
                            break;
                        }
                }
            }
        }

        // Cords between kept nodes that went away fade out, under the policy of a node
        // that was inserted next to them (an insert), else as a plain crossfade
        for (const auto& oc : state.cords)
        {
            const auto& c = oc.cord;
            if (! kept (c.from) || ! kept (c.to))
                continue;
            if (std::any_of (rig.cords.begin(), rig.cords.end(), [&c] (const auto& n) { return sameCord (n, c); }))
                continue;
            const int from = indexOf (c.from), to = indexOf (c.to);
            if (! portsOk (from, c.fromPort, to, c.toPort))
                continue;

            TailPolicy policy = TailPolicy::crossfade;
            for (const auto& e : edges)
                if (e.kind == Kind::graph && ((e.from == from && isNew[static_cast<std::size_t> (e.to)])
                                              || (e.to == to && isNew[static_cast<std::size_t> (e.from)])))
                {
                    policy = incomingPolicy[static_cast<std::size_t> (e.from == from ? e.to : e.from)];
                    break;
                }

            Edge e { from, c.fromPort, to, c.toPort, Kind::removed, {}, nullptr, -1 };
            e.env = fadeFor (policy, false, sampleRate, planClock);
            if (oc.delay > 0)
                if (auto it = state.delays.find (delayKey (c, oc.delay)); it != state.delays.end())
                    e.delay = it->second;
            edges.push_back (std::move (e));
        }
    };
    addSwapEdges();

    // 4. Topological order (Kahn); a cycle in the rig is an error. If only the swap's
    // extra links make one, the swap falls back to a hard switch.
    std::vector<int> order;
    const auto sortVertices = [&] (int numVertices)
    {
        std::vector<int> inDegree (static_cast<std::size_t> (numVertices), 0);
        for (const auto& e : edges)
            ++inDegree[static_cast<std::size_t> (e.to)];

        order.clear();
        std::queue<int> ready;
        for (int i = 0; i < numVertices; ++i)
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
        return static_cast<int> (order.size()) == numVertices;
    };

    if (! sortVertices (numNodes + static_cast<int> (ghosts.size())))
    {
        // Kept nodes on a loop whose inputs changed: ask for them to be rebuilt
        if (rebuildNext != nullptr)
        {
            std::vector<char> sorted (static_cast<std::size_t> (numNodes + static_cast<int> (ghosts.size())), 0);
            for (const int v : order)
                sorted[static_cast<std::size_t> (v)] = 1;
            const auto inputsOf = [] (const std::vector<RigDescription::Cord>& cords, const std::string& id) {
                std::vector<std::string> in;
                for (const auto& c : cords)
                    if (c.to == id)
                        in.push_back (c.from + ":" + std::to_string (c.fromPort) + ">" + std::to_string (c.toPort));
                std::sort (in.begin(), in.end());
                return in;
            };
            std::vector<RigDescription::Cord> oldCords;
            for (const auto& oc : state.cords)
                oldCords.push_back (oc.cord);

            for (int v = 0; v < numNodes; ++v)
            {
                if (sorted[static_cast<std::size_t> (v)] || isNew[static_cast<std::size_t> (v)]
                    || inputsOf (oldCords, nodeIds[static_cast<std::size_t> (v)]) == inputsOf (rig.cords, nodeIds[static_cast<std::size_t> (v)]))
                    continue;
                // On a loop: v reaches itself through unsorted vertices
                std::vector<char> seen (sorted.size(), 0);
                std::vector<int> stack { v };
                bool loops = false;
                while (! stack.empty() && ! loops)
                {
                    const int u = stack.back();
                    stack.pop_back();
                    for (const auto& e : edges)
                        if (e.from == u && ! sorted[static_cast<std::size_t> (e.to)])
                        {
                            loops = loops || e.to == v;
                            if (! seen[static_cast<std::size_t> (e.to)])
                            {
                                seen[static_cast<std::size_t> (e.to)] = 1;
                                stack.push_back (e.to);
                            }
                        }
                }
                if (loops)
                    rebuildNext->insert (nodeIds[static_cast<std::size_t> (v)]);
            }
            if (! rebuildNext->empty())
                return fail ("rebuild");  // compile() retries; state is untouched
        }

        edges.erase (std::remove_if (edges.begin(), edges.end(), [] (const Edge& e) { return e.kind != Kind::graph; }), edges.end());
        if (! sortVertices (numNodes))
            return fail ("the rig has a feedback loop (cords form a cycle)");
        result.warnings += "swap links would form a loop; switched without fades\n";
        ghosts.clear();
        newGhosts.clear();
    }
    const int numVertices = numNodes + static_cast<int> (ghosts.size());

    // 5. Channels and latency, in topological order. Nodes size their ports and latency
    // from the rig's own cords; ghosts take whatever feeds them.
    std::vector<std::vector<int>> outChannels (static_cast<std::size_t> (numVertices));
    std::vector<std::vector<int>> inChannels (static_cast<std::size_t> (numVertices));
    std::vector<int> arrival (static_cast<std::size_t> (numVertices), 0), outLatency (static_cast<std::size_t> (numVertices), 0);

    for (const int v : order)
    {
        const auto uv = static_cast<std::size_t> (v);
        const bool isGhost = v >= numNodes;
        const auto& info = infoOf (v);
        auto& ins = inChannels[uv];
        ins.assign (info.inputs.size(), 1);

        int maxArrival = 0;
        for (std::size_t p = 0; p < info.inputs.size(); ++p)
        {
            int widest = 1;
            for (const auto& e : edges)
            {
                if (e.to != v || e.toPort != static_cast<int> (p) || (e.kind != Kind::graph && ! isGhost))
                    continue;
                widest = std::max (widest, outChannels[static_cast<std::size_t> (e.from)][static_cast<std::size_t> (e.fromPort)]);
                // A cord with latency compensation off neither waits nor makes the block wait
                if (e.kind == Kind::graph && rig.cords[static_cast<std::size_t> (e.cord)].compensate)
                    maxArrival = std::max (maxArrival, outLatency[static_cast<std::size_t> (e.from)]);
            }
            ins[p] = info.inputs[p].channels == PortSpec::autoChannels ? widest : info.inputs[p].channels;
        }

        auto& outs = outChannels[uv];
        for (const auto& port : info.outputs)
            outs.push_back (port.channels != PortSpec::autoChannels ? port.channels : (ins.empty() ? 1 : ins[0]));

        arrival[uv] = maxArrival;
        outLatency[uv] = isGhost ? 0 : maxArrival + nodes[uv]->latencySamplesWith (nodeValues[uv].data());
    }

    // 6. Compensation delays and fades on the rig's own cords
    std::map<std::string, std::shared_ptr<CompensationDelay>> newDelays;
    std::vector<State::CompiledCord> compiledCords;
    const std::size_t numEdges = edges.size();
    for (std::size_t ei = 0; ei < numEdges; ++ei)
    {
        if (edges[ei].kind != Kind::graph)
            continue;
        const Edge e = edges[ei];
        const auto& c = rig.cords[static_cast<std::size_t> (e.cord)];
        const bool bothKept = kept (c.from) && kept (c.to);
        const int delay = c.compensate ? std::max (0, arrival[static_cast<std::size_t> (e.to)] - outLatency[static_cast<std::size_t> (e.from)]) : 0;

        std::shared_ptr<CompensationDelay> line;
        if (delay > 0)
        {
            const auto key = delayKey (c, delay);
            if (auto it = state.delays.find (key); bothKept && it != state.delays.end())
                line = it->second;  // same cord, same delay: keep its history
            else
            {
                line = std::make_shared<CompensationDelay>();
                line->allocate (outChannels[static_cast<std::size_t> (e.from)][static_cast<std::size_t> (e.fromPort)], delay, maxBlock);
            }
            newDelays[key] = line;
        }
        edges[ei].delay = line;
        compiledCords.push_back ({ c, delay });

        if (! swapping || ! bothKept)
            continue;  // cords at a new node ride on the node's own fade

        const auto old = std::find_if (state.cords.begin(), state.cords.end(), [&c] (const auto& oc) { return sameCord (oc.cord, c); });
        const auto& inlet = infoOf (e.to).inputs[static_cast<std::size_t> (e.toPort)];
        if (inlet.pitch)
            continue;  // a fade would read as a glide from another note
        const bool sidechain = inlet.sidechain;
        if (old == state.cords.end())
        {
            // Only a detector hears a sidechain inlet: a fade would read as a level change
            if (sidechain)
                continue;
            // A cord that appeared between kept nodes (a delete closing the gap): fade it in
            // under the policy of a block that just went away next to it
            TailPolicy policy = TailPolicy::crossfade;
            for (const auto& g : newGhosts)
            {
                const bool adjacent = std::any_of (g->inputs.begin(), g->inputs.end(), [&c] (const auto& l) { return l.fromId == c.from; })
                                   || std::any_of (g->outputs.begin(), g->outputs.end(), [&c] (const auto& l) { return l.toId == c.to; });
                if (adjacent)
                {
                    policy = g->policy;
                    break;
                }
            }
            edges[ei].env = fadeFor (policy, true, sampleRate, planClock);
        }
        else if (old->delay != delay)
        {
            // Compensation changed: crossfade the old delay into the new one
            edges[ei].env = fadeFor (TailPolicy::crossfade, true, sampleRate, planClock);
            Edge was = e;
            was.kind = Kind::removed;
            was.env = fadeFor (TailPolicy::crossfade, false, sampleRate, planClock);
            was.delay = nullptr;
            if (old->delay > 0)
                if (auto it = state.delays.find (delayKey (c, old->delay)); it != state.delays.end())
                    was.delay = it->second;
            edges.push_back (std::move (was));
        }
    }

    // 7. Build the plan
    std::vector<int> firstOutputOf (static_cast<std::size_t> (numVertices), 0);
    for (const int v : order)
    {
        firstOutputOf[static_cast<std::size_t> (v)] = static_cast<int> (plan->outputBuffers.size());
        for (const int ch : outChannels[static_cast<std::size_t> (v)])
        {
            plan->outputBuffers.emplace_back();
            plan->outputBuffers.back().allocate (ch, maxBlock);
        }
    }

    int transition = 0;
    const auto track = [&transition, planClock] (const SwapEnvelope& env)
    {
        if (env.clock == planClock)
            transition = std::max (transition, env.length);
    };

    for (const int v : order)
    {
        const auto uv = static_cast<std::size_t> (v);
        const bool isGhost = v >= numNodes;
        RenderPlan::Step step;
        step.node = isGhost ? ghosts[uv - static_cast<std::size_t> (numNodes)]->node.get() : nodes[uv].get();
        step.latency = outLatency[uv];
        step.firstInput = static_cast<int> (plan->inputPorts.size());
        step.numInputs = static_cast<int> (inChannels[uv].size());
        step.firstOutput = firstOutputOf[uv];
        step.numOutputs = static_cast<int> (outChannels[uv].size());

        const auto& id = isGhost ? ghosts[uv - static_cast<std::size_t> (numNodes)]->id : nodeIds[uv];
        if (step.numInputs > AudioPorts::maxPorts || step.numOutputs > AudioPorts::maxPorts)
            return fail ("block '" + id + "' has too many ports");

        if (isGhost)
        {
            auto& g = ghosts[uv - static_cast<std::size_t> (numNodes)];
            step.ghost = g.get();
            step.outEnv = g->outEnv;
            plan->ghosts.push_back (g);
        }
        else if (swapping && isNew[uv])
        {
            const auto policy = incomingPolicy[uv];
            (policy == TailPolicy::ringOut ? step.inEnv : step.outEnv) = fadeFor (policy, true, sampleRate, planClock);
            track (step.inEnv);
            track (step.outEnv);
        }

        for (std::size_t p = 0; p < inChannels[uv].size(); ++p)
        {
            RenderPlan::InputPort port;
            port.mix.allocate (inChannels[uv][p], maxBlock);
            port.firstSource = static_cast<int> (plan->sources.size());
            const auto& inlet = infoOf (v).inputs[p];
            port.pitch = inlet.pitch;

            for (const auto& e : edges)
            {
                if (e.to != v || e.toPort != static_cast<int> (p))
                    continue;
                if (inlet.pitch && ! isGhost && e.kind != Kind::graph)
                    continue;  // a cord going away takes its note with it

                RenderPlan::Source src;
                src.buffer = firstOutputOf[static_cast<std::size_t> (e.from)] + e.fromPort;
                src.env = e.env;
                if (inlet.pitch)
                    src.env = swapping && e.from < numNodes && isNew[static_cast<std::size_t> (e.from)]
                                ? fadeFor (incomingPolicy[static_cast<std::size_t> (e.from)], true, sampleRate, planClock)
                                : SwapEnvelope {};
                track (src.env);
                if (e.delay != nullptr)
                {
                    src.delay = static_cast<int> (plan->delays.size());
                    plan->delays.push_back (e.delay);
                }
                plan->sources.push_back (src);
                ++port.numSources;
                port.connected = port.connected || e.kind == Kind::graph || (e.kind == Kind::ghost && (isGhost || ! inlet.replacesEngine));
            }

            if (! isGhost && std::any_of (edges.begin(), edges.end(), [&] (const Edge& e)
                                          { return e.kind == Kind::graph && e.to == v && e.toPort == static_cast<int> (p); }))
                nodes[uv]->prepareInput (static_cast<int> (p));
            plan->inputPorts.push_back (std::move (port));
        }

        if (! isGhost && plan->analysisInput == nullptr && std::string_view (step.node->getInfo().type) == "Input")
            plan->analysisInput = step.node;
        plan->steps.push_back (step);
        plan->nodes.push_back (step.node == nullptr ? nullptr : (isGhost ? ghosts[uv - static_cast<std::size_t> (numNodes)]->node : nodes[uv]));
        plan->nodeIds.push_back (id);
    }

    plan->transitionLength = transition;
    for (int ch = 0; ch < maxPortChannels; ++ch)
        plan->scratch[ch].allocate (ch + 1, maxBlock);
    plan->gains.assign (static_cast<std::size_t> (maxBlock), 0.0f);

    state.nodes = std::move (newNodes);
    state.values.clear();
    for (std::size_t i = 0; i < nodeIds.size(); ++i)
        state.values[nodeIds[i]] = nodeValues[i];
    state.cords = std::move (compiledCords);
    state.delays = std::move (newDelays);
    state.ghosts = std::move (ghosts);
    state.hasPrevious = true;

    result.plan = std::move (plan);
    return result;
}

} // namespace tubarig
