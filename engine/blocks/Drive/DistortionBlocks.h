// SPDX-License-Identifier: GPL-2.0-or-later
// Distortion (PLAN_EFFECTS 7l). Ports from sousa_fx_generator (the human's own work):
// ai_tuba_distortion/rectifier_sag [5], rat_slew_hardclip [4], highgain_cascade_amp [4],
// pushpull_crossover [4]; ai_freq_mod_phase_dist/modal_heterodyne_inverter_dist [5].
#pragma once

#include "engine/blocks/Filter/Resonators.h"
#include "engine/blocks/Modulation/ModulationDsp.h"

#include <array>

namespace tubarig
{

/** What the Distortion, Wavefolder and Bitcrusher ports share: audio in + a mod inlet
    (`drive` / `fold` / `crush`), stereo out, the core 2x oversampled by default (rule 4;
    ResonatorBlock's path, latency reported, the dry inside mix delayed to match). Common
    params: the drive (driveSpec: each variant keeps its source's range and unit), its mod
    depth (modSpec, role mod_depth, bipolar, in the drive's unit: the mod inlet x depth adds
    to the drive at audio rate) and mix. The sources' output gains are the common trim_out.
    Every param is smoothed per base-rate sample (rule 2): next (i). */
class DriveFxBlock : public ResonatorBlock
{
public:
    enum CommonParam { driveDb, modDb, mix, firstExtra };

protected:
    const char* familyName() const override { return "Distortion"; }
    const char* modInletName() const override { return "drive"; }
    int oversampling() const override { return 2; }
    int mixIndex() const override { return mix; }
    std::vector<ParamSpec> paramSpecs() const override;
    virtual ParamSpec driveSpec() const = 0;
    virtual ParamSpec modSpec() const;
    virtual float mixDefault() const { return 100.0f; }
    virtual std::vector<ParamSpec> extraParams() const = 0;

    void prepareCore() override;
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;

    virtual void resetVariant() noexcept = 0;
    /** Once per base-rate sample, after driveNow (the drive, the mod included) is set. */
    virtual void controlVariant (double inL, double inR) noexcept { (void) inL; (void) inR; }

    double next (int param) noexcept { return static_cast<double> (smooth[static_cast<std::size_t> (param)].next()); }
    double driveNow = 0.0;

private:
    std::array<LinearSmoother, 10> smooth;
};

/** Distortion Rectifier sag (rectifier_sag [5]; Macak & Schimmel DAFx-11 §3): a power stage
    (ADAA tanh) on a B+ rail that droops with the plate current through the rectifier's
    resistance (Sag) and recharges over Recovery: the attack hits at full voltage, the
    sustain compresses and clips harder (gain follows the rail's square root, headroom the
    rail), and it blooms back after. Both sides share one supply; 10 Hz DC block. */
class RectifierDistortion final : public DriveFxBlock
{
public:
    enum Param { sagPct = firstExtra, recoveryMs };

protected:
    const char* variantName() const override { return "Rectifier sag"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    std::array<modfx::TanhAdaa, 2> sat;
    std::array<modfx::OnePole, 2> dc;
    double rail = 1.0, gain = 1.0, sag = 0.0, recharge = 0.0, aDc = 0.0;
};

/** Distortion RAT (rat_slew_hardclip [4]; Yeh, Abel & Smith DAFx-07; Werner & Azelborn
    DAFx-23): a slow op amp (gain branch above 60 Hz, closed-loop bandwidth GBW / gain, ±4.5 V
    rails, Slew limit) into hard silicon diodes to ground (ADAA hard clip), then the Filter
    knob's lowpass; 0.6 V is -6 dBFS, so the level hardly moves with the drive. */
class RatDistortion final : public DriveFxBlock
{
public:
    enum Param { slewVus = firstExtra, filterHz };

protected:
    const char* variantName() const override { return "RAT"; }
    bool latencyMeasurable() const override { return false; }  // the wet path's lowpasses
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    struct Chan
    {
        double hp = 0.0, gbw = 0.0, fil = 0.0, dc = 0.0, slew = 0.0, u1 = 0.0;
        double run (double x, const RatDistortion& d) noexcept;
    };
    std::array<Chan, 2> chans {};
    double g = 0.0, ggHp = 0.0, ggGbw = 0.0, ggFil = 0.0, ggDc = 0.0, maxStep = 0.0;
};

/** Distortion High-gain amp (highgain_cascade_amp [4]; Eichas & Zölzer DAFx-16, Cassidy & De
    Sena DAFx-23): a 6505-type preamp. Tight pre-high-pass, three asymmetric (biased ADAA
    tanh) gain stages with 8 / 6 / 5 kHz lowpasses and 25 Hz coupling caps, then a bass /
    mid / treble stack (shelf 100 Hz, peak 650 Hz, shelf 3 kHz). No cab. */
class HighGainDistortion final : public DriveFxBlock
{
public:
    enum Param { tightHz = firstExtra, bassDb, midDb, trebleDb };

protected:
    const char* variantName() const override { return "High-gain amp"; }
    bool latencyMeasurable() const override { return false; }  // the wet path's lowpasses
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void prepareCore() override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    };
    struct Chan
    {
        double ic1 = 0.0, ic2 = 0.0;
        std::array<double, 3> u1 {}, lp {}, hp {};
        std::array<double, 3> s1 {}, s2 {};
    };
    double run (Chan& c, double x) const noexcept;
    void designStack (double bass, double mid, double treble) noexcept;
    std::array<Chan, 2> chans {};
    std::array<Biquad, 3> stack {};
    double g1 = 1.0, gTight = 0.0, ggHp = 0.0, dBass = -99.0, dMid = -99.0, dTreble = -99.0;
    std::array<double, 3> ggLp {};
};

/** Distortion Push-pull (pushpull_crossover [4]; Macak & Schimmel DAFx-11, Cohen & Hélie
    DAFx-10): a class B / AB pentode pair, each tube amplifying one half of the wave, so low
    idle Bias leaves a crossover notch (spitty, gated decays); Mismatch adds even harmonics;
    global negative feedback (a one-sample loop) tightens. Plate limit -6 dBFS; DC block. */
class PushPullDistortion final : public DriveFxBlock
{
public:
    enum Param { biasPct = firstExtra, mismatchPct, negFbPct };

protected:
    const char* variantName() const override { return "Push-pull"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int ch, double x) noexcept;
    std::array<double, 2> yPrev {};
    std::array<modfx::OnePole, 2> dc;
    double g = 1.0, b = 0.0, b2 = 0.0, gm2 = 1.0, ip0a = 0.0, ip0b = 0.0, beta = 0.0, aDc = 0.0;
    double dBias = -1.0, dMismatch = -1.0;
};

/** Distortion Heterodyne inverter (modal_heterodyne_inverter_dist [5]; Abel & Werner, DAFx-15
    paper 72): the first four harmonics of the played note (7b pitch, else a zero-crossing
    fallback) are each heterodyned to DC, smoothed (Decay = the modes' sustain), distorted
    on their own (no intermodulation between harmonics) and re-modulated at a new frequency:
    Shift moves them, Invert mirrors their order (1 <-> 4, 2 <-> 3), Tilt weights odd/even.
    Real part left, imaginary right (a 90° stereo image). Not a filtered copy of the input,
    so its latency isn't measurable by correlation. */
class HeterodyneDistortion final : public DriveFxBlock
{
public:
    enum Param { decayMs = firstExtra, invertPct, shiftSt, tiltPct };

protected:
    const char* variantName() const override { return "Heterodyne inverter"; }
    bool followsPitch() const override { return true; }
    bool latencyMeasurable() const override { return false; }
    ParamSpec driveSpec() const override;
    float mixDefault() const override { return 85.0f; }
    std::vector<ParamSpec> extraParams() const override;
    void resetVariant() noexcept override;
    void controlVariant (double inL, double inR) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    std::array<double, 4> anaPh {}, synPh {}, re1 {}, im1 {}, re2 {}, im2 {};
    modfx::OnePole track;
    double prevSig = 0.0, zcCount = 0.0, zcHz = 58.27, f0 = 58.27;
    double alpha = 0.0, drive = 1.0, invert = 0.0, ratio = 1.0, tilt = 0.0;
};

} // namespace tubarig
