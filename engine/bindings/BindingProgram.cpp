// SPDX-License-Identifier: GPL-2.0-or-later
#include "BindingProgram.h"

#include "engine/bindings/TargetParams.h"
#include "engine/graph/RenderPlan.h"

#include <algorithm>
#include <functional>
#include <set>

namespace tubarig
{

void BindingProgram::tick (const ControllerState& pad, float dt, GraphActionQueue* actions, const BindingEnvironment& env) noexcept TUBARIG_NONBLOCKING
{
    for (auto& s : slots)
        s.written = false;

    const TickContext ctx { pad, dt, slots.data(), actions, *env.tempo, *env.analysis, env.tempoSink, env.time, env.samples, env.rumble, env.midi, env.midiOut, env.osc, env.visuals, env.live };
    for (auto& step : steps)
        step.block->tick (step.config, inputs.data() + step.firstInput, outputs.data() + step.firstOutput, ctx);

    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        const auto& step = steps[i];
        const bool sink = monitorCount[i] > 0 && step.block->info().outputs.empty();
        for (int k = 0; k < monitorCount[i]; ++k)
        {
            const Signal& v = sink ? *inputs[static_cast<std::size_t> (step.firstInput)] : outputs[static_cast<std::size_t> (step.firstOutput + k)];
            const auto slot = static_cast<std::size_t> (monitorFirst[i] + k);
            monitor[slot * 2].store (v.x, std::memory_order_relaxed);
            monitor[slot * 2 + 1].store (v.y, std::memory_order_relaxed);
            const auto on = static_cast<std::uint8_t> (v.on() ? 1 : 0);
            if (on != 0 && monitorWasOn[slot] == 0)
                monitorEdges[slot].fetch_add (1, std::memory_order_relaxed);
            monitorWasOn[slot] = on;
        }
    }

    for (const auto& s : slots)
    {
        if (! s.written)
            continue;
        const auto& spec = s.node->getParamSpecs()[static_cast<std::size_t> (s.param)];
        s.node->setParam (s.param, std::clamp (s.value, spec.min, spec.max));
    }
}

std::map<std::string, std::vector<Signal>> BindingProgram::getValues() const
{
    std::map<std::string, std::vector<Signal>> values;
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        if (baseBlockId (ids[i]) != ids[i])
            continue;  // a Target's further parameters: the same value
        auto& v = values[ids[i]];
        for (int k = 0; k < monitorCount[i]; ++k)
        {
            const auto at = static_cast<std::size_t> ((monitorFirst[i] + k) * 2);
            v.push_back ({ monitor[at].load (std::memory_order_relaxed), monitor[at + 1].load (std::memory_order_relaxed) });
        }
    }
    return values;
}

std::map<std::string, std::vector<std::uint32_t>> BindingProgram::getEdges() const
{
    std::map<std::string, std::vector<std::uint32_t>> edges;
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        if (baseBlockId (ids[i]) != ids[i])
            continue;
        auto& e = edges[ids[i]];
        for (int k = 0; k < monitorCount[i]; ++k)
            e.push_back (monitorEdges[static_cast<std::size_t> (monitorFirst[i] + k)].load (std::memory_order_relaxed));
    }
    return edges;
}

Signal BindingProgram::getOutput (const std::string& id, int port) const
{
    for (std::size_t i = 0; i < steps.size(); ++i)
        if (ids[i] == id && port >= 0 && port < static_cast<int> (steps[i].block->info().outputs.size()))
            return outputs[static_cast<std::size_t> (steps[i].firstOutput + port)];
    return {};
}

namespace
{
/** PLAN_APPENDIX §A7: a Target finds its parameter by node id + param id; if that node is gone
    (or lacks the param), by node type (the Target's `node_type` setting) + role tag: the first live
    node of that type, in signal order, with a param whose id or role is `paramId`. */
std::pair<EffectNode*, int> resolveTarget (const std::vector<std::pair<std::string, EffectNode*>>& nodes, const std::string& nodeId,
                                           const std::string& paramId, const std::string& type)
{
    const auto byRole = [&paramId] (EffectNode* n)
    {
        if (const int p = n->findParam (paramId.c_str()); p >= 0)
            return p;
        const auto& specs = n->getParamSpecs();
        for (std::size_t i = 0; i < specs.size(); ++i)
            if (paramId == specs[i].role)
                return static_cast<int> (i);
        return -1;
    };
    for (const auto& [id, n] : nodes)
        if (id == nodeId)
            if (const int p = n->findParam (paramId.c_str()); p >= 0)
                return { n, p };
    if (! type.empty())
        for (const auto& [id, n] : nodes)
            if (type == n->info().type)
                if (const int p = byRole (n); p >= 0)
                    return { n, p };
    return { nullptr, -1 };
}

/** Whether output `port` of a block carries -1..1 (centred on 0) rather than 0..1, from its
    type, settings and which of its inputs do. A normalized Target fed by one maps -1..1 across a
    parameter centred on 0 (BlockConfig::bipolar). Unknown blocks read as 0..1. */
bool bipolarOutput (const std::string& type, int port, const BindingSettings& s, const std::function<bool (int)>& input)
{
    if (type == "SplitAxes")
        return port <= 1;  // x, y; up/down/left/right are 0..1
    if (type == "MidiBend")
        return true;
    if (type == "Smooth" || type == "ValueGate")
        return input (0);
    if (type == "Curve")
        return s.num ("bipolar", 0.0f) > 0.5f && input (0);
    if (type == "Scale")
    {
        const float a = s.num ("out_min", 0.0f), b = s.num ("out_max", 1.0f);
        return std::min (a, b) < 0.0f && std::max (a, b) > 0.0f;
    }
    if (type == "Select")
        return input (1) || input (2) || input (3) || input (4);
    return false;
}
} // namespace

BindingCompiler::Result BindingCompiler::compileWith (const BindingDescription& d, State& state, const Hooks& hooks)
{
    Result result;
    const auto fail = [&result, &hooks] (std::string message)
    {
        result.error = std::string (hooks.what) + ": " + std::move (message);
        return std::move (result);
    };

    // Instances: reuse by id + type, so state carries over
    State next;
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < d.blocks.size(); ++i)
    {
        const auto& b = d.blocks[i];
        if (! index.emplace (b.id, i).second)
            return fail ("duplicate block id '" + b.id + "'");
        const auto old = state.blocks.find (b.id);
        auto instance = old != state.blocks.end() && old->second.first == b.type ? old->second.second : hooks.create (b.type);
        if (instance == nullptr)
            return fail ("unknown block type '" + b.type + "' (" + b.id + ")");
        next.blocks[b.id] = { b.type, instance };
    }

    // Wires: ports in range, types compatible, one wire per input
    std::vector<std::vector<const BindingDescription::Wire*>> feeds (d.blocks.size());
    std::set<std::pair<std::string, int>> wiredInputs;
    for (const auto& w : d.wires)
    {
        const auto f = index.find (w.from), t = index.find (w.to);
        if (f == index.end() || t == index.end())
            return fail ("wire " + w.from + " -> " + w.to + " refers to an unknown block");
        const auto& out = next.blocks[w.from].second->info().outputs;
        const auto& in = next.blocks[w.to].second->info().inputs;
        if (w.fromPort < 0 || w.fromPort >= static_cast<int> (out.size()) || w.toPort < 0 || w.toPort >= static_cast<int> (in.size()))
            return fail ("wire " + w.from + " -> " + w.to + ": no such port");
        const auto from = out[static_cast<std::size_t> (w.fromPort)].type, to = in[static_cast<std::size_t> (w.toPort)].type;
        if (! canConnect (from, to))
            return fail ("wire " + w.from + "." + out[static_cast<std::size_t> (w.fromPort)].name + " -> " + w.to + "."
                         + in[static_cast<std::size_t> (w.toPort)].name + ": " + toString (from) + " can't feed " + toString (to));
        if (! wiredInputs.insert ({ w.to, w.toPort }).second)
            return fail ("input " + w.to + "." + in[static_cast<std::size_t> (w.toPort)].name + " has two wires");
        feeds[t->second].push_back (&w);
    }

    // Topological order (Kahn); a loop is an error (no Previous block yet)
    std::vector<int> pending (d.blocks.size(), 0);
    for (std::size_t i = 0; i < d.blocks.size(); ++i)
        pending[i] = static_cast<int> (feeds[i].size());
    std::vector<std::size_t> order, ready;
    for (std::size_t i = d.blocks.size(); i-- > 0;)
        if (pending[i] == 0)
            ready.push_back (i);
    while (! ready.empty())
    {
        const auto i = ready.back();
        ready.pop_back();
        order.push_back (i);
        for (std::size_t j = 0; j < d.blocks.size(); ++j)
            for (const auto* w : feeds[j])
                if (w->from == d.blocks[i].id && --pending[j] == 0)
                    ready.push_back (j);
    }
    if (order.size() != d.blocks.size())
        return fail ("the wires form a loop");

    auto program = std::make_unique<BindingProgram>();
    std::map<std::size_t, int> firstOutput;
    int outputCount = 0;
    for (const auto i : order)
    {
        firstOutput[i] = outputCount;
        outputCount += static_cast<int> (next.blocks[d.blocks[i].id].second->info().outputs.size());
    }
    program->outputs.assign (static_cast<std::size_t> (outputCount), Signal {});
    std::vector<bool> bipolar (static_cast<std::size_t> (outputCount), false);  // per output: -1..1 (bipolarOutput)

    for (const auto i : order)
    {
        const auto& b = d.blocks[i];
        auto& block = next.blocks[b.id].second;
        BindingProgram::Step step;
        step.block = block;
        if (auto e = block->configure (b.settings, step.config); ! e.empty())
            return fail (b.id + ": " + e);

        // Inputs point at their source's output, else at `unwired`
        step.firstInput = static_cast<int> (program->inputs.size());
        step.firstOutput = firstOutput[i];
        const auto numInputs = block->info().inputs.size();
        for (std::size_t p = 0; p < numInputs; ++p)
            program->inputs.push_back (&program->unwired);
        std::vector<bool> bipolarIn (numInputs, false);
        for (const auto* w : feeds[i])
        {
            const auto src = static_cast<std::size_t> (firstOutput[index[w->from]] + w->fromPort);
            program->inputs[static_cast<std::size_t> (step.firstInput + w->toPort)] = &program->outputs[src];
            step.config.connected |= 1u << static_cast<unsigned> (w->toPort);
            bipolarIn[static_cast<std::size_t> (w->toPort)] = bipolar[src];
        }
        const auto inputBipolar = [&bipolarIn] (int p) { return p >= 0 && p < static_cast<int> (bipolarIn.size()) && bipolarIn[static_cast<std::size_t> (p)]; };
        for (int k = 0; k < static_cast<int> (block->info().outputs.size()); ++k)
            bipolar[static_cast<std::size_t> (step.firstOutput + k)] = bipolarOutput (b.type, k, b.settings, inputBipolar);

        step.config.owner = midiOwner (b.id);
        hooks.resolve (step, b, inputBipolar (0), result, *program);
        program->steps.push_back (std::move (step));
        program->ids.push_back (b.id);
    }

    // Monitor slots: outputs, or input 0 for a sink
    int total = 0;
    for (const auto& step : program->steps)
    {
        const auto& info = step.block->info();
        const int count = ! info.outputs.empty() ? static_cast<int> (info.outputs.size()) : (info.inputs.empty() ? 0 : 1);
        program->monitorFirst.push_back (total);
        program->monitorCount.push_back (count);
        total += count;
    }
    program->monitor = std::make_unique<std::atomic<float>[]> (static_cast<std::size_t> (std::max (1, total * 2)));
    program->monitorEdges = std::make_unique<std::atomic<std::uint32_t>[]> (static_cast<std::size_t> (std::max (1, total)));
    program->monitorWasOn.assign (static_cast<std::size_t> (std::max (1, total)), 0);

    state = std::move (next);
    result.program = std::move (program);
    return result;
}

namespace
{
/** The Rig block a state block reads: by id, else the first live one of `type`; null = neither. */
template <class Source>
const Source* findSource (const std::vector<std::pair<std::string, EffectNode*>>& nodes, const std::string& nodeId, const std::string& type)
{
    for (const auto& [id, n] : nodes)
        if (id == nodeId)
            if (const auto* s = dynamic_cast<const Source*> (n))
                return s;
    if (! type.empty())
        for (const auto& [id, n] : nodes)
            if (type == n->info().type)
                if (const auto* s = dynamic_cast<const Source*> (n))
                    return s;
    return nullptr;
}
} // namespace

namespace
{
/** A Target with several parameters as one Target per parameter, each fed by the same wire. */
BindingDescription withOneParamPerTarget (const BindingDescription& d)
{
    BindingDescription result;
    std::map<std::string, std::size_t> parts;
    for (const auto& b : d.blocks)
    {
        result.blocks.push_back (b);
        if (b.type != "Target" || b.settings.str ("also", "").empty())
            continue;
        const auto params = targetParams (b.settings);
        parts[b.id] = params.size();
        for (std::size_t i = 1; i < params.size(); ++i)
        {
            auto part = b;
            part.id = partBlockId (b.id, i);
            part.settings.values["node"] = params[i].node;
            part.settings.values["param"] = params[i].param;
            part.settings.values["node_type"] = params[i].type;
            result.blocks.push_back (std::move (part));
        }
    }
    for (const auto& w : d.wires)
    {
        result.wires.push_back (w);
        if (const auto it = parts.find (w.to); it != parts.end())
            for (std::size_t i = 1; i < it->second; ++i)
                result.wires.push_back ({ w.from, partBlockId (w.to, i), w.fromPort, w.toPort });
    }
    return result;
}
} // namespace

BindingCompiler::Result BindingCompiler::compile (const BindingDescription& d, State& state, const RenderPlan& plan, const IoDirectory* io)
{
    // Live Rig nodes by id (not ghosts)
    std::vector<std::pair<std::string, EffectNode*>> nodes;
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
        if (plan.steps[i].ghost == nullptr)
            nodes.emplace_back (plan.nodeIds[i], plan.nodes[i].get());

    Hooks hooks;
    hooks.what = "bindings";
    hooks.create = BindingRegistry::create;
    hooks.resolve = [&] (BindingProgram::Step& step, const BindingDescription::Block& b, bool bipolarIn, Result& result, BindingProgram& program)
    {
        for (const auto& spec : step.block->info().settings)
        {
            if (spec.kind != SettingSpec::Kind::midiIn && spec.kind != SettingSpec::Kind::midiOut)
                continue;
            // A MIDI device: by identifier, then name; "any" input listens to every device
            const bool input = spec.kind == SettingSpec::Kind::midiIn;
            const auto name = b.settings.str (spec.key, spec.defText), identifier = b.settings.str ("device_id", "");
            int slot = -1;
            if (input && (name.empty() || name == "any"))
                slot = MidiInputState::anyDevice;
            else if (io != nullptr)
                slot = IoDirectory::find (input ? io->midiIn : io->midiOut, identifier, name);
            step.config.device = slot;
            if (slot < 0)
            {
                result.unresolved.push_back (b.id);
                result.warnings += "bindings: " + b.id + ": MIDI device '" + name + "' isn't on; it does nothing\n";
            }
        }

        if (b.type == "Target")
        {
            const auto nodeId = b.settings.str ("node", ""), paramId = b.settings.str ("param", "");
            const auto resolved = resolveTarget (nodes, nodeId, paramId, b.settings.str ("node_type", ""));
            EffectNode* const node = resolved.first;
            const int param = resolved.second;
            if (param < 0)
            {
                const auto id = baseBlockId (b.id);
                if (std::find (result.unresolved.begin(), result.unresolved.end(), id) == result.unresolved.end())
                    result.unresolved.push_back (id);
                result.warnings += "bindings: target " + id + " (" + nodeId + "." + paramId + ") not found; it does nothing\n";
            }
            else
            {
                auto& slots = program.slots;
                const auto it = std::find_if (slots.begin(), slots.end(), [&] (const ParamSlot& s) { return s.node == node && s.param == param; });
                step.config.slot = static_cast<int> (it - slots.begin());
                if (it == slots.end())
                    slots.push_back ({ node, param });
                step.config.bipolar = bipolarIn && isBipolar (node->getParamSpecs()[static_cast<std::size_t> (param)]);
            }
        }
        else if (b.type == "LooperState")
        {
            // A Looper by id, else the first live one of `node_type` (both variants are LooperSources)
            const auto nodeId = b.settings.str ("node", ""), type = b.settings.str ("node_type", "");
            const auto* found = findSource<LooperSource> (nodes, nodeId, type);
            step.config.looper = found;
            if (found == nullptr)
            {
                result.unresolved.push_back (b.id);
                result.warnings += "bindings: looper state " + b.id + " (" + nodeId + ") not found; it reads stopped\n";
            }
        }
        else if (b.type == "DelayState")
        {
            // A Delay by id, else the first live one of `node_type` (every variant is a DelaySource)
            const auto nodeId = b.settings.str ("node", ""), type = b.settings.str ("node_type", "");
            step.config.delay = findSource<DelaySource> (nodes, nodeId, type);
            if (step.config.delay == nullptr)
            {
                result.unresolved.push_back (b.id);
                result.warnings += "bindings: delay state " + b.id + " (" + nodeId + ") not found; it reads silent\n";
            }
        }
        else if (b.type == "GateState")
        {
            // A Noise Gate by id, else the first live one of `node_type`
            const auto nodeId = b.settings.str ("node", ""), type = b.settings.str ("node_type", "");
            const auto* found = findSource<GateSource> (nodes, nodeId, type);
            step.config.gate = found;
            if (found == nullptr)
            {
                result.unresolved.push_back (b.id);
                result.warnings += "bindings: gate state " + b.id + " (" + nodeId + ") not found; it reads closed\n";
            }
        }
    };
    return compileWith (withOneParamPerTarget (d), state, hooks);
}

} // namespace tubarig
