// SPDX-License-Identifier: GPL-2.0-or-later
#include "VisualTap.h"

#include "engine/bindings/BindingProgram.h"
#include "engine/core/Gate.h"
#include "engine/core/Looper.h"
#include "engine/core/VisualSource.h"
#include "engine/graph/RenderPlan.h"

#include <algorithm>
#include <string>

namespace tubarig
{

VisualTap::VisualTap (const std::vector<VisualSourceRef>& sources, std::uint32_t layoutId, const RenderPlan& plan, const BindingProgram* bindings)
    : layout (layoutId)
{
    // A live Rig block by id, else the first of its type (as Targets and Looper State find theirs)
    const auto find = [&plan] (const VisualSourceRef& ref) -> const EffectNode*
    {
        const EffectNode* ofType = nullptr;
        for (std::size_t i = 0; i < plan.steps.size(); ++i)
        {
            if (plan.steps[i].ghost != nullptr)
                continue;
            if (plan.nodeIds[i] == ref.id)
                return plan.nodes[i].get();
            if (ofType == nullptr && ! ref.nodeType.empty() && ref.nodeType == plan.nodes[i]->info().type)
                ofType = plan.nodes[i].get();
        }
        return ofType;
    };

    for (std::size_t s = 0; s < std::min (sources.size(), static_cast<std::size_t> (VisualSnapshot::maxSources)); ++s)
    {
        const auto& ref = sources[s];
        Entry e;
        switch (ref.kind)
        {
            case VisualSourceRef::Kind::rigSend: e.send = dynamic_cast<const VisualSource*> (find (ref)); break;
            case VisualSourceRef::Kind::looper: e.looper = dynamic_cast<const LooperSource*> (find (ref)); break;
            case VisualSourceRef::Kind::gate:
                e.gate = dynamic_cast<const GateSource*> (find (ref));
                e.isGate = true;
                break;
            case VisualSourceRef::Kind::binding:
                if (bindings != nullptr)
                    for (const auto& step : bindings->steps)
                        if (const auto* source = dynamic_cast<const BindingVisualSource*> (step.block.get()); source != nullptr && e.binding == nullptr && ref.id == step.config.text.data())
                            e.binding = source;
                break;
        }
        entries.push_back (e);
    }
}

void VisualTap::capture (VisualQueue& queue, const Chunk& chunk, const TempoContext& tempo, const AnalysisContext& analysis) const noexcept TUBARIG_NONBLOCKING
{
    constexpr std::uint64_t every = VisualSnapshot::every;
    for (std::uint64_t at = (chunk.start / every + 1) * every; at <= chunk.start + static_cast<std::uint64_t> (chunk.samples); at += every)
    {
        const int done = static_cast<int> (at - chunk.start);  // samples of the chunk before it, from 1
        VisualSnapshot s;
        s.sample = at;
        s.sampleRate = chunk.sampleRate;
        s.callback = chunk.callback;
        s.ahead = chunk.ahead;
        s.epoch = chunk.epoch;
        s.layout = layout;
        s.beat = tempo.beatAtBlockStart + static_cast<double> (done) * tempo.beatsPerSample;
        s.bpm = tempo.bpm;
        s.beatsPerBar = tempo.beatsPerBar;
        s.swing = tempo.swing;
        s.generation = tempo.generation;
        s.playing = tempo.playing;
        s.linkActive = tempo.linkActive;
        s.analysis = analysis;
        s.onsets = chunk.onsets;
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const auto& e = entries[i];
            auto& slot = s.slots[i];
            if (e.send != nullptr)
            {
                slot.a = e.send->getVisualBlock()[done - 1];
            }
            else if (e.binding != nullptr)
            {
                const auto& v = e.binding->getVisual();
                slot = { v.value, v.gate ? 1.0f : 0.0f, v.gateRises, v.triggers };
            }
            else if (e.looper != nullptr)
            {
                const auto v = e.looper->getLooperStatus();
                slot = { static_cast<float> (static_cast<int> (v.state)), v.position, v.loopStarts, v.finishes };
            }
            else if (e.isGate)
            {
                slot.a = e.gate != nullptr ? e.gate->getGateClosed() : 1.0f;
            }
        }
        queue.push (s);  // full: dropped
    }
}

} // namespace tubarig
