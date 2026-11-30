// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/ChannelBuffer.h"
#include "engine/core/Meter.h"
#include "engine/core/Params.h"

#include <memory>
#include <vector>

namespace tubarig
{

/** What happens to a block's output when it is swapped out or deleted (PLAN.md §6). */
enum class TailPolicy { instant, crossfade, ringOut };

/** An audio port. channels: 1 = mono, 2 = stereo, autoChannels = as many as the
    widest source feeding it (an output port marked auto follows input port 0). */
struct PortSpec
{
    static constexpr int autoChannels = 0;
    const char* name;
    int channels = autoChannels;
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
};

/** The device's audio, for Input and Output blocks. Valid only during process(). */
struct DeviceIO
{
    const float* const* inputs = nullptr;
    int numInputs = 0;
    float* const* outputs = nullptr;
    int numOutputs = 0;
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

/** Control-rate signals between nodes (sidechains, envelopes). Empty until a block needs it. */
struct ControlPorts
{
};

/** One block instance. Not derived from yup::AudioProcessor (PLAN.md §3).

    Threading: construct, prepare() and destroy on non-audio threads; process() and
    reset() on the audio thread. Parameters are atomics, so the UI and bindings may set
    them at any time and they survive recompiles while the node is reused.

    Every block gets three common parameters, handled by EffectNode around process():
    input trim, output trim (dB, smoothed) and bypass (smoothed crossfade to the dry
    input), plus in/out meters. */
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
    virtual int latencySamples() const { return 0; }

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
    ChannelBuffer dryBuffer;  // input copy, for bypass (delayed by latencySamples())
    std::vector<float> dryDelay[maxPortChannels];
    int dryDelayPos = 0;
    MeterSlot inMeter, outMeter;
};

using EffectNodePtr = std::shared_ptr<EffectNode>;

} // namespace tubarig
