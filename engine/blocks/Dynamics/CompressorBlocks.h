// SPDX-License-Identifier: GPL-2.0-or-later
// Compressor family (PLAN_EFFECTS 7d).
#pragma once

#include "engine/blocks/Dynamics/Dynamics.h"
#include "engine/dsp/Svf.h"

#include <yup_dsp/yup_dsp.h>

#include <array>
#include <vector>

namespace tubarig
{

/** Compressor Clean: a transparent compressor modelled on the controls of Ableton Live's
    Compressor (Live 12 manual, 29.9), written for TubaRig (Giannoulis, Massberg & Reiss,
    "Digital Dynamic Range Compressor Design", JAES 2012: log-domain gain computer with a
    soft knee, smoothed gain reduction).
    - Detect: Peak (linked max of |L|, |R|), RMS (10 ms, linked) or Expand (upward expansion
      above the threshold, capped at +12 dB).
    - Ratio 1..100 (100 = infinity), knee 0..18 dB, threshold, attack 0.01 ms..1 s,
      release 1 ms..3 s (the reduction is peak-held with the release, then smoothed with the
      attack); Auto release = two paths (50 ms for peaks; a slow one that charges over ~1 s of
      sustained compression and releases over 1.5 s at 70 %; the larger wins). Envelope
      Log releases faster the deeper it is compressing (release / (1 + GR / 6 dB)); Lin
      uses the release as set.
    - Makeup in dB, plus Auto makeup (half the static reduction at 0 dBFS).
    - Lookahead 0 / 1 / 10 ms (the audio is delayed; the reported latency follows it).
    - Sidechain high-pass (12 dB/oct) so the lowest notes don't pump; mix; `gr` mod out.
    Not built: Ableton's external sidechain (a Ducker comes later with a sidechain input). */
class CleanCompressor final : public DynamicsBlock
{
public:
    enum Param { threshold, ratio, attackMs, releaseMs, autoRelease, kneeDb, makeupDb, autoMakeup, mix, scHpfHz, lookahead, detect, envelope };
    enum Detect { peak, rms, expand };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return lookaheadSamples (static_cast<int> (getParam (lookahead))); }
    int latencySamplesWith (const float* values) const override { return lookaheadSamples (static_cast<int> (values[lookahead])); }
    int maxLatencySamples() const override { return lookaheadSamples (2); }

private:
    int lookaheadSamples (int choice) const noexcept;

    double sr = 48000.0, gr = 0.0, hold = 0.0, holdSlow = 0.0, smooth = 0.0, meanSquare = 0.0, ratioLog = 0.0, rmsCoeff = 0.0, ratioCoeff = 0.0;
    std::array<SvfState, maxPortChannels> scFilter {};
    std::array<std::vector<float>, maxPortChannels> ring;
    int ringPos = 0, tap = 0, oldTap = 0, fade = 0, fadeLength = 1;
    LinearSmoother thresholdSmooth, kneeSmooth, makeupSmooth, mixSmooth;
};

/** Compressor VCA: the SSL G384 / 4000 G bus compressor, ported from sousa_fx_generator
    comp_ssl_g384_bus_vca (the human's own; Thompson & Heilemann, DAFx-2026, §3, 4.1):
    shared stereo peak sidechain after a 1st-order sidechain high-pass, ratio-dependent knee
    (wide at 2:1, tight at 10:1), the two-pole AUTO release (75 ms + 1.25 s), automatic makeup
    from threshold and ratio, and THAT 202 VCA harmonics (odd: the source's x|x| and cubic
    terms are both odd), scaled up with gain reduction, run 2x oversampled (rule 4). The source's input/output gains are the block's trims. */
class VcaCompressor final : public DynamicsBlock
{
public:
    enum Param { threshold, ratio, attackMs, releaseMs, autoRelease, scHpfHz, harmonics, mix };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return latency; }

    /** The source's static curve: gain reduction in dB (<= 0). */
    static double staticGainDb (double x, double threshold, double ratio) noexcept;

private:
    yup::HalfbandOversampler<float, 2> os;
    std::vector<float> cvBuffer;
    std::array<std::vector<float>, maxPortChannels> dryRing;
    std::array<double, maxPortChannels> scLow {};
    double sr = 48000.0, cvFast = 0.0, cvSlow = 0.0;
    int latency = 0, ringPos = 0;
    LinearSmoother thresholdSmooth, ratioSmooth, harmonicsSmooth, mixSmooth;
};

/** Base of the ported compressors whose whole core runs 2x oversampled (a saturating
    signal path, rule 4; yup polyphase IIR halfband, latency reported, the dry inside `mix`
    delayed to match). tickCore() gets one stereo sample at the oversampled rate and
    returns the gain reduction it applied (dB, for the meter and the `gr` outlet). */
class OversampledCompressor : public DynamicsBlock
{
public:
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return latency; }

protected:
    /** Once per block, before the samples (the oversampled rate is osRate). */
    virtual void updateCore (int numSamples) noexcept = 0;
    /** Once per base-rate sample, before its two oversampled ticks (smoothed controls). */
    virtual void controlTick() noexcept {}
    virtual double tickCore (double& left, double& right) noexcept = 0;
    virtual void prepareCore() = 0;
    virtual void resetCore() noexcept = 0;
    /** The mix parameter's index, or -1 for a block without one (always fully wet). */
    virtual int mixParam() const noexcept = 0;
    /** Latency of the core itself at the oversampled rate osRate, in base-rate samples. */
    virtual int coreLatency() const noexcept { return 0; }
    float mixValue() const noexcept { return mixParam() < 0 ? 1.0f : getParam (mixParam()) * 0.01f; }

    double osRate = 96000.0;
    bool followGr = false;  // the gr outlet follows the reduction (publishGainReduction's follower)
    /** For tickCore(): whether the sidechain is wired, and its oversampled sample (the right
        is the left when the key is mono). Upsampled by the same filter as the audio, so a key
        that is the input gives the same result as no key. */
    bool keyed = false;
    double keyLeft = 0.0, keyRight = 0.0;

private:
    yup::HalfbandOversampler<float, 2> os, keyOs;
    bool wasKeyed = false;
    std::array<std::vector<float>, maxPortChannels> dryRing;
    int latency = 0, ringPos = 0;
    LinearSmoother mixSmooth;
};

/** Compressor Vari-mu: the Fairchild 670 (6386 remote-cutoff triodes), ported from
    sousa_fx_generator comp_fairchild_6386_varimu (the human's own; Raffensperger, DAFx-2012,
    Eqs. 1, 10-14, Fig. 8, Table 3): a feedback limiter whose sidechain hears the output
    through a class-B stage (AC threshold = sensitivity, DC threshold = knee, soft vari-mu
    to hard limiting), a three-capacitor time-constant network (positions 1-4 single RC,
    5-6 program-dependent), and a push-pull 6386 stage whose odd harmonics rise with gain
    reduction. Stereo-linked (PLAN_EFFECTS §4): one sidechain for both channels, from the
    larger output, so the source's Left/Right vs Lateral/Vertical crossfade is dropped (a
    mono tuba is the same in both). Input/output gains are the block's trims. */
class VariMuCompressor final : public OversampledCompressor
{
public:
    enum Param { driveDb, threshold, knee, timeConstant, harmonics, mix };

    BlockInfo info() const override;

private:
    void prepareCore() override {}
    void resetCore() noexcept override;
    void updateCore (int numSamples) noexcept override;
    void controlTick() noexcept override;
    double tickCore (double& left, double& right) noexcept override;
    int mixParam() const noexcept override { return mix; }

    double vct = 0.0, vcu = 0.0, vcv = 0.0, yPrevL = 0.0, yPrevR = 0.0, kPrevL = 0.0, kPrevR = 0.0;
    std::array<double, 2> hf {}, dcX {}, dcY {};
    // Per block
    double inGain = 1.0, phiDcPrime = 1.2, scScale = 1.0, chargeScale = 1.0, tauRelFast = 0.1, gcu = 0.0, gcv = 0.0;
    double outComp = 1.0, harm = 0.5, gHf = 0.5, dcPole = 0.9996;
    int position = 5;
    LinearSmoother driveSmooth, thresholdSmooth, kneeSmooth, harmonicsSmooth;
};

/** Compressor Opto: an LA-2A style optical leveller, ported from JClones CA2A (MIT,
    github.com/JClones/JSFXClones, via sousa_fx_generator's codebox port): a sidechain voice
    (10 Hz low shelf, 17 kHz high shelf, the R37 220 Hz peak), a true-RMS + peak detector, a
    soft-knee logarithmic law, a four-stage opto envelope (the slowest with a
    program-dependent attack), a 43 Hz +30 dB shelf on the compressed sidechain, and
    asymmetric tube saturation mixed in with the reduction. Peak Reduction and Gain keep the
    hardware's percent tapers. Mix added for parallel use. */
class OptoCompressor final : public OversampledCompressor
{
public:
    enum Param { peakReduction, gain, mode, r37, optoCell, mix };

    BlockInfo info() const override;

private:
    struct Biquad
    {
        double a0 = 1, a1 = 0, a2 = 0, b1 = 0, b2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        double tick (double x) noexcept
        {
            const double y = x * a0 + x1 * a1 + x2 * a2 + y1 * b1 + y2 * b2;
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            return y;
        }
        void clear() noexcept { x1 = x2 = y1 = y2 = 0.0; }
    };

    void prepareCore() override;
    void resetCore() noexcept override;
    void updateCore (int numSamples) noexcept override;
    double tickCore (double& left, double& right) noexcept override;
    int mixParam() const noexcept override { return mix; }
    double f1k (double ms) const noexcept;
    double gainReductionStage (double input) noexcept;
    void designFilters (double r47) noexcept;

    std::array<Biquad, 2> lowShelf, highShelf, peak, bumpShelf;  // per channel
    double rmsK = 0, atkK = 1, relK = 0, lvlAtk = 1, lvlRel = 0, l1A = 0, l1R = 0, l2A = 0, l2R = 0, l3A = 0, l3R = 0, l4R = 0, dynA = 0, dynR = 0;
    double grA = 0, thrDb = 0, thrLin = 0, grB = 0, grC = 1, grD = 0, prK = 0.5, ratioLaw = 1.2, logRatio = 0.0791812, expo = 0.79;
    double rmsL = 0, rmsR = 0, grFilter = 0, scLevel = 0, bLevel = 0, gr1 = 1, gr2 = 1, gr3 = 1, gr4 = 1, dyn = 0;
    double prSmooth = 0.5, outGain = 1.0, outGainTarget = 1.0, outStep = 0.0, r47Shown = -1.0;
    bool classic = false;
};

} // namespace tubarig
