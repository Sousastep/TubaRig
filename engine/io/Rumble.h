// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/io/SpscQueue.h"

#include <cstdint>

namespace tubarig
{

/** A rumble for the gamepad (PLAN_APPENDIX §A12): sent by the Rumble binding block on the
    audio thread, played by the gamepad poll thread (the only thread that calls SDL).
    Trivially copyable, so it fits an SpscQueue. */
struct RumbleRequest
{
    float low = 0.0f;   // low-frequency (left, heavy) motor, 0..1
    float high = 0.0f;  // high-frequency (right, light) motor, 0..1
    std::uint32_t durationMs = 0;
    bool allPads = false;  // false: the active gamepad only
};

/** Audio thread (producer) -> gamepad poll thread (consumer). A full queue drops requests. */
using RumbleQueue = SpscQueue<RumbleRequest, 64>;

} // namespace tubarig
