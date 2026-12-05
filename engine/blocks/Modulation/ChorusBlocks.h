// SPDX-License-Identifier: GPL-2.0-or-later
// Chorus (PLAN_EFFECTS 7j). Ports from sousa_fx_generator generated_fx/ai_chorus (the human's
// own work): chorus_bbd_blep_clock_matrix [5], chorus_velvet_noise_ensemble [5],
// chorus_bbd_compander_juno [4], chorus_supersaw_waveform_animator [5],
// chorus_psychoacoustic_hyperbolic_itd [4]; and Airwindows TakeCare [5] (MIT, Chris Johnson),
// ported from the original C++. Each keeps its own internal modulators (PLAN_EFFECTS §6).
#pragma once

#include "engine/blocks/StereoFxBlock.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace chorus
{
/** A delay ring read the way the sources read theirs: RNBO's `cubicinterp` at
    (write index − delay), after the current sample is written. */
struct CubicRing
{
    std::vector<float> buf;
    int mask = 0, w = 0;
    void prepare (int minSize);
    void reset() noexcept;
    void write (double x) noexcept { buf[static_cast<std::size_t> (w)] = static_cast<float> (x); }
    double read (double delay) const noexcept;
    void advance() noexcept { w = (w + 1) & mask; }
};

/** RNBO's `onepole`: y += (1 − e^(−2π f / sr)) (x − y). */
struct OnePole
{
    double y = 0.0;
    double tick (double x, double a) noexcept { return y += a * (x - y); }
};

/** First-order antiderivative anti-aliasing of tanh (Parker et al., DAFx-16; rule 4). */
struct TanhAdaa
{
    double x1 = 0.0;
    double tick (double x) noexcept;
};
} // namespace chorus

//==============================================================================
/** Chorus BBD clock matrix (chorus_bbd_blep_clock_matrix [5]; Gabrielli, D'Angelo &
    Squartini DAFx-25; Mačák DAFx-16): a true 256-bucket chain per side clocked at F_CLK(t),
    so low clocks give the BBD's own musical foldback, with a two-sided PolyBLEP residual on
    every sample-and-hold step (no digital aliasing on top). The clock comes from an EHX-style
    astable RC generator (Curve blends a linear sweep into the log charging law: lingering
    at the top, swooping at the bottom); L and R sweep in antiphase. Feedback through the
    chain's tanh input stage (ADAA here); a two-pole reconstruction lowpass. */
class BbdChorus final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, clockKhz, curve, feedback, reconHz, mix };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "BBD clock matrix"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Side
    {
        std::array<double, 256> bucket {};
        int rIdx = 0;
        double clkPh = 0.0, prevIn = 0.0, hold = 0.0, naivePrev = 0.0, pend = 0.0, fb = 0.0;
        chorus::OnePole lfo, rec1, rec2;
        chorus::TanhAdaa sat;
        double run (double x, double tri, double depth, double curve, double clockHz, double fbAmt,
                    double recA, double lfoA, double sr) noexcept;
    };
    std::array<Side, 2> side;
    double lfoPh = 0.0;
};

/** Chorus Velvet ensemble (chorus_velvet_noise_ensemble [5]; Alary, Politis & Välimäki,
    DAFx-17): the input convolved with two sparse ±1 velvet-noise sequences, 16 taps each
    in four staircase-decaying segments packed towards the start (log distribution), so it
    widens without smearing attacks or combing; each tap's position shimmers on quadrature
    LFOs. Width blends the right sequence from the left one's copy to its own. */
class VelvetChorus final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, lengthMs, concentration, decayDb, width, mix };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "Velvet ensemble"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    static constexpr int taps = 16;
    chorus::CubicRing ringL, ringR;
    std::array<double, taps> posL {}, posR {}, signR {};
    double ph1 = 0.0, ph2 = 0.0;
    int ctl = 0;
};

/** Chorus Juno (chorus_bbd_compander_juno [4]; Huovilainen DAFx-05, Raffel & Smith DAFx-10,
    Holters & Parker DAFx-18): an MN3007-style BBD per side whose clock is swept by
    triangle LFOs (push-pull, Mode morphs from Juno I to the I+II ensemble), so the delay
    warps as 1 / f_clock; NE570 compander around it, clock-tracking anti-aliasing and
    reconstruction filters, MOSFET charge-transfer saturation (ADAA here). */
class JunoChorus final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, delayMs, mode, compand, warmth, mix };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "Juno"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Side
    {
        chorus::CubicRing ring;
        chorus::OnePole aa1, aa2, rec1, rec2;
        chorus::TanhAdaa sat;
        double compEnv = 0.1, compPrev = 0.0, expEnv = 0.1, td = 160.0, dcX = 0.0, dcY = 0.0;
    };
    std::array<Side, 2> side;
    double ph1 = 0.0, ph2 = 0.0;
};

/** Chorus Supersaw animator (chorus_supersaw_waveform_animator [5]; Timoney, Lazzarini,
    Kleimola & Välimäki DAFx-14): a JP-8000-style seven-voice unison of the tuba itself:
    four delay-line pitch shifters at ±detune/3 and ±detune cents, two slowly swept delay
    voices, and the centre voice through Hutchins' comparator PWM animator (soft comparators
    against slow triangles, on the envelope-normalised input; ADAA here), spread in stereo. */
class SupersawChorus final : public StereoFxBlock
{
public:
    enum Param { rateHz, detuneCents, windowMs, depth, width, voices };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "Supersaw animator"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Comparator
    {
        double u1 = 0.0;
        double tick (double u, double c) noexcept;
    };
    chorus::CubicRing ringL, ringR;
    std::array<double, 4> ramp {};
    std::array<Comparator, 4> comp;
    double t1 = 0.0, t2 = 0.0, t3 = 0.0, pkL = 0.0, pkR = 0.0, dcXL = 0.0, dcYL = 0.0, dcXR = 0.0, dcYR = 0.0;
};

/** Chorus Wide ITD (chorus_psychoacoustic_hyperbolic_itd [4]; Martens & Marui, DAFx-06):
    modulated taps that lead and lag a reference delayed by the centre time, with the
    depth on Martens & Marui's useful-depth hyperbola (Coupling: depth falls as rate rises,
    so every rate sits in the same perceptual zone); a second voice in quadrature; Split
    moves from summed chorus to reference left, moving voice right (the ITD image). The dry
    inside Blend is that delayed reference, so the param is "blend", not "mix". */
class ItdChorus final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, coupling, centerMs, width, blend, split };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "Wide ITD"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    chorus::CubicRing ringL, ringR;
    double ph1 = 0.0, ph2 = 0.0, rate = 3.2;
};

/** Chorus TakeCare (Airwindows TakeCare [5], MIT): a modulated 3 x 3 delay matrix per side
    (Householder-style mixes between stages, cross-fed L↔R with Regen) whose nine taps
    sweep on one slow, randomly re-timed rotation; Derez undersamples it with Airwindows'
    Bezier reconstruction (right of centre: continuous, left: stepped); Buffer sets how
    long the lines are. Ported from the C++; per-sample smoothed params replace the
    per-buffer ramps; the random seed is fixed. Its Regen tail rings out. */
class TakeCareChorus final : public StereoFxBlock
{
public:
    enum Param { speed, random, depth, regen, derez, buffer, output, mix };

protected:
    const char* familyName() const override { return "Chorus"; }
    const char* variantName() const override { return "TakeCare"; }
    std::vector<ParamSpec> paramSpecs() const override;
    TailPolicy tailPolicy() const override { return TailPolicy::ringOut; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    static constexpr int lineSize = 32767 + 5;
    struct Line
    {
        std::vector<float> a;
        int c = 1;
        void push (double x, int buf) noexcept;
        double read (double m, int buf) const noexcept;
    };
    enum Bez { AL, AR, BL, BR, CL, CR, InL, InR, SampL, SampR, AvgInL, AvgInR, AvgOutL, AvgOutR, cycle, total };
    void undersample (double& l, double& r) noexcept;
    double clipOnly (double x, double& last, bool& wasPos, bool& wasNeg) noexcept;

    std::array<Line, 9> lineL, lineR;  // A..I per side
    std::array<double, total> bez {};
    double f3AL = 0.0, f3BL = 0.0, f3CL = 0.0, f3CR = 0.0, f3FR = 0.0, f3IR = 0.0, avg3L = 0.0, avg3R = 0.0;
    double rotate = 0.0, oldfpd = 0.4294967295, vibDepth = 0.0, lastL = 0.0, lastR = 0.0;
    double derezValue = -1.0, derezStep = 1.0, bezTrim = 0.5, overallscale = 1.0;
    double vibSpeed = 0.0, vibRandom = 0.0, targetDepth = 0.0, reg3n = 0.0;
    bool stepped = true, posL = false, negL = false, posR = false, negR = false;
    int buf = 8192, targetBuf = 8192;
    std::uint32_t fpdL = 2756923396u, fpdR = 2341963203u;
};

} // namespace tubarig
