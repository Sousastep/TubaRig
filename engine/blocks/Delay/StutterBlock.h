// SPDX-License-Identifier: GPL-2.0-or-later
// Stutter: a port of the human's SousaFX `jb.stutter` (RNBO), written for TubaRig from its
// behavioural spec (the RNBO export itself is not used or included).
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/ModLane.h"
#include "engine/dsp/Relock.h"
#include "engine/dsp/RnboHelpers.h"
#include "engine/dsp/Svf.h"
#include "engine/dsp/TempoSync.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace stutter
{
using RampSmooth = rnbo::RampSmooth;
using Slide = rnbo::Slide;
} // namespace stutter

/** Stutter: SousaFX's `jb.stutter`, a tempo-locked grain repeater over a half-note buffer.

    The input is written into a stereo buffer one half note (2 beats) long, restarted on every
    half-note line (beat 1 and 3 in 4/4). Once engaged, the half-note line freezes the buffer,
    so it holds the last half note. A grain phasor, locked to the beat grid at one cycle per
    `subdiv`, reads the first `subdiv` of the buffer (longer subdivisions read the whole half
    note), so every grain repeats the start of the held half note on the grid.

    - `active`, `reverse` and `subdiv` take effect at the next grain wrap (the grain window
      is closed there); `active` fades the wet in or out over 20.8 ms there.
    - `accel` (forced to 0 % while not active): +100 % shortens the grains to 35 ms
      (re-reading the slice faster: higher pitch), −100 % lengthens them to twice the
      subdivision (an octave down). Back at 0 %, the grains run at the tempo's speed for 200 ms,
      then LFO JB's re-lock loop (relock::Loop, at the grain rate) pulls them back onto the
      grid: `relock` is its damping (0 to 50 % never overshoot, 50 % critically damped; 70 % a
      little overshoot, 90 % rings on, 100 % unstable). Once within 0.002 grains and 1 % of the tempo's speed, it
      snaps onto the grid where the grain and the grid have both crossed the next line (the
      window is closed there); a subdivision change with accel at 0 %
      snaps at its wrap (muted there). (Replaces jb.stutter's tan() detector, whose 150 ms
      lags set the damping.) `accel_dip` lowers the wet while grains are short.
    - `scatter` (Boss RC-505 style, only at accel 0 %): the buffer never freezes and restarts
      10.67 ms after each half-note line, so the grains re-slice the live input.
    - `staircase` (with positive accel, or its peak if `staircase_latch`): each grain starts a
      step further into the buffer, cycling over 8 steps (straight), 6 (triplet), 4 (dotted)
      or 5 (quintuplet).
    - `offset` (0..100 %) plays every slice up to 5 % of a bar earlier: the grain clock runs
      ahead of the beat while the half-note capture stays on it, so the cut and the material
      move together (the attack stays at the start of each repeat).
    - Each grain has a de-click window (`window_ms`); the wet goes through a band-pass
      (`bandpass`: 48 Hz highpass, 12 kHz-setting lowpass), an equal-power autopanner over two grains
      (`autopan`) and the wet level (`wet_db`, up to +3 dB).

    Two stereo outputs, not summed: port 0 `dry` (the input, gated off while the stutter
    sounds (`dry_mode` Gated) or untouched (Thru)) and port 1 `stutter` (the wet). The phases
    come from the engine's tempo per sample (tempo::BeatTracker), never accumulated, so the
    grains stay on the grid indefinitely.

    Modulation lane (PLAN_VFX §4): what `mod` carries is written and read at the audio's own
    positions, so it repeats, reverses and accelerates with it. `mod dry` is gated as the dry is;
    `mod wet` has the grain window and the on/off fade, not the band-pass, autopan, level or accel dip.

    Not ported: SousaFX's wireless capture-only stereo send into the buffer (an auxiliary
    capture inlet could be added on request). */
class StutterBlock final : public EffectNode
{
public:
    enum Param
    {
        active, subdiv, reverse, accel, relock, autopan, dryMode, wetDb, windowMs,
        bandpass, scatter, offset, accelDip, staircaseLatch, staircase
    };

    static constexpr double minBpm = 20.0;            // the buffer holds a half note down to here
    static constexpr double bufferSeconds = 6.0;      // a half note at minBpm
    static constexpr double rampSeconds = 0.150;      // modulation smoothers
    static constexpr double enableSeconds = 1000.0 / 48000.0;  // 20.833 ms (1000 samples at 48 kHz)
    static constexpr double scatterSeconds = 512.0 / 48000.0;  // 10.667 ms
    static constexpr double scatterRampSeconds = 0.050;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;
    void prepareInput (int port) override;

    /** True while the grains are away from the grid (accelerating, holding or re-locking). */
    bool isUnlocked() const noexcept { return unlocked; }

    /** The grain phase's distance from the grid at the last sample, in grains (-0.5..0.5). */
    double getPhaseError() const noexcept { return lastError; }

private:
    double readBuffer (const float* buf, double idx, std::int64_t len) const noexcept;

    double sr = 48000.0;
    std::vector<float> bufL, bufR;  // the half-note buffer (preallocated for minBpm)
    ModLane lane;                   // the same positions
    std::int64_t allocLen = 2;

    // Half-note write clock, with scatter's delayed restart (a delay line of the phase delta)
    std::vector<float> deltaRing;
    std::int64_t deltaMask = 0, deltaPos = 0;
    std::int64_t delayFrom = 0, delayTo = 0;
    double delayMix = 1.0, delayStep = 1.0;
    double prevPhiHalf = 0.0, prevBeat = 0.0;
    std::int64_t writeIdx = 0;
    bool prevWrapGate = true, frozen = false;

    // Grain phasor and its PLL
    double phiStutter = 0.0, prevPhiRef = 0.0;
    int activeSubdiv = 5;
    double activeBeats = 0.5;
    bool reversed = false, prevGrainGate = true, panSecond = false;
    stutter::RampSmooth baseRate, effRate;
    stutter::Slide loopGain;
    long holdTimer = 0, holdSamples = 1;
    bool unlocked = false, snapReady = false;
    double u = 0.0, lastError = 0.0;  // the loop's speed offset; the phase error

    // Staircase
    bool wasOn = false;
    int stairStep = 0;
    double stairPeak = 0.0;
    stutter::Slide stairDepth;

    // Window, enable, pan, level
    double muteRamp = 0.0;
    double latchedEnable = 0.0;
    stutter::RampSmooth enableRamp, panDepth;
    stutter::Slide wetGain;
    LinearSmoother offsetSmooth, windowSmooth, dipSmooth, gatedSmooth, bandpassMix;
    /** The band-pass. The source's Chamberlin SVFs (sin (2 pi fc / fs) clamped to 0.99) give a
        rate-dependent top: at 96 kHz its 12 kHz lowpass falls gently (-3 dB at 18 kHz), at
        48 kHz it barely acts. Here both are TPT SVFs, the same at any rate: a 48 Hz highpass at
        the source's damping (0.99), and the lowpass fitted to the source's response at 96 kHz. */
    static constexpr double hpHz = 48.0, hpDamping = 0.495, lpHz = 16750.0, lpDamping = 0.64;
    SvfCoeffs hpCoeffs, lpCoeffs;
    SvfState hp[2], lp[2];

    bool started = false;
    tempo::BeatTracker beats;
    tempo::TempoMemo tempoMemo;
};

} // namespace tubarig
