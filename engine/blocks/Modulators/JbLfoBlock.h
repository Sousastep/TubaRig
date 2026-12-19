// SPDX-License-Identifier: GPL-2.0-or-later
// LFO JB: a port of the human's SousaFX `JB_LFO` (wave shaper, 180° flip, swing) and `LFO_PLL`
// (tempo-locked phasor with accel/decel and a PLL back onto the grid), RNBO patches, written
// for TubaRig from the human's spec (TUBARIG_PORT_SPEC.md).
#pragma once

#include "engine/blocks/Modulators/LfoOutputStage.h"
#include "engine/core/EffectNode.h"
#include "engine/dsp/Relock.h"
#include "engine/dsp/RnboHelpers.h"
#include "engine/dsp/TempoSync.h"

#include <cstdint>

namespace tubarig
{

/** LFO, variant JB. Always tempo-synced; raw unipolar 0..1 out to a `mod` outlet, no inputs.

    Phase (per sample):
    1. Grid: the beat position, warped by Swing (below), divided by the Subdivision's length.
       At Accel 0 % the phase *is* the grid (a Subdivision change lands on the new grid at
       once, de-clicked).
    2. Accel (-100..+100 %): the cycle shortens toward 84 ms (+100 %) or lengthens toward 8 s
       (-100 %), whatever the tempo (quadratic toward fast, quartic toward slow), through a
       75 ms ramp. The phase runs free meanwhile.
    3. Back at 0 %: the speed ramps back to the tempo's over 75 ms, holds 200 ms, then a
       phase-locked loop pulls the phase back onto the grid: a 2nd-order loop whose damping is
       Re-lock (relock::damping: 0 to 50 % never overshoot, 0 % overdamped, 50 % critically
       damped; 70 % a little overshoot, 90 % rings on and on, 100 % unstable: the swing grows
       until the speed limit and keeps wobbling around the grid). Its correction is limited to 0.5x..2x speed; its natural frequency is half
       the LFO's (0.2..2 Hz). Within 0.002 cycles and 1 % of the tempo's speed it snaps onto
       the grid (de-clicked). A Subdivision change while it is re-locking snaps at once.
       (This replaces LFO_PLL's tan() phase detector and fixed 75 ms loop lag, whose damping
       depended on the LFO's rate.)
    4. Phase (0..360°, 20 ms glide) + 180° Flip (a 1 ms smoothstep3 glide of half a cycle).

    Retrigger (Off | Every | Once) restarts the grid itself on a line of Retrig grid (1/4, 1/2
    or Bar: tempo::RetriggerGrid): the grid is then counted from that line, so a dotted
    Subdivision with Every repeats the same pattern each grid span. On the grid, the phase
    jumps there (de-clicked); re-locking, it snaps; accelerating, the phase restarts and runs
    on. A transport jump puts the grid back on beat 0 (Every: on the line at or before it).

    Swing (0..100 %): a drum-machine swing of time itself. Each Swing subdiv span (1 bar, 1/2,
    1/4 (default), 1/8) is split long-short: its middle moves from 50 % to 50 + 25 x swing %
    of the span (66.7 % = triplet swing, 100 % = 3:1), the first half stretched and the second
    squeezed, so the LFO's cycles inside it swing like swung notes; the span's start stays on
    the grid. (Replaces JB_LFO's |sin| phase warp, whose amount was in LFO cycles, not time.)

    Wave (evalWave()): a triangle whose rise takes R = 0.5 + 0.45 x Shape of the cycle
    (falling saw .. triangle .. rising saw), curved by Pow (exponent 2^(2 x pow): 0.25..4),
    then driven into a clip by Tri-Square (gain 1 / max(0.01, 1 - ts)): triangle .. square,
    where Pow sets the pulse width (93.75 % .. 50 % .. 15.9 %). A closed-form phase offset puts
    the beat (phase 0) on the rising edge at level k: 2/3 for Shape <= 0, rising to 1 (the peak)
    as Shape goes to +100 %, for every Shape / Tri-Square / Pow.

    Output: the shared LfoOutputStage (Smooth: de-click only at 25 %; raw at 0 %; a slew up to
    40 ms at 100 %), triggered by a Subdivision, Swing subdiv or 180° Flip change, a snap
    onto the grid and a transport jump, and by any step in the wave. */
class JbLfoBlock final : public EffectNode
{
public:
    enum Param { subdiv, accel, relock, morph, triSquare, pow, phase, phase180, retrigger, retrigGrid, swing, swingSubdiv, smooth };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** The wave (0..1) at phase phi (0..1; beat at 0), Shape -1..1, Tri-Square 0..1, Pow -1..1. */
    static double evalWave (double phi, double shapeNorm, double triSqNorm, double powNorm) noexcept;

    /** Swing's time warp: the warped position in a span of `spanBeats` for beat b, with the
        span's middle at `mid` (0.5 = straight). */
    static double swingWarp (double b, double spanBeats, double mid) noexcept;

    /** The period multiplier for Accel (-100..100 %) with a subdivision of `subdivSec` s. */
    static double accelMultiplier (double accelPct, double subdivSec) noexcept;

    /** The loop's damping ratio for Re-lock (0..100 %): 1.5 .. 1 (50 %) .. -0.25. */
    static double relockDamping (double pct) noexcept { return relock::damping (pct); }

    /** True while the PLL is away from the grid (accelerating, holding or re-locking). */
    bool isUnlocked() const noexcept { return unlocked; }

    /** The phase's distance from the grid at the last sample, in cycles (-0.5..0.5). */
    double getPhaseError() const noexcept { return lastError; }

private:
    static double spanBeats (int swingSubdivIndex, double beatsPerBar) noexcept;

    double sr = 48000.0;
    tempo::BeatTracker beats;
    bool started = false, unlocked = false;
    std::uint64_t lastGen = 0;
    double phi = 0.0, prevWarped = 0.0, u = 0.0, lastError = 0.0;
    double anchor = 0.0;  // the warped beat the grid is counted from (a retrigger moves it)
    tempo::RetriggerGrid retrigLines;
    long holdTimer = 0, holdSamples = 9600;
    int lastSubdiv = -1, lastSwingSubdiv = -1;
    bool lastFlip = false;
    rnbo::Slide gainSlide, shapeSlide, triSqSlide, powSlide, swingSlide;
    rnbo::RampSmooth effRate, flipRamp;
    LinearSmoother phaseSmooth;
    LfoOutputStage output;
};

} // namespace tubarig
