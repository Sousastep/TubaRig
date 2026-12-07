// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/Analysis.h"
#include "engine/core/ChannelBuffer.h"
#include "engine/core/Meter.h"
#include "engine/core/Params.h"
#include "engine/core/Tempo.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <vector>

namespace tubarig
{

/** What happens to a block's output when it is swapped out or deleted (PLAN.md §6). */
enum class TailPolicy { instant, crossfade, ringOut };

/** What a port carries. Audio and modulation never connect to each other.
    - audio: mono or stereo audio.
    - mod: one audio-rate control channel, unipolar 0..1 (PLAN_EFFECTS §7c). Several
      sources into one mod inlet are summed (a block clamps what it reads if it must); an
      unconnected mod inlet reads 0. Mod cords are latency-compensated and fade on swaps
      like audio cords. */
enum class PortKind { audio, mod };

/** A port. channels: 1 = mono, 2 = stereo, autoChannels = as many as the widest source
    feeding it (an output port marked auto follows input port 0). Mod ports are mono.
    Audio ports come before mod ports, so port 0 is the audio path when there is one. */
struct PortSpec
{
    static constexpr int autoChannels = 0;
    const char* name;
    int channels = autoChannels;
    PortKind kind = PortKind::audio;

    static PortSpec modulation (const char* portName) noexcept { return { portName, 1, PortKind::mod }; }
};

/** Static description of a block type + variant. */
struct BlockInfo
{
    const char* type = "";
    const char* variant = "";
    std::vector<PortSpec> inputs;
    std::vector<PortSpec> outputs;
    std::vector<ParamSpec> params;  // block-specific params; the common ones are added by EffectNode
    TailPolicy tailPolicy = TailPolicy::crossfade;
    /** False when the wet path isn't a filtered copy of the input (a formant filter's
        phase, a pitch or frequency shifter, an octaver): its delay can't be measured by
        correlating with the input, so the conformance latency check skips it. */
    bool latencyMeasurable = true;
};

/** The device's audio, for Input and Output blocks. Valid only during process(). */
struct DeviceIO
{
    const float* const* inputs = nullptr;
    int numInputs = 0;
    float* const* outputs = nullptr;
    int numOutputs = 0;
    /** The monitor bus (PLAN_TEMPO §1.7): a stereo buffer owned by the Engine, cleared each
        chunk, that blocks like the Metronome add into (never the main outputs). The Engine
        sums it into the device's monitor outputs after the plan, if routed. Null = no
        monitor (a node run outside the engine). */
    ChannelBuffer* monitor = nullptr;
};

/** A node's audio for one process() call. Input buffers are already summed, mixed to the
    port's channel count and latency-compensated. Outputs are this node's own buffers. */
struct AudioPorts
{
    static constexpr int maxPorts = 4;
    const ChannelBuffer* inputs[maxPorts] {};
    int numInputs = 0;
    ChannelBuffer* outputs[maxPorts] {};
    int numOutputs = 0;
    DeviceIO* device = nullptr;
};

/** Control-rate context for a node's process() call. */
struct ControlPorts
{
    /** The engine-wide tuba analysis for this block. Never null. */
    const AnalysisContext* analysis = &noAnalysis;
    /** The engine's tempo clock for this chunk (PLAN_TEMPO §1.2). Never null. */
    const TempoContext* tempo = &noTempo;
};

/** One block instance. Not derived from yup::AudioProcessor (PLAN.md §3).

    Threading: construct, prepare() and destroy on non-audio threads; process() and
    reset() on the audio thread. Parameters are atomics, so the UI and bindings may set
    them at any time and they survive recompiles while the node is reused.

    Every block gets three common parameters, handled by EffectNode around process():
    input trim, output trim (dB, smoothed) and bypass, plus in/out meters.

    Bypass follows the block's tail policy (PLAN_APPENDIX §A2.7), with S-curve
    (raised-cosine) unity-sum fades against the latency-aligned dry input:
    - crossfade/instant: wet -> dry over 30 ms; once fully bypassed process() stops, and
      the block is reset() before it fades back in (no stale state).
    - ringOut: the block's input fades out over 20 ms while dry fades in; its output keeps
      sounding, so the tail rings out. process() stops once it has been silent
      (< -80 dBFS) for 100 ms. */
class EffectNode
{
public:
    enum CommonParam { trimIn, trimOut, bypass, numCommonParams };

    EffectNode() = default;
    virtual ~EffectNode() = default;

    virtual BlockInfo info() const = 0;
    virtual void prepare (double sampleRate, int maxBlockSize) = 0;
    virtual void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual float tailEstimateSeconds() const { return 0.0f; }
    /** The block's current latency. It may change with a parameter (a lookahead choice):
        then it must read the parameter's value, so the compiler (which compensates parallel
        paths with it at each compile) and the bypass dry path agree with the audio path; and
        maxLatencySamples() must return the largest it can be. */
    virtual int latencySamples() const { return 0; }
    virtual int maxLatencySamples() const { return latencySamples(); }

    /** Dynamics blocks: the largest gain reduction (dB, >= 0) since the last call, for the
        UI's GR meter (one reader). -1 = not a dynamics block. */
    virtual float takeGainReductionDb() noexcept { return -1.0f; }

    //==============================================================================
    /** Called once after construction (by the registry): builds the parameter table. */
    void initialise();

    /** Engine side, non-audio thread: prepares common state, then calls prepare(). */
    void prepareNode (double sampleRate, int maxBlockSize);

    /** Engine side, audio thread: trims, bypass, meters around process(). */
    void processNode (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept;

    //==============================================================================
    /** All parameters: block-specific first, then trim_in, trim_out, bypass. */
    const std::vector<ParamSpec>& getParamSpecs() const noexcept { return specs; }
    int getNumParams() const noexcept { return static_cast<int> (specs.size()); }
    int findParam (const char* paramId) const noexcept;

    void setParam (int index, float value) noexcept;
    float getParam (int index) const noexcept;

    /** Average processing cost in nanoseconds per sample (the engine times every block). */
    float getCostNsPerSample() const noexcept { return costNs.load (std::memory_order_relaxed); }
    void addCost (double nanoseconds, int numSamples) noexcept
    {
        const auto v = static_cast<float> (nanoseconds / static_cast<double> (std::max (1, numSamples)));
        const float c = costNs.load (std::memory_order_relaxed);
        costNs.store (c == 0.0f ? v : c + (v - c) * 0.02f, std::memory_order_relaxed);
    }

    MeterSlot& getInputMeter() noexcept { return inMeter; }
    MeterSlot& getOutputMeter() noexcept { return outMeter; }

    const BlockInfo& getInfo() const noexcept { return cachedInfo; }
    double getSampleRate() const noexcept { return sampleRate; }

protected:
    /** Number of block-specific params (the common ones follow). */
    int numBlockParams() const noexcept { return getNumParams() - numCommonParams; }

private:
    BlockInfo cachedInfo;
    std::vector<ParamSpec> specs;
    std::unique_ptr<ParamState[]> params;

    double sampleRate = 48000.0;
    LinearSmoother trimInGain, trimOutGain, bypassMix;
    std::vector<float> bypassGains;  // shaped bypass amount per sample, this block
    bool idle = false;               // fully bypassed and not running process()
    int bypassSilent = 0, silenceHold = 1;  // ring-out bypass: samples of silent tail so far
    int quietFade = 1;                      // ...then the last of the tail fades over this
    ChannelBuffer dryBuffer;  // input copy, for bypass (delayed by latencySamples())
    std::vector<float> dryDelay[maxPortChannels];
    int dryDelayPos = 0;
    MeterSlot inMeter, outMeter;
    std::atomic<float> costNs { 0.0f };
};

using EffectNodePtr = std::shared_ptr<EffectNode>;

} // namespace tubarig
