// SPDX-License-Identifier: GPL-2.0-or-later
// Formant / Vowel and Comb families (PLAN_EFFECTS 7h), ported from sousa_fx_generator (the
// human's own work): ai_resonant_filters/yoi_cascade_formants [5], yoi_parallel_formants
// [4], yoi_peaking_formants [4], comb_tanh_scream [5], comb_lowpass_loop [4],
// comb_allpass_cascade [4]; ai_vowel_formant_comb_lowpass/filter_crybaby_fasel_inductor_wah
// [4]; ai_freq_mod_phase_dist/09_pitch_tracked_comb_resonator [5].
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/Svf.h"
#include "engine/dsp/TempoSync.h"

#include <yup_dsp/yup_dsp.h>

#include <array>
#include <vector>

namespace tubarig
{

/** What the Formant and Comb ports share: audio in, one `mod` inlet (vowel / tune), stereo
    out, mix with the dry input. A variant with a nonlinearity in its loop runs its core 2x
    oversampled (rule 4; yup polyphase IIR halfband, latency reported, dry delayed to match);
    the linear ones run at the base rate. Controls are computed once per base-rate sample
    (controlTick, which also sees that sample's input and the mod value 0..1), then the core
    runs on each core-rate sample (tickFrame). */
class ResonatorBlock : public EffectNode
{
public:
    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return latency; }

protected:
    virtual const char* familyName() const = 0;
    virtual const char* variantName() const = 0;
    /** The mod inlet's name, or nullptr for none. */
    virtual const char* modInletName() const = 0;
    /** True if the block follows the note: it gets a `pitch` inlet, its last one (unwired, the
        engine\'s tracker feeds it; EffectNode puts either in the analysis). */
    virtual bool followsPitch() const { return false; }
    virtual std::vector<ParamSpec> paramSpecs() const = 0;
    virtual int mixIndex() const = 0;
    virtual int oversampling() const { return 1; }
    virtual bool latencyMeasurable() const { return true; }
    /** The core's own delay in base-rate samples, added to the oversampler's (reported; the dry
        inside mix is delayed to match). */
    virtual int coreLatency() const { return 0; }

    /** Allocate for the core rate (base rate x oversampling()). */
    virtual void prepareCore() {}
    virtual void resetCore() noexcept = 0;
    /** Once per block, before the samples. */
    virtual void beginBlock (int numSamples) noexcept { (void) numSamples; }
    /** Once per base-rate sample: its input (L, R) and the mod inlet (0..1). */
    virtual void controlTick (double inL, double inR, double mod) noexcept = 0;
    /** One core-rate sample; `mono` when L and R are the same signal (R may be skipped). */
    virtual void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept = 0;

    double sr = 48000.0, coreRate = 48000.0, env = 0.0;  // env: the tuba envelope 0..1, glided per sample
    double beat = 0.0, barPhase = 0.0;  // the engine tempo (8d) at this base-rate sample: beat position, phase in the bar
    tempo::BeatTracker beats;
    const AnalysisContext* analysis = &noAnalysis;

private:
    yup::HalfbandOversampler<float, 2> os;
    std::array<std::vector<float>, maxPortChannels> dryRing, wet;
    double lastEnv = 0.0;
    int latency = 0, ringPos = 0;
    LinearSmoother mixSmooth;
};

//==============================================================================
/** The three vowel ports' shared controls: vowel 0..100 % along U -> O -> I (Traube &
    D'Alessandro, DAFx-05: F1..F3 log-interpolated U (300, 870, 2240) -> O (570, 840, 2410)
    -> I (270, 2290, 3010) Hz), plus the tuba envelope x env_amount and the `vowel` mod inlet
    x mod_depth; formant shift in semitones; resonance 0..100 % (the sources' in4); width
    (a formant-shifted copy on the mono sum, added as side: cancels exactly in mono). The
    sources took the vowel as a frequency on in3 (200 Hz U, 800 O, 3200 I); the param is
    that position itself, so freq_offset_st is gone. Vowel and resonance glide over ~5 ms. */
class VowelFormantBlock : public ResonatorBlock
{
public:
    enum Param { vowel, shiftSt, resonance, envAmount, modDepth, mix, width, firstExtra };

protected:
    const char* familyName() const override { return "Formant"; }
    const char* modInletName() const override { return "vowel"; }
    bool latencyMeasurable() const override { return false; }  // a formant filter is all phase
    std::vector<ParamSpec> paramSpecs() const override;
    virtual std::vector<ParamSpec> extraParams() const { return {}; }
    int mixIndex() const override { return mix; }
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;
    /** The formants for this sample: log2 Hz (l[0..4], shift included; F4 3300, F5 3750 Hz),
        resonance 0..1 and width 0..1 are set; update the coefficients. */
    virtual void updateFormants() noexcept = 0;

    std::array<double, 5> l {};
    double res = 0.5, wd = 0.5;

private:
    double vowelSm = 0.5, resSm = 0.5, vowelTarget = 0.5, resTarget = 0.5, smooth = 0.0;
    LinearSmoother shiftSmooth, envSmooth, modSmooth, widthSmooth;
};

/** Formant Cascade (yoi_cascade_formants [5]): five two-pole TPT lowpass resonators in
    series, unity at DC (an all-pole vocal tract after Cook, DAFx-98): the tuba's low end
    passes and only the formant peaks grow. Q = 2 x 15^resonance; out x 0.7 (Q / 2)^-0.4. */
class CascadeFormant final : public VowelFormantBlock
{
protected:
    const char* variantName() const override { return "Cascade"; }
    void resetCore() noexcept override;
    void updateFormants() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, const std::array<double, 5>& g) noexcept;
    std::array<double, 15> ic1 {}, ic2 {};
    std::array<double, 5> g {}, gSide {};
    double kd = 0.5, makeup = 1.0;
};

/** Formant Parallel (yoi_parallel_formants [4]): three unity-peak TPT bandpasses at F1, F2,
    F3 (weights 1, 0.5, 0.25), the dubstep "yoi"; out x 2 sqrt (Q / 2) (constant power). */
class ParallelFormant final : public VowelFormantBlock
{
protected:
    const char* variantName() const override { return "Parallel"; }
    void resetCore() noexcept override;
    void updateFormants() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, const std::array<double, 3>& g) noexcept;
    std::array<double, 9> ic1 {}, ic2 {};
    std::array<double, 3> g {}, gSide {};
    double kd = 0.5, makeup = 1.0;
};

/** Formant Peaking (yoi_peaking_formants [4]): three RBJ peaking bells (Liski & Välimäki,
    DAFx-17) boost F1..F3 on top of the full signal, so the tuba keeps its body. Boost =
    resonance x max_boost_db, Q = 1 + 7 x resonance, a fifth of the boost taken back;
    resonance 0 is a flat passthrough. */
class PeakingFormant final : public VowelFormantBlock
{
public:
    enum { maxBoostDb = firstExtra };

protected:
    const char* variantName() const override { return "Peaking"; }
    std::vector<ParamSpec> extraParams() const override;
    void resetCore() noexcept override;
    void updateFormants() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    struct Bell
    {
        double b0 = 1, b1 = 0, b2 = 0, a2 = 0;
    };
    double run (int slot, double x, const std::array<Bell, 3>& bells) noexcept;
    void design (std::array<Bell, 3>& bells, double extraOct, double amp, double q) noexcept;
    std::array<double, 9> z1 {}, z2 {};
    std::array<Bell, 3> bell {}, bellSide {};
    double makeup = 1.0;
};

/** Formant Wah (filter_crybaby_fasel_inductor_wah [4]): a Dunlop Crybaby (Holters & Zölzer,
    DAFx-11): 55 Hz input high-pass, Q1's asymmetric tanh, the pedal sweeping a resonant RLC
    loop 320 Hz (heel) -> 2.3 kHz (toe) with Q falling and gain rising, and a saturating Fasel
    inductor (Fröhlich-Kennelly; Moro & McPherson, DAFx-15) whose resonance rises with the
    current on loud notes, then tanh. The pedal follows the tuba envelope (env_sens), its
    pitch (pitch_track: Hz above 65 Hz, from the 7b tracker, or the source's zero-crossing
    fallback when the tuba isn't playing) and the `vowel` mod inlet (mod_depth, replacing the
    source's in4 in Hz). R is tuned 3 % up for width. The source runs its loop twice per
    sample; here the whole core runs 2x oversampled, one loop step per sample. */
class WahFormant final : public ResonatorBlock
{
public:
    enum Param { pedal, coreSat, qTrim, envSens, driveDb, pitchTrack, modDepth, mix };

protected:
    const char* familyName() const override { return "Formant"; }
    const char* variantName() const override { return "Wah"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "vowel"; }
    bool latencyMeasurable() const override { return false; }
    std::vector<ParamSpec> paramSpecs() const override;
    int mixIndex() const override { return mix; }
    int oversampling() const override { return 2; }
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    struct Side
    {
        double i = 0.0, v = 0.0;
        SvfState hp;
    };
    double step (Side& s, double x, double nomHz, double q) noexcept;

    std::array<Side, 2> side {};
    double envState = 0.0, lpTrack = 0.0, prevSig = 0.0, zcCount = 0.0, zcHz = 58.27, smoothF0 = 58.27, smoothPedal = 0.4;
    double nomL = 800.0, nomR = 800.0, qNom = 5.0, gainBoost = 3.0, drive = 1.0, bSat = 1.2, lpA = 0.0;
    SvfCoeffs hpC;
    // per block
    double pedalTarget = 0.4, depth = 0.5, sens = 0.75, track = 1.0, satTarget = 0.65, qt = 1.15, pitchNow = 0.0;
    LinearSmoother driveSmooth;
};

//==============================================================================
/** Comb ports with a delay loop tuned to a frequency (Scream, Lowpass loop) or an allpass
    break frequency (Allpass): tune 20 Hz-2 kHz, moved by the `tune` mod inlet x mod_depth
    in octaves (±4), and the sources' width (a copy tuned up to +1 octave on the mono sum,
    added as side). The sources' in3 (Hz) is the tune param, in4 the feedback param. */
class TunedCombBlock : public ResonatorBlock
{
public:
    enum Param { tuneHz, feedback, modDepth, mix, width, firstExtra };

protected:
    const char* familyName() const override { return "Comb"; }
    const char* modInletName() const override { return "tune"; }
    std::vector<ParamSpec> paramSpecs() const override;
    virtual std::vector<ParamSpec> extraParams() const = 0;
    int mixIndex() const override { return mix; }
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;
    /** f (Hz, smoothed and modulated), fb (feedback 0..1, smoothed) and wd are set. */
    virtual void updateComb() noexcept = 0;
    virtual void resetComb() noexcept = 0;

    double f = 600.0, fb = 0.7, wd = 0.5;

private:
    double fSm = 600.0, fbSm = 0.7, fTarget = 600.0, fbTarget = 0.7, smooth = 0.0;
    LinearSmoother modSmooth, widthSmooth;
};

/** Delay-loop helper: three ring buffers (L, R, side copy) at the core rate. */
struct CombLines
{
    std::array<std::vector<float>, 3> buf;
    int size = 1, pos = 0;
    void allocate (int maxDelay);
    void clear() noexcept;
    /** Hermite (cubic) read `d` samples back (d >= 3: the newest sample it reads is 1 back). */
    double read (int slot, double d) const noexcept;
    void write (int slot, double v) noexcept { buf[static_cast<std::size_t> (slot)][static_cast<std::size_t> (pos)] = static_cast<float> (v); }
    void advance() noexcept { pos = (pos + 1) % size; }
};

/** Comb Scream (comb_tanh_scream [5]): a feedback comb with tanh inside the loop
    (Chowdhury, DAFx-20 §4): resonant and gritty below unity loop gain, a bounded scream
    above (feedback over ~93 %). Polarity < 0 = half-period loop, odd harmonics (hollow).
    Loop: a fractional delay + fixed 6 kHz lowpass, tuned for the lowpass's phase. 2x
    oversampled (the tanh in the loop). The source reads an integer tap through a Thiran
    allpass; when the tune moves at audio rate (a mod cord) the tap steps and the allpass's
    state no longer fits its new coefficient, a click each time, so the delay is read with
    Hermite interpolation instead (as the Pitch-tracked source does). */
class ScreamComb final : public TunedCombBlock
{
public:
    enum { polarity = firstExtra, driveDb };

protected:
    const char* variantName() const override { return "Scream"; }
    std::vector<ParamSpec> extraParams() const override;
    int oversampling() const override { return 2; }
    void prepareCore() override;
    void resetComb() noexcept override;
    void updateComb() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, double d) noexcept;
    CombLines lines;
    std::array<double, 3> lpS {};
    double c = 0.0, p = 0.5, drv = 4.0, makeup = 1.0, dMain = 100.0, dSide = 100.0;
};

/** Comb Lowpass loop (comb_lowpass_loop [4]): a Karplus-Strong style comb (Thiran allpass +
    one-pole lowpass in the loop, tuned for the lowpass's phase): harmonic resonances whose
    upper partials die faster; damping moves the loop lowpass from sr/2 down to the
    fundamental. Makeup from the loop gain the fundamental sees. Delay read with Hermite
    interpolation instead of the source's tap + Thiran allpass (see Scream). */
class LowpassComb final : public TunedCombBlock
{
public:
    enum { damping = firstExtra };

protected:
    const char* variantName() const override { return "Lowpass loop"; }
    std::vector<ParamSpec> extraParams() const override;
    void prepareCore() override;
    void resetComb() noexcept override;
    void updateComb() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, double d) noexcept;
    CombLines lines;
    std::array<double, 3> lpS {};
    double g = 0.0, p = 0.5, makeup = 1.0, dMain = 100.0, dSide = 100.0;
};

/** Comb Allpass (comb_allpass_cascade [4]): a chain of first-order allpasses in a feedback
    loop (a phaser driven into resonance; Huovilainen DAFx-05, Pekonen et al. DAFx-09): an
    inharmonic comb of peaks bunched around the break frequency, metallic and vocal. */
class AllpassComb final : public TunedCombBlock
{
public:
    enum { stages = firstExtra };

protected:
    const char* variantName() const override { return "Allpass"; }
    std::vector<ParamSpec> extraParams() const override;
    void resetComb() noexcept override;
    void updateComb() noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, double coeff) noexcept;
    std::array<double, 48> apX1 {}, apY1 {};
    std::array<double, 3> yPrev {};
    double g = 0.0, cMain = 0.0, cSide = 0.0, makeup = 1.0;
    int ns = 8;
};

/** Comb Pitch-tracked (09_pitch_tracked_comb_resonator [5]): a stereo pair of feedback
    combs tuned to a ratio of the tuba's pitch (7b tracker; the source's zero-crossing
    fallback when it isn't playing), detuned apart for width, with damping, tanh and a 15 Hz
    DC blocker in the loop, all tuned for their phase; cubic (Hermite) delay reads glide over
    12 ms. The `tune` mod inlet moves the ratio in octaves (±2). 2x oversampled (tanh in the loop).
    Source damp_bright is shown as damping = 1 - damp_bright (dark at 100 %, as Lowpass
    loop). Mix added. */
class PitchTrackedComb final : public ResonatorBlock
{
public:
    enum Param { ratio, feedback, damping, detune, modDepth, mix };

protected:
    const char* familyName() const override { return "Comb"; }
    const char* variantName() const override { return "Pitch-tracked"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "tune"; }
    std::vector<ParamSpec> paramSpecs() const override;
    int mixIndex() const override { return mix; }
    int oversampling() const override { return 2; }
    void prepareCore() override;
    void resetCore() noexcept override;
    void beginBlock (int numSamples) noexcept override;
    void controlTick (double inL, double inR, double mod) noexcept override;
    void tickFrame (double xl, double xr, bool mono, double& yl, double& yr) noexcept override;

private:
    double run (int slot, double x, double delay) noexcept;
    CombLines lines;
    std::array<double, 2> damp {}, dcX {}, dcY {}, delay { 200.0, 200.0 }, target { 200.0, 200.0 };
    double lpTrack = 0.0, prevSig = 0.0, zcCount = 0.0, zcHz = 55.0, pitchNow = 0.0, lpA = 0.0;
    double fbGain = 0.8, dampB1 = 0.5, dcCoeff = 0.999, outGain = 0.7, slew = 0.01;
    LinearSmoother ratioSmooth, fbSmooth, dampSmooth, detuneSmooth, modSmooth;
};

} // namespace tubarig
