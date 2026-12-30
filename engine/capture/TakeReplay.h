// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/capture/BlockLevels.h"
#include "engine/capture/TakeFormat.h"
#include "engine/visuals/VisualPlayer.h"

#include <cstdint>
#include <string>
#include <vector>

/** Offline replay of a take (PLAN_CAPTURE §3, 12b): a fresh Engine, prepared as the take's was,
    starts from the take's fresh start and is fed every callback as recorded (its size, the
    dry inputs, the pad, the MIDI, the UI's tempo commands, Link's clock changes, and the rig
    change of every graph action the bindings fire, at the callback it landed on). With the
    take's own rig and bindings it reproduces the heard output bit for bit: the null test. */
namespace tubarig::capture
{

struct ReplayOptions
{
    std::string rigJson, bindingsJson;  // "" = the take's own
    std::string presetDirectory;        // where a preset graph action's file is ("" = none)
    bool keepOutput = true;             // fill ReplayResult::heard
    bool keepSends = false;             // fill ReplayResult::sends
    std::string visualsJson;            // a Visuals canvas: fill ReplayResult::frames ("" = none)
    bool measureBlocks = false;         // fill ReplayResult::blocks, over measureFrom..measureTo
    double measureFrom = 0.0, measureTo = -1.0;  // seconds (-1: the end)
    bool verbose = false;               // print what it replays and where it diverges (stderr)
};

struct ReplayResult
{
    std::string error;  // it couldn't replay at all
    TakeInfo info;
    double sampleRate = 0.0;
    std::uint64_t callbacks = 0, samples = 0;
    std::vector<std::vector<float>> heard;  // [heard channel][frame], the take's heard channels

    /** The VFX Sends' values after each callback (PLAN_VFX §4), with keepSends. */
    struct Send
    {
        double seconds = 0.0;
        std::string node;  // its id
        float value = 0.0f;
    };
    std::vector<Send> sends;

    /** What the visuals would have sent the LED bell (PLAN_VFX §3), with visualsJson. */
    struct Frame
    {
        double seconds = 0.0;
        BellFrame bell;
    };
    std::vector<Frame> frames;

    /** Each block's levels, with measureBlocks. */
    std::vector<BlockLevels> blocks;

    /** The take's checksums (and heard.wav, if recorded) against the replay. */
    bool compared = false;                // a checksum per callback was there to compare
    long firstDivergent = -1;             // the first callback whose output hash differs (-1: none)
    double divergentSeconds = 0.0;        // where it starts
    long firstBeatDivergent = -1;         // the first callback whose clock ended elsewhere
    long firstFiredDivergent = -1;        // the first callback whose graph-action count differs
    std::uint64_t callbacksDiverged = 0;  // how many callbacks' hashes differ
    bool heardCompared = false;           // heard.wav compared sample by sample
    std::uint64_t samplesDiffering = 0;   // in heard.wav
    float maxDifference = 0.0f;           // largest |replay - heard.wav|
    bool nulls = false;                   // compared, and identical bit for bit

    int graphLandings = 0;  // recorded rig changes from graph actions replayed
    int graphMissing = 0;   // recorded landings whose action the replay never fired
    /** Why it may not null even when the engine is deterministic: manual edits during the take,
        damage, a different build or rig, a take started warm (before 12b). */
    std::vector<std::string> warnings;
    bool exactExpected = false;  // no warnings: a mismatch is a bug (PROGRESS: a determinism leak)
};

ReplayResult replayTake (const std::string& folder, const ReplayOptions& options = {});

/** A one-paragraph report of a replay, for the CLI and test failures. */
std::string describeReplay (const ReplayResult& result);

} // namespace tubarig::capture
