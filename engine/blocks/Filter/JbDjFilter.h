// SPDX-License-Identifier: GPL-2.0-or-later
// DJ Filter, variant JB: a port of jb.filtersweepstereo.rnbopat (Max/RNBO, the human's own
// work), after the spec in JB_filtersweep_port/TUBARIG_PORT_SPEC.md, with the human's changes
// (2026-12-10): resonance is 0 % Butterworth .. 50 % the patch's svf~ exactly .. 100 % more
// (log-Q), and Bass suck takes the low-pass back to Butterworth.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/Svf.h"

#include <array>

namespace tubarig
{

/** DJ Filter JB: one bipolar knob. Left (-) a 12 dB/oct low-pass falls from ~5.2 kHz to
    20 Hz, right (+) a 12 dB/oct high-pass rises from 20 Hz to ~5.2 kHz (both on the patch's
    MIDI curve, 15.49..111.82 with exponent 1.069). The middle +/-2 % is the dry signal
    bit for bit; from there to +/-20 % the filter fades in on a complementary C3 smoothstep
    (flat passband; the patch's equal-power fade bumped it +3 dB). Only the branch in use runs:
    the other is reset, so nothing stale leaks across the centre.

    Resonance builds as you sweep (the patch: svf~ resonance 0.10 at the centre, 0.34 at full
    low-pass, 0.50 at full high-pass). The patch's Q at a position is Q_p = 1 / q with
    RNBO svf~'s q = clip (((1 - res) x 1.2)^2, 0.001, 0.99); the Resonance param u (0..1)
    gives Q = 0.7071 x (Q_p / 0.7071)^(2u): 0 % Butterworth, 50 % the patch, 100 % its square,
    capped at Q 7.07. Bass suck (low-pass only) scales that exponent by 1 - the shared roll-off
    (400 -> 100 Hz), so full suck at a low cutoff is Butterworth.

    The `sweep` mod inlet adds mod_depth x mod to the sweep at audio rate; the knob glides
    through a 20 ms one-pole. */
class JbDjFilterBlock final : public EffectNode
{
public:
    enum Param { sweep, resonance, modDepth, bassSuck };

    static constexpr double deadZone = 0.02;
    static constexpr double fadeEnd = 0.20;
    static constexpr double midiMin = 15.49, midiMax = 111.82, curveExp = 1.069;
    static constexpr double butterworthQ = 0.70710678118654752440;
    static constexpr double maxQ = 7.0710678118654752440;

    /** Cutoffs for a sweep position in -1..1 (low-pass left, high-pass right). */
    static double lowpassHz (double s) noexcept;
    static double highpassHz (double s) noexcept;
    /** RNBO svf~'s Q for its 0..1 resonance input. */
    static double svfQ (double res) noexcept;
    /** The patch's Q at a sweep position (its resonance curves, no bass suck). */
    static double patchQ (double s) noexcept;
    /** The Q used: Butterworth x (patch / Butterworth)^(2 res (1 - suckShare)), capped. */
    static double effectiveQ (double s, double res, double suckShare) noexcept;
    /** Wet share of the filter at a sweep position: 0 in the dead zone, 1 from fadeEnd. */
    static double wetGain (double s) noexcept;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    struct Channel
    {
        SvfState lp, hp;
    };

    double sr = 48000.0, sweepPos = 0.0, sweepCoeff = 0.0;
    bool lpActive = false, hpActive = false;
    std::array<Channel, maxPortChannels> channels {};
    LinearSmoother resSmooth, modSmooth, suckSmooth;
};

} // namespace tubarig
