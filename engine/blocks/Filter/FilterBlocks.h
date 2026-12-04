// SPDX-License-Identifier: GPL-2.0-or-later
// Filters (PLAN_EFFECTS 7g), written for TubaRig on a TPT state variable filter
// (engine/dsp/Svf.h). No ported source.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/Svf.h"

#include <array>

namespace tubarig
{

/** Filter, variant SVF: resonant multimode (LP, BP, HP, Notch), 12 or 24 dB/oct.

    The cutoff moves in octaves: cutoff x 2^(env_amount x envelope + mod_depth x mod), where
    envelope is the tuba's (7b analysis, 0..1 over -60..0 dBFS) and mod is the `mod` inlet
    (0..1, clamped), both bipolar in octaves. Resonance 0 is Butterworth (Q 0.71 at 12 dB, a
    4-pole Butterworth at 24 dB), 100 % is Q ~24 (never self-oscillates). Drive is a tanh
    before the filter with first-order antiderivative anti-aliasing (rule 4), divided back by
    its gain so quiet notes keep their level and loud ones are squashed; it fades in over the
    first 6 dB, so 0 dB is exactly clean. Mode and slope changes crossfade over 20 ms. */
class SvfFilterBlock final : public EffectNode
{
public:
    enum Param { cutoffHz, resonance, drive, envAmount, modDepth, mix, mode, slope };
    enum Mode { lowpass, bandpass, highpass, notch, numModes };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** The SVF's damping r for a resonance in 0..1: a 12 dB stage, or the two of 24 dB. */
    static double damping12 (double res) noexcept { return 0.70710678 * (1.0 - 0.97 * res); }
    static constexpr double damping24First = 0.92387953;
    static double damping24Second (double res) noexcept { return 0.38268343 * (1.0 - 0.95 * res); }

private:
    struct Channel
    {
        SvfState one, a, b;  // 12 dB stage; 24 dB stages
        double x1 = 0.0, f1 = 0.0;  // drive ADAA: last input and its antiderivative
    };

    double sr = 48000.0, cutoffLog = 0.0, cutoffCoeff = 0.0, lastEnv = 0.0;
    std::array<Channel, maxPortChannels> channels {};
    std::array<LinearSmoother, numModes> modeGain;
    LinearSmoother slopeMix, resSmooth, driveSmooth, envSmooth, modSmooth, mixSmooth;
};

/** DJ Filter, variant Sweep: one bipolar knob. Left of centre a highpass rises from 10 Hz to
    ~5 kHz, right of centre a lowpass falls from 20 kHz to ~80 Hz (12 dB/oct each, the sweep
    an exponential in octaves); the middle 5 % is the dry signal exactly, faded smoothly into
    the filter. The `mod` inlet adds mod_depth x mod to the sweep. */
class DjFilterBlock final : public EffectNode
{
public:
    enum Param { sweep, resonance, modDepth };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** Cutoffs for a sweep position in -1..1 (lowpass, highpass), before the rate clamp. */
    static double lowpassHz (double s) noexcept;
    static double highpassHz (double s) noexcept;
    static constexpr double deadZone = 0.05;

private:
    struct Channel
    {
        SvfState lp, hp;
    };

    double sr = 48000.0, sweepPos = 0.0, sweepCoeff = 0.0;
    std::array<Channel, maxPortChannels> channels {};
    LinearSmoother resSmooth, modSmooth;
};

} // namespace tubarig
