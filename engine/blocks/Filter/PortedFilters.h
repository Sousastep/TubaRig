// SPDX-License-Identifier: GPL-2.0-or-later
// Filter variants ported from sousa_fx_generator (the human's own work, generated_fx/
// ai_resonant_filters/): lp_cat_dual_svf_ladder [5], lp_pole_mixing_ota [5],
// lp_korg35_sallen_key [4]. PLAN_EFFECTS 7g2.
#pragma once

#include "engine/blocks/Filter/LowpassShaping.h"
#include "engine/core/EffectNode.h"

#include <yup_dsp/yup_dsp.h>

#include <array>
#include <vector>

namespace tubarig
{

/** What the three ports share: the Filter family's role-tagged params (cutoff, resonance,
    drive, env_amount, mod_depth, mix, as Multimode Filter), the `cutoff` mod inlet, stereo out with
    the sources' `width` (a copy of the filter tuned up to +1 octave on the mono sum, added as
    side: L+R is exactly the plain filter), and 2x oversampling around the saturating
    feedback loop (rule 4; yup's polyphase IIR halfband, latency reported, the dry path inside
    `mix` delayed to match).

    The sources take cutoff on in3 and resonance on in4; here cutoff is a param moved in
    octaves by env_amount x tuba envelope + mod_depth x mod, and resonance is a param. Their
    freq_offset_st is the cutoff param itself. Controls are computed once per base-rate sample
    and held for both oversampled samples.

    Pitch track, Track offset, Glide and the env and pitch inlets are lowpass::CutoffSource
    (LowpassShaping.h), as in JB LPF.

    Bass suck and Res comp (from JB LPF, engine/blocks/Filter/LowpassShaping.h): Bass suck
    scales the resonance down as the cutoff falls from 400 to 100 Hz (default 0 %: off). Res
    comp is the output gain from the filter's linear loop: 0 % = the passband back at unity,
    100 % = the resonant peak at 0 dB (default 25 %, nearest the sources' own makeups). Comp
    source crossfades (in dB) the resonance Res comp reads: after Bass suck (0 %, default) to
    before it (100 %). */
class PortedFilterBlock : public EffectNode
{
public:
    enum Param { cutoffHz, pitchTrack, trackOffset, glideMs, resonance, drive, envAmount, modDepth, mix, width, bassSuck, resComp, compSource, firstExtra };
    static constexpr int oversampling = 2;
    static constexpr float defaultResCompPct = 25.0f;
    /** Res comp never cuts more than this (the peak runs to infinity at self-oscillation). */
    static constexpr double peakCapDb = 30.0;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return latency; }

protected:
    /** One base-rate sample's controls, at the oversampled rate. */
    struct Control
    {
        double g, gSide;  // tan (pi fc / osRate) for the filter and its +width copy
        double res;       // resonance 0..1 (the sources' in4), smoothed, after Bass suck
        double comp;      // Res comp 0..1
        double resPre;    // resonance before Bass suck
        double pre;       // Comp source: 0 post-suck .. 1 pre-suck, a dB crossfade
        double drive;     // linear drive gain
        double width;     // 0..1
        double extra;     // the variant's own smoothed param (damping, shape), else 0
    };
    static constexpr int numSlots = 3;  // L, R, side copy

    virtual const char* variantName() const = 0;
    virtual float defaultDriveDb() const = 0;
    virtual std::vector<ParamSpec> extraParams() const { return {}; }
    virtual void resetCore() noexcept = 0;
    /** One oversampled sample through slot `slot` (0 L, 1 R, 2 the side copy). */
    virtual double tickCore (int slot, double x, const Control& c, double g) noexcept = 0;
    /** The variant's output gain for these controls (Res comp, from its linear loop). */
    virtual double makeup (const Control& c) const noexcept = 0;

private:
    double compGain (const Control& c) const noexcept;

    yup::HalfbandOversampler<float, oversampling> os;
    std::vector<Control> controls;
    std::array<std::vector<float>, maxPortChannels> dryRing;
    double sr = 48000.0, osRate = 96000.0, cutoffLog = 0.0, cutoffCoeff = 0.0, resCoeff = 0.0;
    double resSm = 0.0, extraSm = 0.0;
    int latency = 0, ringPos = 0;
    LinearSmoother driveSmooth, envSmooth, modSmooth, mixSmooth, widthSmooth, suckSmooth, compSmooth, preSmooth;
    lowpass::CornerRounder preRound;
    lowpass::CutoffSource source;
};

/** Filter Dual-SVF: Octave CAT style 24 dB/oct lowpass, two TPT SVF sections inside one
    saturated global feedback loop (Werner & McClellan, DAFx-20). `damping` is each section's
    r: 1.064 = the original CAT, lower = a vowel-like hump even without resonance. Resonance
    100 % = the edge of self-oscillation. */
class DualSvfFilter final : public PortedFilterBlock
{
public:
    enum { damping = firstExtra };

private:
    const char* variantName() const override { return "Dual-SVF"; }
    float defaultDriveDb() const override { return 6.0f; }
    std::vector<ParamSpec> extraParams() const override;
    void resetCore() noexcept override;
    double tickCore (int slot, double x, const Control& c, double g) noexcept override;
    double makeup (const Control& c) const noexcept override;

    std::array<double, numSlots * 2> ic1 {}, ic2 {};
};

/** Filter OTA: a 4-stage one-pole (OTA / Moog style) cascade with resonance feedback and a
    saturating input stage (Huovilainen, DAFx-04); mixing the five stage taps morphs LP4 ->
    LP2 -> BP2 -> HP2 with one `shape` knob (Trausmuth & Huovilainen, DAFx-05). */
class OtaFilter final : public PortedFilterBlock
{
public:
    enum { shape = firstExtra };

private:
    const char* variantName() const override { return "OTA"; }
    float defaultDriveDb() const override { return 3.0f; }
    std::vector<ParamSpec> extraParams() const override;
    void resetCore() noexcept override;
    double tickCore (int slot, double x, const Control& c, double g) noexcept override;
    double makeup (const Control& c) const noexcept override;

    std::array<double, numSlots * 4> s {};
};

/** Filter Sallen-Key: the Korg35 (MS-20 rev. 2) 12 dB/oct lowpass, two one-poles and a
    diode-limited gain-4 resonance amplifier (Danish, Bilbao & Ducceschi, DAFx-21). Clean at
    resonance 0; turned up the peak screams and the diodes keep it bounded (self-oscillates
    above ~98 %). Drive sets how hard the diodes clip (nothing at resonance 0). */
class SallenKeyFilter final : public PortedFilterBlock
{
private:
    const char* variantName() const override { return "Sallen-Key"; }
    float defaultDriveDb() const override { return 9.0f; }
    void resetCore() noexcept override;
    double tickCore (int slot, double x, const Control& c, double g) noexcept override;
    double makeup (const Control& c) const noexcept override;

    std::array<double, numSlots * 2> s {};
};

} // namespace tubarig
