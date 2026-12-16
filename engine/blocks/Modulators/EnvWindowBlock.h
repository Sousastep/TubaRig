// SPDX-License-Identifier: GPL-2.0-or-later
// Env Window: a port of the human's SousaFX jb.crossfade (RNBO), its position logic only;
// the fade law itself is Crossfade A/B's Fade mode JB. Plan:
// ~/Documents/JB_crossfade_port/TUBARIG_PORT_PLAN.md.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/RnboHelpers.h"

namespace tubarig
{

/** Env Window (Modulators, no variant). Turns the tuba's envelope into a 0..1 position for a
    Crossfade with Fade mode JB (dry on A at 0, wet on B at 1), as SousaFX's crossfade did:
    - The envelope (the tuba's, −60..0 dBFS → 0..1, or the `env` inlet when wired) × 2 × Env
      sens is read through a window [lo, hi]: Bottom..Top at Position 0, slid up (toward the
      wet, + Position) or down (toward the dry) by Position; the window glides 50 ms (one-pole).
      What is above the window's top is clipped, so a falling envelope re-enters it sooner.
    - The transient helper: the `gating` inlet (the Noise Gate's isGating, 1 = closed; unwired
      = 0, no helper) × Transient helper pushes it to the top of the window at once, and lets go
      with a time constant of Helper release. So the output sits at 0 (dry) between notes and
      each note starts dry.
    - Never above Ceiling (the patch's floor: the dry stays at least −24 dB at 93.7 %), then
      Smooth: RNBO's rampsmooth~ (a new straight line on every changed sample: a one-pole while
      the input moves, a straight line once it stops).
    The patch's position runs the other way (1 = dry); this block puts out 1 minus it. */
class EnvWindowBlock final : public EffectNode
{
public:
    enum Param { position, envSens, bottom, top, helper, helperMs, smoothMs, ceiling };
    static constexpr double windowGlideMs = 50.0;  // the patch's slide~ 2400 at 48 kHz

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    /** The window's targets from Position, Bottom and Top (the patch's lo / hi values). */
    void windowTargets (double& lo, double& hi) const noexcept;

    double sr = 48000.0, lastEnv = 0.0, helperState = 0.0;
    rnbo::Slide loSlide, hiSlide;
    rnbo::RampSmooth ramp;
    LinearSmoother sensSmooth, helperSmooth;
};

} // namespace tubarig
