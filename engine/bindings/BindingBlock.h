// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/DelaySource.h"
#include "engine/core/Gate.h"
#include "engine/core/Looper.h"
#include "engine/core/Analysis.h"
#include "engine/core/EffectNode.h"
#include "engine/core/Tempo.h"
#include "engine/io/ControllerState.h"
#include "engine/io/Midi.h"
#include "engine/io/Osc.h"
#include "engine/io/Rumble.h"
#include "engine/io/SpscQueue.h"

#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace tubarig
{

struct VisualTick;

/** Binding port types (PLAN_APPENDIX §A3). `look`: every parameter of the LED bell at once, on the
    Visuals canvas only (PLAN_VFX §5); the signal's x says which BellState (VisualTick::looks). */
enum class PortType { value, gate, trigger, index, vec2, look };

const char* toString (PortType t) noexcept;

/** True if a wire may carry `from` into an input of type `to`: the same type, or one of
    the implicit coercions Gate->Value, Value->Gate, Trigger->Gate, Index->Value. */
bool canConnect (PortType from, PortType to) noexcept;

/** One port's value for one tick. Every type fits: Value = x, Gate/Trigger = x (0 or 1),
    Index = x (a whole number), Vec2 = (x, y). Gate reads are x > 0.5, so the coercions are free. */
struct Signal
{
    float x = 0.0f, y = 0.0f;

    bool on() const noexcept { return x > 0.5f; }
    int index() const noexcept { return static_cast<int> (x + (x >= 0.0f ? 0.5f : -0.5f)); }
};

struct BindingPort
{
    const char* name;
    PortType type;
};

/** One setting a block reads in configure(), for the Binding editor's settings panel. */
struct SettingSpec
{
    enum class Kind { choice, number, node, param, arg, text, midiIn, midiOut, toVisuals,
                      row, slot, button, hidden };
    // midiIn/Out: a device menu (stores `device` and `device_id`); toVisuals: the name of a To Visuals block.
    // row: "<mode> <value>", choices = the modes (engine/visuals/DrawRow.h); slot: a line of the Scenes table: a name,
    // and `<key>_looks`, `<key>_lock` (hidden: settings without a line of their own, last in the list); button: presses
    // the block, stores nothing
    const char* key;
    Kind kind;
    const char* choices = "";  // choice: "a|b|c" (first = default, unless defText names one); node: the block type its menu lists ("" = all)
    float def = 0.0f;          // number
    const char* defText = "";  // text, node, param, arg, row, hidden; choice: the default if not the first
    bool inLabel = false;      // shown on the box after the type ("Button a")
    int unlessWired = -1;      // inLabel: not shown while this inlet, which replaces the setting, has a wire

    /** A choice setting's default: defText if given, else the first choice. */
    std::string defaultChoice() const
    {
        if (defText != nullptr && *defText != 0)
            return defText;
        const std::string all (choices);
        return all.substr (0, all.find ('|'));
    }
};

struct BindingBlockInfo
{
    const char* type;
    std::vector<BindingPort> inputs, outputs;
    std::vector<SettingSpec> settings;
    const char* description = "";  // one line, for the palette and the settings panel
    const char* group = "";        // palette section (every block names one: Gamepad, Shape, Logic, Rig, Tempo, Utility)
};

/** A request from the audio thread to change the Rig (PLAN.md §3): applied on the main
    thread to the RigModel, then recompiled. Trivially copyable, so it fits an SpscQueue. */
struct GraphAction
{
    enum class Kind : std::uint8_t { bypass, variant, preset };
    Kind kind = Kind::bypass;
    std::array<char, 32> node {};  // block id in the Rig ("" for preset)
    std::array<char, 64> arg {};   // bypass: on/off/toggle; variant: next/prev/<name>; preset: <name>
    std::uint32_t seq = 0;         // set by GraphActionQueue::push: the nth action the bindings fired (from 1)
};

/** Graph actions, audio thread (the bindings) -> main thread. Every push is numbered (a take
    records which action a rig change came from, PLAN_CAPTURE §2), dropped ones included. */
class GraphActionQueue
{
public:
    /** Audio thread. Returns false (dropped, but numbered) when full. */
    bool push (GraphAction action) noexcept
    {
        action.seq = ++fired;
        return queue.push (action);
    }
    bool pop (GraphAction& action) noexcept { return queue.pop (action); }
    bool isEmpty() const noexcept { return queue.isEmpty(); }
    /** Audio thread: actions pushed so far (the last seq). */
    std::uint32_t getFired() const noexcept { return fired; }

private:
    SpscQueue<GraphAction, 256> queue;
    std::uint32_t fired = 0;  // audio thread
};

/** How several Parameter Targets writing the same parameter in one tick combine. */
enum class Combine { last, add, multiply, max, min, priority };

/** Settings that don't fit the numbers of a BlockConfig, read once by configure() (visuals blocks). */
struct BlockData
{
    virtual ~BlockData() = default;
};

/** What a block needs, resolved on the compiling thread and fixed for one program. */
struct BlockConfig
{
    std::array<float, 32> num {};
    int slot = -1;              // Parameter Target: index into the program's parameter slots (-1 = unresolved: no-op)
    bool bipolar = false;       // Parameter Target: a -1..1 input into a parameter centred on 0 (normalized reads -1..1)
    unsigned connected = 0;     // bit per input that has a wire
    GraphAction action;         // Graph Action: the request to send
    const LooperSource* looper = nullptr;  // LooperState: the Looper it reads (null = unresolved)
    const DelaySource* delay = nullptr;    // DelayState: the Delay it reads (null = unresolved)
    const GateSource* gate = nullptr;      // GateState: the Noise Gate it reads (null = unresolved)
    int device = -1;            // MIDI blocks: the device slot (MidiInputState::anyDevice = any; -1 = not open: idle)
    std::uint32_t owner = 0;    // midiOwner (block id): tags what a sink sends
    int source = -1;            // Visuals: the snapshot slot a From Rig / From Bindings block reads (-1 = unresolved)
    int look = -1;              // Visuals: the BellState this block writes (blocks with a `look` outlet)
    std::uint32_t looks = 0;    // Visuals, Divisions: the Looks it is wired to, a bit per BellState (0 = none directly)
    std::shared_ptr<const BlockData> data;  // Visuals only: freed off the audio thread
    std::uint32_t sourceKey = 0;  // Visuals: which source `source` is, so a block knows when it changed
    std::uint64_t seed = 0;     // Visuals: the file's seed mixed with the block's id, for blocks that draw at random
    std::array<char, 64> text {};   // OSC Send: the address
    std::array<char, 48> text2 {};  // OSC Send: the host
};

/** A block's settings as given in the model: strings, numbers parsed on demand. */
struct BindingSettings
{
    std::map<std::string, std::string> values;

    float num (const std::string& key, float fallback) const;
    std::string str (const std::string& key, const std::string& fallback) const;
};

/** One parameter that Targets write this tick (combine state lives here). */
struct ParamSlot
{
    EffectNode* node = nullptr;
    int param = -1;
    bool written = false;
    float value = 0.0f, priority = 0.0f;
};

/** What the Engine hands a bindings tick besides the pad (PLAN_TEMPO §1.1, 8c). The defaults
    are "no engine": noTempo (120 BPM, held at beat 0), no analysis, nowhere to send
    tempo commands. */
struct BindingEnvironment
{
    const TempoContext* tempo = &noTempo;         // the clock over this device block (before the bindings' commands)
    const AnalysisContext* analysis = &noAnalysis;  // the previous device block's analysis (onset: any in that block)
    TempoCommandSink* tempoSink = nullptr;        // Tap Tempo / Transport commands; applied before this block's audio
    double time = 0.0;                            // seconds since prepare(), at sample 0 of this tick
    int samples = 0;                              // samples this tick covers (0 = unknown)
    RumbleQueue* rumble = nullptr;                // Rumble requests for the gamepad thread (null = dropped)
    const MidiInputState* midi = nullptr;         // MIDI input devices (null = none: MIDI blocks read idle)
    MidiOutQueue* midiOut = nullptr;              // MIDI output requests for the sender thread (null = dropped)
    OscOutQueue* osc = nullptr;                   // OSC messages for the sender thread (null = dropped)
    const VisualTick* visuals = nullptr;          // the Visuals canvas (PLAN_VFX §3); null = the Bindings canvas
    bool live = true;                             // false: the engine isn't running, so what blocks read of it means nothing (Visuals)
};

/** What a tick sees. Audio thread. */
struct TickContext
{
    const ControllerState& pad;
    float dt;  // seconds this tick covers
    ParamSlot* slots;
    GraphActionQueue* actions;
    const TempoContext& tempo;
    const AnalysisContext& analysis;
    TempoCommandSink* tempoSink;
    double time;  // seconds since prepare(), at sample 0 of this tick
    int samples;  // samples this tick covers
    RumbleQueue* rumble = nullptr;  // Rumble requests for the gamepad thread (null = dropped)
    const MidiInputState* midi = nullptr;  // MIDI input devices (null = none)
    MidiOutQueue* midiOut = nullptr;       // MIDI output requests (null = dropped)
    OscOutQueue* osc = nullptr;            // OSC messages (null = dropped)
    const VisualTick* visuals = nullptr;   // the Visuals canvas's own inputs and outputs (null on the Bindings canvas)
    bool live = true;                      // false: no engine to read (Visuals with the audio stopped)

    void write (int slot, float value, Combine mode, float priority) const noexcept;

    /** Queues a tempo command for sample 0 of this block (dropped if there is no sink). */
    void sendTempo (TempoCommand command) const noexcept
    {
        if (tempoSink != nullptr)
            tempoSink->push (command);
    }

    /** Queues a rumble for the gamepad thread (dropped if there is no queue or it is full). */
    void sendRumble (const RumbleRequest& request) const noexcept
    {
        if (rumble != nullptr)
            rumble->push (request);
    }

    /** Queues a MIDI message for the sender thread (dropped if there is no queue or it is full). */
    void sendMidi (const MidiOutRequest& request) const noexcept
    {
        if (midiOut != nullptr)
            midiOut->push (request);
    }

    /** Queues an OSC message for the sender thread (dropped if there is no queue or it is full). */
    void sendOsc (const OscOutRequest& request) const noexcept
    {
        if (osc != nullptr)
            osc->push (request);
    }
};

/** A binding block (PLAN.md §4.2, §A3). One instance per block id: successive programs share
    it while the id and type are unchanged, so its state (latches, menus, smoothing) survives
    recompiles. Only the audio thread calls tick() and touches state; configure() is const and
    runs on the compiling thread. */
class BindingBlock
{
public:
    virtual ~BindingBlock() = default;

    virtual const BindingBlockInfo& info() const = 0;

    /** Compiling thread: settings -> config. Returns an error message ("" = ok). Resolving
        a Parameter Target's node and parameter is the compiler's job (it fills `slot`). */
    virtual std::string configure (const BindingSettings& settings, BlockConfig& config) const = 0;

    /** Audio thread. Writes every output, every tick (Triggers are 0 unless they fire). */
    virtual void tick (const BlockConfig& config, const Signal* const* in, Signal* out, const TickContext& ctx) noexcept = 0;

    /** The thread that ticks it: the block's button in the settings panel (Scenes: Draw again). */
    virtual void press() noexcept {}
};

using BindingBlockPtr = std::shared_ptr<BindingBlock>;

/** Every binding block type. */
class BindingRegistry
{
public:
    struct Entry
    {
        const char* type;
        std::function<BindingBlockPtr()> create;
    };

    static const std::vector<Entry>& entries();
    static BindingBlockPtr create (const std::string& type);
};

/** Fills a fixed char array from a string (truncating). */
template <std::size_t N>
void copyText (std::array<char, N>& to, const std::string& from) noexcept
{
    to.fill (0);
    std::memcpy (to.data(), from.data(), std::min (from.size(), N - 1));
}

} // namespace tubarig
