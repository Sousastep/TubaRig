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
#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

class PluginSlot;  // engine/core/PluginHost.h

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
    Audio ports come before mod ports, so port 0 is the audio path when there is one.
    A sidechain inlet is an audio inlet that only a detector hears (the Dynamics blocks'
    key): a cord into it never fades on a swap (a fade would read as a level change), and
    the block knows whether a cord feeds it (AudioPorts::connected).
    A pitch port is a mod port that carries a note (engine/dsp/PitchSignal.h: 0..1 over C0..C6,
    0 = no note yet), so it can also move any other orange inlet. A cord into a pitch inlet is
    never faded or summed (either would read as another note): the last one wired wins, and
    EffectNode hands the block that note as its analysis pitch. Unwired, the block follows the
    engine's own tracker.
    `replacesEngine`: a mod inlet that, wired, stands in for something the engine measures (the
    pitch, the playing level). Only a cord of the rig counts as wired, not a deleted block
    fading out, so the engine's signal returns at once. */
struct PortSpec
{
    static constexpr int autoChannels = 0;
    const char* name;
    int channels = autoChannels;
    PortKind kind = PortKind::audio;
    bool sidechain = false;
    bool pitch = false;
    bool replacesEngine = false;

    static PortSpec modulation (const char* portName) noexcept { return { portName, 1, PortKind::mod }; }
    static PortSpec sidechainInput (const char* portName) noexcept { return { portName, autoChannels, PortKind::audio, true }; }
    static PortSpec pitchInput() noexcept { return { "pitch", 1, PortKind::mod, false, true, true }; }
    static PortSpec pitchOutput() noexcept { return { "pitch", 1, PortKind::mod, false, true }; }
    static PortSpec envelopeInput() noexcept { return { "env", 1, PortKind::mod, false, false, true }; }
};

/** A file a block loads (a sample), named by a node's `File` child in the Rig (PLAN_TEMPO 8i).
    `def` is the path used when the Rig names none: "builtin:<sound>" (one the block synthesizes)
    or an absolute path. */
struct FileSlot
{
    const char* id;
    const char* name;
    const char* def = "builtin:";
    const char* description = "";  // the inspector's hover help
    const char* builtins = "";     // the block's own sounds, "kick|snare": path "builtin:kick"
    bool folders = false;          // the path may also be a folder of samples
};

/** (slot id, path), one per FileSlot of a block, in its order. */
using FileValues = std::vector<std::pair<std::string, std::string>>;

/** Static description of a block type + variant. */
struct BlockInfo
{
    const char* type = "";
    const char* variant = "";
    std::vector<PortSpec> inputs;
    std::vector<PortSpec> outputs;
    std::vector<ParamSpec> params;  // block-specific params; the common ones are added by EffectNode
    std::vector<FileSlot> files;    // loaded in prepare(); a change makes a new instance (a swap)
    TailPolicy tailPolicy = TailPolicy::crossfade;
    /** False when the wet path isn't a filtered copy of the input (a formant filter's
        phase, a pitch or frequency shifter, an octaver): its delay can't be measured by
        correlating with the input, so the conformance latency check skips it. */
    bool latencyMeasurable = true;
    /** Two audio outlets, port 0 `dry` (left) and port 1 the wet (right), not summed (Delay,
        Granular, Octaver, Stutter, Looper). EffectNode then applies trim_out to the wet outlet
        only (port 0 is untouched by it, and only port 1 is metered); bypassed, the dry outlet
        passes the latency-aligned input and the wet one fades out (crossfade policies) or keeps
        ringing on what it already holds (ring-out). */
    bool dryWetOutputs = false;
    /** A dry/wet, ring-out block that records a modulation signal beside its audio (Stutter,
        Looper; ModLane.h): input port 1 is `mod`, output ports 2 and 3 are `mod dry` and `mod wet`,
        which mirror the two audio outlets. Bypass treats them the same way, trims don't. */
    bool modLane = false;
    /** A `modLane` block with two more inlets: port 2 `fx` (audio) and port 3 `mod fx`, which it
        hears as part of its input but treats differently inside (Looper: LoopFxGuard.h). The in
        trim, the in meter and bypass take `in` + `fx`, and `mod` + `mod fx`. No latency. */
    bool fxInlets = false;
    /** The output meter shows a 0..1 control value, as a modulator's does (VFX Send, which has no
        outlet; a block whose output 0 is modulation needs no flag). */
    bool modMeter = false;
    /** False for a block whose own on/off param does the job (Metronome's Active): the node
        keeps the common bypass param (saved rigs and indices unchanged) but ignores it, and the
        catalog, so the inspector and Target menus, leave it out. A GraphAction bypass sets
        `bypassParam` instead (inverted: bypass on = it off). */
    bool hasBypass = true;
    const char* bypassParam = "";
    /** The inspector's hover help: what the block does, and where its algorithm comes from.
        Usually left empty here and written in engine/graph/descriptions/ instead (the catalog
        fills them from there); a block may set them itself. */
    const char* description = "";
    const char* sources = "";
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
    bool connected[maxPorts] {};  // a cord feeds the inlet (or a deleted block still sounding, but for a sidechain)
    int numInputs = 0;
    ChannelBuffer* outputs[maxPorts] {};
    int numOutputs = 0;
    DeviceIO* device = nullptr;
};

struct MidiInBatch;

/** Control-rate context for a node's process() call. */
struct ControlPorts
{
    /** The engine-wide tuba analysis for this block. Never null. */
    const AnalysisContext* analysis = &noAnalysis;
    /** The engine's tempo clock for this chunk (PLAN_TEMPO §1.2). Never null. */
    const TempoContext* tempo = &noTempo;
    /** Tempo commands from a block (the Overdub looper's Auto length sets the BPM and starts
        the transport); the Engine applies them to its clock after this chunk. May be null
        (outside the engine). */
    TempoCommandSink* tempoSink = nullptr;
    /** The MIDI input drained for this callback (its first chunk only), for instrument plugins; may
        be null. */
    const MidiInBatch* midi = nullptr;
    /** The block is deleted or replaced and only rings out: it starts nothing new. */
    bool outgoing = false;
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
    /** Non-audio thread, after prepareNode(), at every compile in which a cord of the rig feeds
        input `port`; the block may be playing. For memory only a wired inlet needs (ModLane). */
    virtual void prepareInput (int port) { (void) port; }
    /** The block's current latency. It may change with a parameter (a lookahead choice):
        then it must read the parameter's value, so the compiler (which compensates parallel
        paths with it at each compile) and the bypass dry path agree with the audio path; and
        maxLatencySamples() must return the largest it can be. */
    virtual int latencySamples() const { return 0; }
    virtual int maxLatencySamples() const { return latencySamples(); }
    /** The latency it will have once `values` (one per param) are its params. The compiler
        asks this of a reused node, whose new values the audio thread writes only when the plan
        lands (RenderPlan::paramWrites). A block whose latency follows a param overrides both. */
    virtual int latencySamplesWith (const float* values) const
    {
        (void) values;
        return latencySamples();
    }

    /** After prepare(): true when the file of slot `slot` (its index in info().files) couldn't
        be loaded and the block uses its built-in fallback instead. Any thread. */
    virtual bool isFileMissing (int slot) const noexcept { (void) slot; return false; }
    /** After prepare(): what is wrong with a slot that still plays ("" = nothing): files of a
        folder left out or unreadable. Any thread. */
    virtual std::string fileWarning (int slot) const { (void) slot; return {}; }
    /** After prepare(): which of a folder's samples plays now ("kick7.wav"); "" = not a folder.
        Any thread. */
    virtual std::string currentFile (int slot) const { (void) slot; return {}; }

    /** Dynamics blocks: the largest gain reduction (dB, >= 0) since the last call, for the
        UI's GR meter (one reader); -2 = no audio block since the last call (hold the last
        reading); -1 = not a dynamics block. */
    virtual float takeGainReductionDb() noexcept { return -1.0f; }
    /** The reduction a full GR meter shows (dB): 24 dB, or a Gate's range. */
    virtual float gainReductionMeterRangeDb() const noexcept { return 24.0f; }

    /** A block that analyses a sound of its own (a wired Pitch Tracker): what it hears, for its
        box. False: it shows the engine's analysis. Any thread. */
    virtual bool readAnalysis (AnalysisContext& shown, unsigned& onsets) const noexcept
    {
        (void) shown;
        (void) onsets;
        return false;
    }

    /** The Plugin block only. Its plugin's settings, before prepareNode(); the link to its plugin;
        and, when the rig starts fresh, the link of the block it replaces, so the plugin needn't
        load again (before prepareNode() too). */
    virtual void setPluginState (const std::string& state) { (void) state; }
    virtual std::shared_ptr<PluginSlot> getPlugin() const { return nullptr; }
    virtual void adoptPlugin (std::shared_ptr<PluginSlot> plugin) { (void) plugin; }
    /** The Plugin block only, at every compile (before prepareNode() the first time): its node's
        `plugin_controls` (PluginControls.h). */
    virtual void setPluginControls (const std::string& controls) { (void) controls; }

    /** The Script block only: its source, right after it is made. Its params follow from it (they start
        at their defaults), so this comes before any of them is set. */
    virtual void setScript (const std::string& source) { (void) source; }
    virtual std::string getScript() const { return {}; }
    /** ... and why it doesn't run as it should ("" = it does). Any thread but the audio thread. */
    virtual std::string scriptProblem() const { return {}; }

    /** False for a param that does nothing now (a Plugin's control without a parameter): no Target
        finds it. Any thread but audio. */
    virtual bool isParamUsed (int index) const { (void) index; return true; }
    /** What to call a param: its spec's name, or that of the plugin's parameter behind it. */
    virtual std::string paramName (int index) const { return specs[static_cast<std::size_t> (index)].name; }

    //==============================================================================
    /** Called once after construction (by the registry): builds the parameter table. */
    void initialise();

    /** Every file slot of `info`, with the path `given` names for it, else the slot's default. */
    static FileValues normaliseFiles (const BlockInfo& info, const FileValues& given);

    /** Engine side, non-audio thread, before prepareNode(): the block's files (normalised).
        A node's files never change after that: the compiler makes a new instance instead. */
    void setFiles (const FileValues& given) { files = normaliseFiles (cachedInfo, given); }
    const FileValues& getFiles() const noexcept { return files; }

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
        totalCostNs.store (totalCostNs.load (std::memory_order_relaxed) + nanoseconds, std::memory_order_relaxed);  // one writer
    }
    /** All the time it has taken since it was made, in nanoseconds (tubarig-render --bench). */
    double getTotalCostNs() const noexcept { return totalCostNs.load (std::memory_order_relaxed); }

    MeterSlot& getInputMeter() noexcept { return inMeter; }
    MeterSlot& getOutputMeter() noexcept { return outMeter; }

    const BlockInfo& getInfo() const noexcept { return cachedInfo; }
    double getSampleRate() const noexcept { return sampleRate; }

protected:
    /** Number of block-specific params (the common ones follow). */
    int numBlockParams() const noexcept { return getNumParams() - numCommonParams; }

    /** The path for a file slot (its default until setFiles()). */
    std::string filePath (const char* slotId) const;

    /** Fully bypassed with any tail over: process() isn't being called. Audio thread only. */
    bool isIdle() const noexcept { return idle; }

private:
    BlockInfo cachedInfo;
    std::vector<ParamSpec> specs;
    std::unique_ptr<ParamState[]> params;
    FileValues files;

    double sampleRate = 48000.0;
    LinearSmoother trimInGain, trimOutGain, bypassMix;
    std::vector<float> bypassGains;  // shaped bypass amount per sample, this block
    bool idle = false;               // fully bypassed and not running process()
    int bypassSilent = 0, silenceHold = 1;  // ring-out bypass: samples of silent tail so far
    int quietFade = 1;                      // ...then the last of the tail fades over this
    ChannelBuffer dryBuffer;  // input copy, for bypass (delayed by latencySamples())
    std::vector<float> dryMod;  // modLane: the mod input's copy, for bypass
    std::vector<float> dryDelay[maxPortChannels];
    int dryDelayPos = 0;
    MeterSlot inMeter, outMeter;
    int pitchInlet = -1;             // the input port that carries a pitch, or -1
    AnalysisContext wiredAnalysis;  // the engine's analysis with the wired pitch; pitchHz is the last note
    std::atomic<float> costNs { 0.0f };
    std::atomic<double> totalCostNs { 0.0 };
};

using EffectNodePtr = std::shared_ptr<EffectNode>;

} // namespace tubarig
