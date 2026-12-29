// SPDX-License-Identifier: GPL-2.0-or-later
// What a Delay reports (the DelayState binding block).
#pragma once

namespace tubarig
{

/** A block that is a delay (every Delay variant). */
class DelaySource
{
public:
    virtual ~DelaySource() = default;
    /** The peak level (linear gain) of what is in the feedback loop after the last audio block:
        everything that went in over the last echo time, new sound and returning echoes, so a note
        counts before its first echo and in the gaps between echoes. 0 when the loop is empty,
        killed, or the block has stopped (bypassed, its tail over). Audio thread only. */
    virtual float getLoopLevel() const noexcept = 0;
};

} // namespace tubarig
