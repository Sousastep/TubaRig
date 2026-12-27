// SPDX-License-Identifier: GPL-2.0-or-later
// Wavefolder, Bitcrusher, Cab (PLAN_EFFECTS 7l2). Ports from sousa_fx_generator (the human's
// own work): ai_freq_mod_phase_dist/buchla259_parallel_wavefolder [4],
// 12_adaa_chebyshev_wavefolder [4]; ai_FMPD_opus/adaa_fold_liquid [4];
// ai_tuba_distortion/bitcrush_pitch_hold [4], cab_speaker_excursion [5].
#pragma once

#include "DistortionBlocks.h"

namespace tubarig
{

/** Wavefolder Buchla 259 (buchla259_parallel_wavefolder [4]; Esqueda, Pöntynen, Välimäki &
    Parker, DAFx-17): five parallel op-amp folding cells at the 259's resistor thresholds,
    summed with their inverted weights (ADAA on the piecewise-linear transfer), then the
    summing amp's lowpass. Timbre is the drive in volts; Envelope adds the input's own level
    (x 5 V); Symmetry offsets L and R oppositely, Wobble sweeps it once per bar of the
    engine tempo (8d; the source's bar). The resting output is removed, so
    symmetry never leaks as DC. */
class BuchlaWavefolder final : public DriveFxBlock
{
public:
    enum Param { symmetryV = firstExtra, lowpassHz, envAmount, wobble };

protected:
    const char* familyName() const override { return "Wavefolder"; }
    const char* variantName() const override { return "Buchla 259"; }
    const char* modInletName() const override { return "fold"; }
    bool latencyMeasurable() const override { return false; }  // the summing amp's lowpass
    ParamSpec driveSpec() const override;
    ParamSpec modSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    std::array<double, 2> v1 {}, f1 {}, lp {}, dcX {}, dcY {};
    double env = 0.0, effDrive = 4.2, sym = 0.0, aLp = 0.0, dcPole = 0.0;
};

/** Wavefolder Chebyshev (12_adaa_chebyshev_wavefolder [4]; Bilbao, Esqueda, Parker &
    Välimäki 2017): an ADAA sine/Lockhart folder (sin (pi u) + tanh (u) / 2) morphed (Fold /
    Cheby) into a weighted Chebyshev T1..T5 harmonic shaper; Asymmetry biases L and R
    oppositely (even harmonics); Sub keep re-injects the clean lows under 95 Hz. Mix added. */
class ChebyshevWavefolder final : public DriveFxBlock
{
public:
    enum Param { foldCheby = firstExtra, asymmetry, subKeep };

protected:
    const char* familyName() const override { return "Wavefolder"; }
    const char* variantName() const override { return "Chebyshev"; }
    const char* modInletName() const override { return "fold"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int ch, double x, double biasSign) noexcept;
    std::array<double, 2> u1 {}, f1 {}, dcX {}, dcY {};
    std::array<modfx::OnePole, 2> sub;
    double gain = 4.0, bias = 0.15, morph = 0.35, subMix = 0.0, aSub = 0.0, dcPole = 0.0;
};

/** Wavefolder Liquid (adaa_fold_liquid [4]): an ADAA sine folder on the band above a
    complementary one-pole crossover; the lows pass untouched, so the sub never moves. The
    drive follows the input's level, eases off on high notes (Key track, 7b pitch; 55 Hz
    before the first note) and swells Swells-per-cycle times per bar of the engine tempo
    (8d; the source's bar); makeup 1 / sqrt (gain). Mix acts on the high band only, exactly
    the source's blend. */
class LiquidWavefolder final : public DriveFxBlock
{
public:
    enum Param { biasPct = firstExtra, keytrack, barSwell, swellDiv, xoverHz };

protected:
    const char* familyName() const override { return "Wavefolder"; }
    const char* variantName() const override { return "Liquid"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "fold"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int ch, double x, double biasSign) noexcept;
    std::array<double, 2> u1 {};
    std::array<modfx::OnePole, 2> low, dc;
    double f0 = 55.0, envInt = 0.0, gSm = 4.0, g = 4.0, makeup = 0.5, bs = 0.15, rest = 0.0;
    double aLow = 0.0, aDc = 0.0;
};

/** Bitcrusher Pitch-hold (bitcrush_pitch_hold [4]; Werner DAFx-13, Parker et al.
    DAFx-16): requantize to Bits (mid-tread: silence stays silence), held by a clock locked to
    Pitch ratio x the tuba's pitch (7b, held between notes), so the aliasing folds onto
    harmonics; Free rate when unlocked or before the first note. Each step lands at its
    sub-sample time with a two-sample polyBLEP (one sample of latency). Base rate (the
    aliasing is the effect). The `crush` mod inlet x Mod depth (bits; default -8) takes the
    source's bar sweep's place. */
class PitchHoldBitcrusher final : public DriveFxBlock
{
public:
    enum Param { holdHz = firstExtra, pitchRatio, pitchLock };

protected:
    const char* familyName() const override { return "Bitcrusher"; }
    const char* variantName() const override { return "Pitch-hold"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "crush"; }
    int oversampling() const override { return 1; }
    int coreLatency() const override { return 1; }
    bool latencyMeasurable() const override { return false; }  // a hold lags by half its period
    ParamSpec driveSpec() const override;
    ParamSpec modSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double crush (int ch, double x) noexcept;
    std::array<double, 2> xPrev {}, held {}, pend {};
    double clk = 0.0, q = 32.0, d = 0.0;
    bool tick = false, thru = false;
};

/** Cab Speaker excursion (cab_speaker_excursion [5]; Karjalainen DAFx-08): a nonlinear cone
    (force factor falls and suspension stiffens with excursion, so low loud notes distort and
    compress while highs stay clean; pressure ~ acceleration), an open/closed box (dipole
    cancellation below 150 Hz when open; a sealed box raises resonance and Q), cone breakup
    (+6 dB peak, then a 2-pole rolloff) and an off-axis mic lowpass. 2x oversampled; no mod
    inlet (PLAN_EFFECTS: drive / fold / crush only). An IR loader comes later. */
class SpeakerCab final : public ResonatorBlock
{
public:
    enum Param { resonanceHz, excursionDb, breakupHz, closedPct, micHz, mix };

protected:
    const char* familyName() const override { return "Cab"; }
    const char* variantName() const override { return "Speaker excursion"; }
    const char* modInletName() const override { return nullptr; }
    int oversampling() const override { return 2; }
    bool latencyMeasurable() const override { return false; }  // a speaker is all filters
    int mixIndex() const override { return mix; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    struct Chan
    {
        double x = 0.0, v = 0.0, dip = 0.0, s1 = 0.0, s2 = 0.0;
        double bic1 = 0.0, bic2 = 0.0, mic1 = 0.0, mic2 = 0.0;
    };
    double run (Chan& c, double in) const noexcept;
    std::array<Chan, 2> chans {};
    std::array<LinearSmoother, 6> smooth;
    double closed = 0.7, w2 = 1.0, damp = 1.0, gain = 1.0, ggDip = 0.0, gBreak = 0.0, gMic = 0.0;
    double pb0 = 1.0, pb1 = 0.0, pb2 = 0.0, pa2 = 0.0, dBreak = -1.0;
};

} // namespace tubarig
