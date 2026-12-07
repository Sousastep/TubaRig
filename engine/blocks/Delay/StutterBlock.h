// SPDX-License-Identifier: GPL-2.0-or-later
// Stutter: a port of the human's SousaFX `jb.stutter` (RNBO), written for TubaRig from its
// behavioural spec (the RNBO export itself is not used or included).
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/TempoSync.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace stutter
{
/** RNBO rampsmooth~: a new linear segment toward each new input value, `up` samples long
    when rising, `down` when falling; holds the input once there. */
class RampSmooth
{
public:
    void setTimes (double upSamples, double downSamples) noexcept
    {
        up = upSamples;
        down = downSamples;
    }
    void reset (double v) noexcept
    {
        y = last = v;
        remaining = 0;
    }
    double process (double x) noexcept
    {
        if (x != last)
        {
            const double n = std::max (1.0, x > y ? up : down);
            remaining = static_cast<long> (std::lround (n));
            inc = (x - y) / static_cast<double> (remaining);
            last = x;
        }
        if (remaining > 0)
            y = --remaining > 0 ? y + inc : x;
        else
            y = x;
        return y;
    }
    double value() const noexcept { return y; }

private:
    double y = 0.0, last = 0.0, inc = 0.0, up = 1.0, down = 1.0;
    long remaining = 0;
};

/** RNBO slide~ (a one-pole over `samples`). */
class Slide
{
public:
    void setSamples (double s) noexcept { k = 1.0 / std::max (1.0, s); }
    void reset (double v) noexcept { y = v; }
    double process (double x) noexcept { return y += (x - y) * k; }

private:
    double y = 0.0, k = 1.0;
};

/** Chamberlin state-variable filter with jb.stutter's soft band limiter. */
class Chamberlin
{
public:
    void setCutoff (double hz, double sampleRate) noexcept
    {
        f = std::clamp (std::sin (2.0 * 3.141592653589793 * std::min (hz, 0.25 * sampleRate) / sampleRate), 0.001, 0.99);
    }
    void reset() noexcept { low = band = 0.0; }
    /** One sample; returns the highpass (`high`) or the lowpass (`low`). */
    double process (double x, bool highpass) noexcept
    {
        low += f * band;
        const double high = x - damping * band - low;
        band += f * high - 0.0001 * band * band * band;
        return highpass ? high : low;
    }

private:
    static constexpr double damping = 0.99;
    double f = 0.01, low = 0.0, band = 0.0;
};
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
      subdivision (an octave down). 200 ms after it returns to 0 % a phase-locked loop pulls
      the grains back onto the grid. `accel_dip` lowers the wet while grains are short.
    - `scatter` (Boss RC-505 style, only at accel 0 %): the buffer never freezes and restarts
      10.67 ms after each half-note line, so the grains re-slice the live input.
    - `staircase` (with positive accel, or its peak if `staircase_latch`): each grain starts a
      step further into the buffer, cycling over 8 steps (straight), 6 (triplet), 4 (dotted)
      or 5 (quintuplet).
    - Each grain has a de-click window (`window_ms`); the wet goes through a 48 Hz–12 kHz
      Chamberlin band-pass (`bandpass`), an equal-power autopanner over two grains
      (`autopan`) and the wet level (`wet_db`, up to +3 dB).

    Two stereo outputs, not summed: port 0 `stutter` (the wet) and port 1 `dry` (the input,
    gated off while the stutter sounds (`dry_mode` Gated) or untouched (Thru)). The phases
    come from the engine's tempo per sample (tempo::BeatTracker), never accumulated, so the
    grains stay on the grid indefinitely.

    Not ported: SousaFX's wireless capture-only stereo send into the buffer (an auxiliary
    capture inlet could be added on request). */
class StutterBlock final : public EffectNode
{
public:
    enum Param
    {
        active, subdiv, reverse, accel, autopan, dryMode, wetDb, windowMs,
        bandpass, scatter, offset, accelDip, staircaseLatch, staircase
    };

    static constexpr double minBpm = 20.0;            // the buffer holds a half note down to here
    static constexpr double bufferSeconds = 6.0;      // a half note at minBpm
    static constexpr double rampSeconds = 0.150;      // modulation smoothers
    static constexpr double enableSeconds = 1000.0 / 48000.0;  // 20.833 ms (1000 samples at 48 kHz)
    static constexpr double pllHoldSeconds = 0.200;   // accel at 0 this long before the PLL locks
    static constexpr double scatterSeconds = 512.0 / 48000.0;  // 10.667 ms
    static constexpr double scatterRampSeconds = 0.050;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;

private:
    double readBuffer (const std::vector<float>& buf, double idx, std::int64_t len) const noexcept;

    double sr = 48000.0;
    std::vector<float> bufL, bufR;  // the half-note buffer (preallocated for minBpm)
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
    stutter::RampSmooth baseRate, pllGain, effRate;
    long pllTimer = 0, pllHold = 1;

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
    stutter::Chamberlin hp[2], lp[2];

    bool started = false;
    tempo::BeatTracker beats;
    tempo::TempoMemo tempoMemo;
};

} // namespace tubarig
