// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingModel.h"
#include "engine/core/Realtime.h"

#include <atomic>
#include <cstdint>

namespace tubarig
{

struct RenderPlan;

/** Compiled bindings, published with the RenderPlan they were resolved against in one
    EngineSnapshot (PLAN.md §3). Every buffer is preallocated. */
class BindingProgram
{
public:
    struct Step
    {
        BindingBlockPtr block;  // shared with the next program while id and type stay
        BlockConfig config;
        int firstInput = 0, firstOutput = 0;
    };

    /** Audio thread, once per device block, before the RenderPlan runs: evaluates every
        block in order, then writes the combined parameter values. */
    void tick (const ControllerState& pad, float dt, GraphActionQueue* actions, const BindingEnvironment& env = {}) noexcept TUBARIG_NONBLOCKING;

    std::vector<Step> steps;
    std::vector<std::string> ids;         // parallel to steps
    std::vector<Signal> outputs;          // every output port, by step
    std::vector<const Signal*> inputs;    // every input port: an output, or &unwired
    std::vector<ParamSlot> slots;         // parameters written by Targets
    Signal unwired;                       // what an unconnected input reads (0)

    /** Live values for the editor's number boxes: each block's outputs (input 0 for sinks),
        x and y, written at the end of every tick. */
    std::unique_ptr<std::atomic<float>[]> monitor;
    std::vector<int> monitorFirst, monitorCount;  // per step, in signals
    /** Per monitored signal: how many times it went on (rising edges, a Trigger's every
        firing), so the editor can show a pulse shorter than a UI frame (held 100 ms there). */
    std::unique_ptr<std::atomic<std::uint32_t>[]> monitorEdges;
    std::vector<std::uint8_t> monitorWasOn;  // audio thread only

    /** Copies of the two above, by block id. Any thread, while the program lives. */
    std::map<std::string, std::vector<Signal>> getValues() const;
    std::map<std::string, std::vector<std::uint32_t>> getEdges() const;

    /** Last tick's value of a block's output (tests, the Perform view later). Main thread
        reads are racy but harmless for display. */
    Signal getOutput (const std::string& id, int port) const;
};

/** Compiles a BindingDescription against a RenderPlan. Compiling thread (never audio). */
class BindingCompiler
{
public:
    /** Instances by block id, carried from compile to compile (state survives). */
    struct State
    {
        std::map<std::string, std::pair<std::string, BindingBlockPtr>> blocks;  // id -> (type, instance)
    };

    struct Result
    {
        std::unique_ptr<BindingProgram> program;  // null on error
        std::string error;
        std::string warnings;           // unresolved targets, one per line
        std::vector<std::string> unresolved;  // ids of Targets that compile to no-ops
    };

    /** io: the MIDI devices open now (null = none: MIDI blocks naming a device are unresolved;
        "any" input still resolves). */
    static Result compile (const BindingDescription& bindings, State& state, const RenderPlan& plan, const IoDirectory* io = nullptr);

    /** What differs between the canvases that hold binding blocks (Bindings, Visuals). */
    struct Hooks
    {
        const char* what = "bindings";  // starts every error
        std::function<BindingBlockPtr (const std::string& type)> create;
        /** After a block is configured: fills what its config refers to (a parameter, a Looper, a
            snapshot slot), and notes in the result what it can't find. bipolarIn: its input 0 is -1..1. */
        std::function<void (BindingProgram::Step& step, const BindingDescription::Block& block, bool bipolarIn, Result& result, BindingProgram& program)> resolve;
    };
    /** The part they share: instances, wires, port types, order. */
    static Result compileWith (const BindingDescription& description, State& state, const Hooks& hooks);
};

} // namespace tubarig
