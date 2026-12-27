// SPDX-License-Identifier: GPL-2.0-or-later
// Filter, variant JB LPF: a port of jb.lpf.gendsp (Max gen~, the human's own work), after the
// spec in LPF_port/TUBARIG_PORT_SPEC.md, with the human's changes (2026-12-08): resonance on a
// curve that matches the other Filter variants (Q 0.71 .. 6, not 20.5), and Bass suck and
// Res comp as parameters.
#pragma once

#include "engine/blocks/Filter/LowpassShaping.h"
#include "engine/core/EffectNode.h"

#include <array>

namespace tubarig
{

/** Filter JB LPF: a 4-pole (24 dB/oct) lowpass, two identical Cytomic (TPT) SVF stages in
    series, MF-101S inspired. Linear, so it runs at the base rate with no latency.

    - Cutoff 6 Hz .. 9.7 kHz, moved in octaves by env_amount x tuba envelope + mod_depth x mod
      (as Multimode Filter). The source's raw 0..1 knob, pow (1.93, 10 (x - 1)) x 9694 + 6, is a
      9.5-octave exponential sweep: the log-tapered Hz param gives the same feel.
    - Pitch track, Track offset, Glide and the env and pitch inlets: lowpass::CutoffSource
      (LowpassShaping.h), shared with the other Filter variants.
    - Resonance 0..100 % -> Q = 0.7071 x (6 / 0.7071)^(res^2.2), fitted so its resonant peak
      over the passband follows the other Filter variants (the source went to Q 20.5).
    - Bass suck: as the cutoff falls from 400 to 100 Hz the resonance eases down to Butterworth
      (a smootheststep), so low notes don't boom. 0 % = full resonance at every cutoff, 100 % =
      the source's roll-off.
    - Res comp: each stage's output is scaled by min (1, 1/Q)^comp. 100 % = the source: the
      resonant peak stays at 0 dB and the passband drops by 1/Q^2; 0 % = unity passband (the
      peak grows instead).
    - Comp source 0..100 %: a crossfade (in dB) of Res comp between the Q after Bass suck (0 %,
      the source: the lows come back up as the resonance rolls off) and the Q before it
      (100 %: the level stays put). */
class JbLpfFilter final : public EffectNode
{
public:
    enum Param { cutoffHz, pitchTrack, trackOffset, glideMs, resonance, envAmount, modDepth, mix, bassSuck, resComp, compSource };

    static constexpr double qMin = 0.70710678118654752440;
    static constexpr double qMax = 6.0;
    static constexpr double resCurve = 2.2;
    static constexpr double cutoffMin = 6.0, cutoffMax = 9700.0;

    /** Resonance 0..1 -> the user's Q. */
    static double resonanceToQ (double res) noexcept;
    /** The Q after the low-cutoff roll-off, for cutoff fc, user Q q and bass suck 0..1. */
    static double effectiveQ (double fc, double q, double suck) noexcept;
    /** The source's reference cutoff taper for a raw 0..1 knob (documentation and tests). */
    static double mf101sCutoffHz (double norm01) noexcept;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    struct Stage
    {
        double y0 = 0.0, y1 = 0.0;  // ic1eq, ic2eq
    };
    struct Channel
    {
        Stage a, b;
    };

    double sr = 48000.0, cutoffLog = 0.0, cutoffCoeff = 0.0, resCoeff = 0.0, resSm = 0.0;
    std::array<Channel, maxPortChannels> channels {};
    LinearSmoother envSmooth, modSmooth, mixSmooth, suckSmooth, compSmooth, preSmooth;
    lowpass::CornerRounder preRound;
    lowpass::CutoffSource source;
};

} // namespace tubarig
