// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/graph/Swap.h"

#include <string>
#include <vector>

namespace tubarig
{

/** Fixed delay on one cord, for latency compensation of parallel paths. */
class CompensationDelay
{
public:
    void allocate (int channels, int delaySamples, int maxBlock);
    /** Writes src in, adds the signal from delaySamples ago into dest (mixed to dest's channels). */
    void process (const ChannelBuffer& src, ChannelBuffer& dest, int n) noexcept;
    int getDelay() const noexcept { return delay; }

private:
    ChannelBuffer ring;
    int delay = 0, size = 1, writePos = 0;
};

/** An immutable, compiled Rig: nodes in topological order with every buffer preallocated.
    Built by RigCompiler on a worker thread; process() runs on the audio thread.

    After an edit the plan also carries the swap (PLAN.md §6): ghost steps for outgoing
    nodes, and fade envelopes on new nodes and on cords that appeared or went away. The
    plan-wide envelopes run on `clock`, which starts when the plan first plays. */
struct RenderPlan
{
    struct Source
    {
        int buffer = -1;  // index into outputBuffers
        int delay = -1;   // index into delays, or -1 for a direct cord
        SwapEnvelope env; // fade for a cord that appeared or went away
        const Ghost* ghost = nullptr;  // a deleted block that keeps its inlet wired until it has finished
    };

    struct InputPort
    {
        ChannelBuffer mix;
        int firstSource = 0, numSources = 0;
        bool connected = false;  // fed by a cord of the rig, not only one fading away (or see Source::ghost)
        bool pitch = false;      // carries a note (PortSpec::pitch): not summed, not faded
    };

    struct Step
    {
        EffectNode* node = nullptr;
        int firstInput = 0, numInputs = 0;    // into inputPorts
        int firstOutput = 0, numOutputs = 0;  // into outputBuffers
        int latency = 0;                      // samples from the device input to this node's output
        SwapEnvelope inEnv, outEnv;           // swap fades (outEnv on the input if there are no outputs)
        Ghost* ghost = nullptr;               // outgoing node still sounding
    };

    std::vector<Step> steps;
    std::vector<InputPort> inputPorts;
    std::vector<Source> sources;
    std::vector<ChannelBuffer> outputBuffers;
    std::vector<std::shared_ptr<CompensationDelay>> delays;  // shared with the next plan while the cord stays

    std::vector<EffectNodePtr> nodes;  // keeps the nodes alive; parallel to steps
    std::vector<std::string> nodeIds;  // parallel to steps
    std::vector<GhostPtr> ghosts;      // keeps the ghosts alive

    /** The parameter values of the nodes this plan reuses from the last one. The audio thread
        writes them when it first runs the plan (before the bindings tick), so a change lands
        on the callback the plan does, whenever the compile ran (PLAN_CAPTURE 12b: replay is
        exact). New nodes get their values at compile time. Every param of every reused node,
        so a plan the audio thread never ran loses nothing. */
    struct ParamWrite
    {
        EffectNode* node = nullptr;
        int index = 0;
        float value = 0.0f;
    };
    std::vector<ParamWrite> paramWrites;
    int maxBlock = 0;
    double sampleRate = 0.0;

    SwapClock clock;
    int transitionLength = 0;  // samples until every plan-wide envelope is done

    /** Scratch for enveloped cords and gains, sized by the compiler. */
    ChannelBuffer scratch[maxPortChannels];
    std::vector<float> gains;

    bool transitionDone() const noexcept { return clock.now() >= transitionLength; }

    /** The live Input block whose device channel the engine analyses (the first one), or null. */
    const EffectNode* analysisInput = nullptr;

    /** Audio thread. n <= maxBlock. Device outputs must already be cleared. */
    void process (DeviceIO& device, int n, const AnalysisContext& analysis, const TempoContext& tempo = noTempo,
                  TempoCommandSink* tempoSink = nullptr, const MidiInBatch* midi = nullptr) noexcept;
};

/** Adds src into dest, up/down-mixing mono <-> stereo at the wire (PLAN.md §3). */
void mixInto (const ChannelBuffer& src, ChannelBuffer& dest, int n) noexcept;

} // namespace tubarig
