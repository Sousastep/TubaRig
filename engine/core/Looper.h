// SPDX-License-Identifier: GPL-2.0-or-later
// What every Looper variant reports (the canvas readout, the LooperState binding block).
#pragma once

#include <cstdint>

namespace tubarig
{

/** A looper's state. The numbers are the LooperState binding block's `state` outlet. */
enum class LooperState : std::uint8_t
{
    stopped = 0,
    armed = 1,        // Overdub: a press waits for its quantize line (record, or play from stopped)
    recording = 2,
    playing = 3,
    overdubbing = 4,  // Overdub
    stopping = 5      // Dual-head: the sounding passes finish
};

/** Read at 60 Hz by the canvas and once per device block by the bindings; written once per
    audio block (relaxed atomics in the block). Progress values are in loop lengths: 0..1 is
    the main phrase, 1..2 the tail a Dual-head looper captures after it. */
struct LooperStatus
{
    LooperState state = LooperState::stopped;
    int activeBars = 8;           // Dual-head: the length; Overdub: the loop's bars (0 until known)
    float recordProgress = 0.0f;
    float headAProgress = 0.0f;   // Dual-head heads; Overdub: its one head in headA
    float headBProgress = 0.0f;
    bool headAActive = false;
    bool headBActive = false;
    float position = 0.0f;        // where the loop is, 0..1 (0 while stopped)
    std::uint32_t loopStarts = 0; // counts every loop start (a record start or a new pass)
    std::uint32_t finishes = 0;   // counts every stop that finished by itself: stopping -> stopped (never a clear)
    bool hasLoop = false;         // Overdub: a loop is recorded (playing or stopped)
    bool canUndo = false, canRedo = false;
};

/** A block that is a looper (both Looper variants). */
class LooperSource
{
public:
    virtual ~LooperSource() = default;
    /** Lock-free (relaxed atomics), any thread. */
    virtual LooperStatus getLooperStatus() const noexcept = 0;
};

} // namespace tubarig
