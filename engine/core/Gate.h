// SPDX-License-Identifier: GPL-2.0-or-later
// What a gate block reports (the GateState binding block).
#pragma once

namespace tubarig
{

/** A block that is a gate (Noise Gate). */
class GateSource
{
public:
    virtual ~GateSource() = default;
    /** How closed it is after its last audio block: exactly 0 fully open, exactly 1 fully closed,
        between while its attack or release runs. Bypassed, it lets everything through: 0.
        Lock-free (relaxed atomics), any thread. */
    virtual float getGateClosed() const noexcept = 0;
};

} // namespace tubarig
