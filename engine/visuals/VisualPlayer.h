// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/visuals/VisualProgram.h"

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace tubarig
{

/** One frame for the bell. */
struct BellFrame
{
    BellBytes bytes = blackBell();
    bool on = false;  // false: no LED Bell, or it is switched off (bytes are black)
};

/** Runs a Visuals program frame by frame in stream time (PLAN_VFX §3), without threads, clocks or
    ports: the same snapshots and seed give the same frames, whenever they arrive. Frame k is at
    sample k x rate / framesPerSecond of the engine's clock and sees the snapshots up to there. */
class VisualPlayer
{
public:
    static constexpr double framesPerSecond = 260.0;

    void setProgram (std::unique_ptr<VisualProgram> next);
    const VisualProgram* getProgram() const noexcept { return program.get(); }
    VisualProgram* getProgram() noexcept { return program.get(); }

    /** Called when a fresh start (a take, a replay) arrives: returns the program with fresh blocks. */
    std::function<std::unique_ptr<VisualProgram> (const VisualProgram&)> rebuild;

    void push (const VisualSnapshot& snapshot);

    /** True if every snapshot the next frame sees has arrived (step() may run). */
    bool isReady();
    /** The engine sample of the next frame, and the rate it counts in. After isReady(). */
    double getNextSample() const noexcept { return static_cast<double> (frameSample (frame)); }
    double getSampleRate() const noexcept { return rate; }

    const BellFrame& step();
    /** A frame without the engine (audio stopped): the clock runs on, the Rig's values rest at 0,
        the Bindings' stay as they were. */
    const BellFrame& stepAlone();

private:
    std::int64_t frameSample (std::int64_t k) const noexcept;
    void take (const VisualSnapshot& snapshot);
    void mapSlots();
    const BellFrame& run (bool live, double beat, int samples);

    std::unique_ptr<VisualProgram> program;
    std::vector<std::pair<std::uint32_t, std::vector<VisualSourceRef>>> layouts;  // the last few source lists: snapshots under way may follow an older one

    struct Pending
    {
        VisualSnapshot snapshot;
        bool jump = false;  // it doesn't follow the one before (a fresh start, a new rate, lost ones)
    };
    std::deque<Pending> pending;
    VisualSnapshot newest, now;  // the last pushed; the one the next frame sees
    bool any = false, started = false;
    bool alone = false;           // frames ran without the engine: its next snapshot is a jump

    double rate = 48000.0;
    std::int64_t frame = 0;
    double time = 0.0;            // seconds of frames since the fresh start
    double aloneBeat = 0.0;
    std::uint32_t onsets = 0;

    std::array<VisualSlot, VisualSnapshot::maxSources> slots {};
    std::array<bool, VisualSnapshot::maxSources> present {};

    static constexpr std::size_t maxDelayFrames = 131;  // 500 ms
    std::array<BellFrame, maxDelayFrames> delayed {};
    std::size_t writeAt = 0;
    BellFrame shown;
};

} // namespace tubarig
