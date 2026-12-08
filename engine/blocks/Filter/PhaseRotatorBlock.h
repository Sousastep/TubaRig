// SPDX-License-Identifier: GPL-2.0-or-later
// Phase Rotator: a port of phaserotate_gendsp.txt (Max gen~, the human's own work), after the
// spec in phase_rotator_port/TUBARIG_PORT_SPEC.md, without its mod inlet, Mod depth and Mix
// (the human's call, 2026-12-08).
#pragma once

#include "engine/core/EffectNode.h"

#include <array>

namespace tubarig
{

/** Phase Rotator: a 2nd-order Cytomic (TPT) SVF allpass. Unity magnitude at every frequency
    and Q; the phase turns from 0 at DC through -180 degrees at Freq to -360 at Nyquist.
    Linear, so it runs at the base rate with no latency.

    - Freq 10 Hz .. 20 kHz (kept under 0.49 x the sample rate: the source's clip to Nyquist made
      tan() overflow there).
    - Q 0.5 .. 20.5, the source's clip (in3, 0, 1) x 20 + 0.5; default 3.7 (in3 = 0.16).
    - The output is the source's lp + hp - r bp, written as x - 2 r v1 (r = 1/Q). */
class PhaseRotatorBlock final : public EffectNode
{
public:
    enum Param { freqHz, q };

    static constexpr double freqMin = 10.0, freqMax = 20000.0;
    static constexpr double qMin = 0.5, qMax = 20.5;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    struct Stage
    {
        double y0 = 0.0, y1 = 0.0;  // ic1eq, ic2eq
    };

    double sr = 48000.0, freqLog = 0.0, qLog = 0.0, coeff = 0.0;
    std::array<Stage, maxPortChannels> channels {};
};

} // namespace tubarig
