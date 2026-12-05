// SPDX-License-Identifier: GPL-2.0-or-later
// Overdrive variants added in PLAN_EFFECTS 7l. Ports from sousa_fx_generator (the human's own
// work): ai_tuba_distortion/triode_bias_shift [5], transformer_flux_sat [5],
// ts_feedback_diode_od [4]; and JClones (MIT, github.com/JClones/JSFXClones): JClones_AC1 [4],
// JClones_AC2 [4]. Each runs as an OverdriveBlock core (4x oversampled, inside the shared
// emphasis / tone / mid / mix path); the sources' dry/wet is the common mix and their output
// gain is the common trim_out.
#pragma once

#include "OverdriveBlock.h"

#include <array>

namespace tubarig
{

namespace odfx
{
/** A one-pole glide toward a target, per (oversampled) sample (rule 2). */
struct Glide
{
    double v = 0.0, t = 0.0;
    void set (double x) noexcept { t = x; }
    void snap() noexcept { v = t; }
    double next (double k) noexcept { return v += (t - v) * k; }
};

/** TPT one-pole lowpass state; gg = g / (1 + g). */
struct Lp1
{
    double z = 0.0;
    double tick (double x, double gg) noexcept
    {
        const double v = (x - z) * gg;
        const double y = v + z;
        z = y + v;
        return y;
    }
};

double tptGain (double hz, double rate);  // g / (1 + g), g = tan (pi f / rate), f capped at 0.45 rate

/** A second-order section, y = a0 x + a1 x1 + a2 x2 + b1 y1 + b2 y2 (JClones' Filter2). */
struct Filter2
{
    double a0 = 1.0, a1 = 0.0, a2 = 0.0, b1 = 0.0, b2 = 0.0;
};

struct Filter2State
{
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
    double tick (const Filter2& f, double x) noexcept
    {
        const double y = x * f.a0 + x1 * f.a1 + x2 * f.a2 + y1 * f.b1 + y2 * f.b2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};
} // namespace odfx

//==============================================================================
/** Overdrive Triode (triode_bias_shift [5]; Macak & Schimmel DAFx-10, Dunkel et al. DAFx-16):
    1-3 cascaded 12AX7 stages with grid conduction. A positive grid charges the coupling cap,
    shifting the bias toward cutoff: the choked, farty bloom after a hard note, recovering
    over Blocking. Bias cold (sputtery) to hot (fat); the cutoff ceiling sits at -6 dBFS;
    10 kHz Miller lowpass per stage, 10 Hz output coupling cap. */
class TriodeOverdrive final : public OverdriveBlock
{
public:
    enum Param { biasPct = numOverdriveParams, blockingMs, numStages };

protected:
    const char* variantName() const override { return "Triode"; }
    bool latencyMeasurable() const override { return false; }  // core lowpasses
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override;
    void resetCore() noexcept override;
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    void operatingPoint (double bp) noexcept;
    double rate = 192000.0, kGlide = 0.0, ggMiller = 0.0, ggDc = 0.0;
    double bpNow = -1.0, ip0 = 0.0, invSlope = 1.0;
    odfx::Glide drive, bias, blocking;
    int stageCount = 1;
    std::array<std::array<double, maxPortChannels>, 3> vc {};
    std::array<std::array<odfx::Lp1, maxPortChannels>, 3> miller {};
    std::array<odfx::Lp1, maxPortChannels> dc {};
};

/** Overdrive Transformer (transformer_flux_sat [5]; Macak & Schimmel DAFx-11, Chowdhury
    DAFx-19): output-transformer core saturation with hysteresis. The flux is the integral
    of the voltage, so low notes saturate long before high ones; below saturation it is a
    one-pole high-pass at Primary. Implicit Euler (4 Newton steps), a fixed 8 kHz leakage
    lowpass; the wet is divided back by the drive (unity below saturation). */
class TransformerOverdrive final : public OverdriveBlock
{
public:
    enum Param { coreSize = numOverdriveParams, hysteresisPct, primaryHz };

protected:
    const char* variantName() const override { return "Transformer"; }
    bool latencyMeasurable() const override { return false; }  // core lowpasses
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override;
    void resetCore() noexcept override;
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    double rate = 192000.0, kGlide = 0.0, ggLeak = 0.0;
    odfx::Glide drive, size, hyst, primary;
    std::array<double, maxPortChannels> ucore {}, play {};
    std::array<odfx::Lp1, maxPortChannels> leak {};
};

/** Overdrive Tube Screamer (ts_feedback_diode_od [4]; Yeh, Abel & Smith DAFx-07): a
    non-inverting op amp with antiparallel diodes in its feedback, so the clean signal
    always passes and only the gain branch (high-passed at Bass cut, 6 kHz feedback-cap
    lowpass) is clipped (ADAA tanh). The source's tone lowpass is the common Tone (default
    6 kHz, as the source); 10 Hz output coupling cap. */
class TubeScreamerOverdrive final : public OverdriveBlock
{
public:
    enum Param { bassCutHz = numOverdriveParams };

protected:
    const char* variantName() const override { return "Tube Screamer"; }
    bool latencyMeasurable() const override { return false; }  // core lowpasses
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    float toneDefaultHz() const override { return 6000.0f; }
    void prepareCore (double oversampledRate) override;
    void resetCore() noexcept override;
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    double rate = 192000.0, kGlide = 0.0, ggBranch = 0.0, ggDc = 0.0;
    odfx::Glide drive, bassCut;
    std::array<odfx::Lp1, maxPortChannels> hp {}, branch {}, dc {};
    std::array<double, maxPortChannels> u1 {};
};

/** Overdrive Console (JClones_AC1 [4], MIT): an analog console channel. A level follower
    (Attack / Release) rides a soft-knee gain curve (Comp), so fast settings shape the
    waveform (harmonics) and slow ones compress; Mode AC101 is the newer, harder curve.
    Input gain is Drive; the level detector's own Level drive is an extra. Always
    stereo-linked (the source's Stereo Link on). Auto gain is the source's compensation. */
class ConsoleOverdrive final : public OverdriveBlock
{
public:
    enum Param { levelDriveDb = numOverdriveParams, compAmount, attackMs, releaseMs, autoGain, curveMode };

protected:
    const char* variantName() const override { return "Console"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override;
    void resetCore() noexcept override;
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    double rate = 192000.0, kGlide = 0.0, levelS = 0.0;
    odfx::Glide input, levelDrive, comp, attack, release;
    bool autoOn = false, ac101 = false;
};

/** Overdrive Tape 2 (JClones_AC2 [4], MIT): a tape channel. Head-bump/rolloff filters per
    machine Model (Rolloff, Bump), a level-dependent saturation curve (Bias, Release; Speed
    and Tape set its knee) and a level-driven dynamic high (and IEC 2 low) shelf. Input gain
    is Drive. Per channel, as the source. */
class Tape2Overdrive final : public OverdriveBlock
{
public:
    enum Param { rolloffHz = numOverdriveParams, bumpPct, machine, biasDb, releaseMs, tapeSpeed, eqType, tapeType, autoGain };

protected:
    const char* variantName() const override { return "Tape 2"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override;
    void resetCore() noexcept override;
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    void design() noexcept;
    struct Chan
    {
        odfx::Filter2State f1, f2, dyn;
        double levelS = 0.0, levelS2 = 0.0;
    };
    std::array<Chan, maxPortChannels> chans {};
    odfx::Filter2 flt1, flt2, dynA, dynB;
    double rate = 192000.0, kBlock = 0.0, kSample = 0.0;
    odfx::Glide input, rolloff, bump, bias, release;
    double curveA = 0.1, attackK = 0.0, releaseK = 0.0, levelK = 0.0, biasLin = 1.0, outGain = 1.0;
    double dRolloff = -1.0, dBump = -1.0, dBias = -99.0;
    int dMachine = -1, dSpeed = -1, dEq = -1, dTape = -1;
    bool autoOn = false, modern = false;
};

} // namespace tubarig
