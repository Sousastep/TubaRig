// SPDX-License-Identifier: GPL-2.0-or-later
// What the visuals know of the engine (PLAN_VFX §3): fixed-size snapshots, audio thread ->
// visuals thread, through a lock-free queue. Queue full: dropped, the audio thread never waits.
#pragma once

#include "engine/core/Analysis.h"
#include "engine/io/SpscQueue.h"

#include <array>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace tubarig
{

/** One thing in the engine that the Visuals canvas reads. */
struct VisualSourceRef
{
    enum class Kind { rigSend, binding, looper, gate };
    Kind kind = Kind::rigSend;
    std::string id;        // a Rig block id; binding: the To Visuals block's `name`
    std::string nodeType;  // Rig blocks: if the id is gone, the first live block of this type ("" = none)

    bool operator== (const VisualSourceRef&) const = default;
};

/** A source's state. Events are counted, not sampled, so none is missed between two frames. */
struct VisualSlot
{
    float a = 0.0f;       // rigSend, binding: the value; looper: its state (LooperState); gate: how closed
    float b = 0.0f;       // binding: its gate; looper: its position
    std::uint32_t c = 0;  // binding: how often the gate went on; looper: loop starts
    std::uint32_t d = 0;  // binding: triggers so far; looper: finishes
};

/** The engine after sample `sample` - 1. Taken wherever `sample` is a multiple of `every`, so a
    1024-sample buffer still moves smoothly, and the block size doesn't change what is seen. */
struct VisualSnapshot
{
    static constexpr int maxSources = 32;
    static constexpr int every = 128;

    std::uint64_t sample = 0;     // the tempo clock's sample count
    double sampleRate = 48000.0;
    int callback = 0;             // samples in the device callback it came from
    int ahead = 0;                // how many samples the engine runs ahead of the device (in-app replay)
    std::uint32_t epoch = 0;      // fresh starts so far (Engine::restartFresh): a new one restarts the show
    std::uint32_t layout = 0;     // which source list `slots` follows (Engine::setVisualSources)

    // The tempo clock at `sample`
    double beat = 0.0, bpm = 120.0, beatsPerBar = 4.0, swing = 0.0;
    std::uint64_t generation = 0;
    bool playing = true, linkActive = false;

    AnalysisContext analysis;     // its `onset` means nothing here: see onsets
    std::uint32_t onsets = 0;     // note attacks so far

    std::array<VisualSlot, maxSources> slots {};
};
static_assert (std::is_trivially_copyable_v<VisualSnapshot>);

/** Over a second of snapshots at 48 kHz. */
using VisualQueue = SpscQueue<VisualSnapshot, 512>;

} // namespace tubarig
