// SPDX-License-Identifier: GPL-2.0-or-later
// What a VFX Send reports (PLAN_VFX §4): a signal the visuals follow.
#pragma once

namespace tubarig
{

/** A block that sends a signal to the visuals (VFX Send). */
class VisualSource
{
public:
    virtual ~VisualSource() = default;
    /** Its value at the last sample processed, 0..1. Lock-free (relaxed atomic), any thread. */
    virtual float getVisualValue() const noexcept = 0;
    /** Its values over the last chunk processed, one per sample. Audio thread, after that chunk. */
    virtual const float* getVisualBlock() const noexcept = 0;
};

} // namespace tubarig
