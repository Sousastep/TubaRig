// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingProgram.h"
#include "engine/core/Gate.h"
#include "engine/core/Looper.h"
#include "engine/graph/RigModel.h"
#include "engine/visuals/VisualBlocks.h"

#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace tubarig
{

/** A Looper or Noise Gate as the last snapshot has it, for the shared Looper State and Gate State. */
struct SnapshotLooper final : LooperSource
{
    LooperStatus status;
    LooperStatus getLooperStatus() const noexcept override { return status; }
};
struct SnapshotGate final : GateSource
{
    float closed = 1.0f;
    float getGateClosed() const noexcept override { return closed; }
};

/** A compiled Visuals canvas. Built on the main thread, then only the visuals thread touches it. */
struct VisualProgram
{
    std::unique_ptr<BindingProgram> blocks;
    std::vector<VisualSourceRef> sources;    // what the engine is to send, by slot
    std::uint32_t layout = 0;                // the engine's number for that list (Engine::setVisualSources)
    std::vector<VisualLook> looks;
    BellMask mask = BellMask::angle;         // of the last frame
    std::deque<SnapshotLooper> loopers;      // by slot; deques: the blocks point into them
    std::deque<SnapshotGate> gates;
    std::string usbSerial;                   // the LED Bell's: which Teensy ("" = the first one)

    // To build it again with fresh blocks (a take starts)
    BindingDescription description;
    std::uint64_t seed = 1;

    /** Visuals thread: a block's button. */
    void press (const std::string& id) noexcept;
};

namespace visuals
{
struct Compiled
{
    std::unique_ptr<VisualProgram> program;  // null on error, and for an empty canvas
    std::string error;
};
/** state: block instances kept from compile to compile, so an edit doesn't restart the show. */
Compiled compile (const BindingDescription& description, std::uint64_t seed, BindingCompiler::State& state);

/** The names of the To Visuals blocks, for From Bindings' menu. */
std::vector<std::string> toVisualsNames (const BindingModel& bindings);

/** ToVisuals for FromBindings and the other way round: they meet by `name`. "" for other types. */
std::string pairedType (const std::string& type);
/** The blocks (ids) of this type with this `name`, on either canvas. */
std::vector<std::string> blocksNamed (const BindingModel& model, const std::string& type, const std::string& name);

/** The From Rig blocks (ids) that read this Rig block: by its id, or, if the block theirs names is
    gone, the rig's first VFX Send (the engine then takes the first in processing order). */
std::vector<std::string> fromRigReading (const VisualModel& visuals, const RigModel& rig, const std::string& node);

/** The blocks (ids) that read a Rig block or a To Visuals block that isn't there. As the engine
    finds them: a Rig block by its id, else the first of its type. */
std::vector<std::string> unresolved (const VisualModel& visuals, const RigModel& rig, const BindingModel& bindings);
} // namespace visuals

} // namespace tubarig
