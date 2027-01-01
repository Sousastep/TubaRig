// SPDX-License-Identifier: GPL-2.0-or-later
// Octaver / Sub, Pitch Shifter and Freq Shifter (PLAN_EFFECTS 7i). Ports from
// sousa_fx_generator (the human's own work): ai_FMPD_opus/sideband_sub_growl [5],
// ai_tuba_distortion/octave_fwr_fuzz [4], ai_harmonizer_stereo/harmonizer_minishift_doubler
// [5], harmonizer_psola_interval [4], harmonizer_scale_degree [4],
// ai_freq_mod_phase_dist/11_bode_ssb_freq_shifter [5], ai_tuba_synth/ssb_space_shift [5];
// Octaver Sub and Pitch Shifter Shifter written for TubaRig.
#pragma once

#include "engine/blocks/StereoFxBlock.h"
#include "engine/dsp/PhaseLock.h"
#include "engine/dsp/Svf.h"

#include <array>
#include <vector>

namespace tubarig
{

/** The sources' 4 + 4 stage IIR Hilbert pair (one channel): re is the allpass branch
    delayed one sample, im the quadrature branch (negated: the coefficient order gives the
    negative transform). The coefficients are fixed, so the quadrature band sits at a
    fraction of the sample rate (it starts an octave higher at 96 kHz). */
struct HilbertPair
{
    std::array<double, 4> reX {}, reY {}, imX {}, imY {};
    double reDelay = 0.0;
    void process (double x, double& re, double& im) noexcept;
    void reset() noexcept { *this = {}; }
};

//==============================================================================
/** What every Octaver shares: two outlets, not summed: port 0 `dry` (the input scaled by
    `dry_db`, "Dry thru": -60 dB = off .. 0 dB, role `dry`, so variant swaps keep it) and port
    1 `wet` (stereo, only the octave voice: no dry in it). */
class OctaverBlock : public StereoFxBlock
{
protected:
    const char* familyName() const override { return "Octaver"; }
    bool dryWetOutputs() const override { return true; }
    /** The index of the variant's dry_db param. */
    virtual int dryParam() const = 0;
    void dryTick (double xl, double xr, double& dl, double& dr) noexcept override;

    static ParamSpec dryThruParam();
};

/** Octaver Sub: written for TubaRig. A sine-to-square oscillator on the tracked pitch at
    −1 and −2 octaves (and the 12th above, f0 x 3, as SousaFX plays over a solo), all three
    from one phase so they stay locked, under a tone lowpass, at the level of the input's own
    envelope (5 / 60 ms), faded in and out with isPlaying (20 ms). Pitch glides (glide_ms,
    one-pole on the log).

    The phase is locked to the input's own fundamental (PhaseLock, as Fundamental does): where
    that crosses zero upward, so do all three voices (before the tone lowpass, which lags a
    little), so a note sounds the same against the dry each time. An octave down fits the
    fundamental in two ways, two octaves in four; it takes the nearest. The oscillator has its
    own glide and is pulled toward the lock: at once while the block is silent, else bending
    the pitch by a semitone at most, and not while a glide is still more than a semitone off.
    So the level never dips while it finds its place. */
class SubOctaver final : public OctaverBlock
{
public:
    enum Param { sub1Db, sub2Db, twelfthDb, shape, toneHz, glideMs, dryDb };

protected:
    int dryParam() const override { return dryDb; }
    const char* variantName() const override { return "Sub"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double phase = 0.0, logF = 0.0, env = 0.0, gate = 0.0, glide = 1.0, atk = 0.0, rel = 0.0, gateStep = 0.0;
    double logTarget = 0.0, pull = 0.0, trust = 0.0, bend = 0.0, bendGlide = 0.0;
    PhaseLock lock;  // on the fundamental itself
    SvfState tone;
    SvfCoeffs toneC;
};

/** Octaver Sideband growl (sideband_sub_growl [5]): adaptive split-sideband FM of the horn
    (Lazzarini, Timoney & Lysaght, DAFx-08): the analytic tuba times a phase modulator at
    f0 / C:M ratio, each Bessel sideband weighted lower (sub) / upper (screech) and odd /
    even; with every weight at 1 it is plain PM. The index opens with the input's envelope
    (the source's own follower), a bar morph swings low/high Morphs-per-bar times per bar of
    the engine tempo (8d; the source's bar phasor). J0..J10 by Miller's recurrence every 32
    samples. The source's Blend (dry/wet) is gone: the wet outlet is the modulated horn only
    (its J0 carrier is part of the modulation: at Index 0 it is the allpassed horn, as in the
    source at Blend 100 %; no dry is mixed in), and the dry outlet is the Hilbert real branch (the horn through the same allpass as the wet,
    one sample late) scaled by Dry thru, so summing the two never phases (the reason the
    source blended with that branch, not the plain input). */
class SidebandGrowl final : public OctaverBlock
{
public:
    enum Param { cmRatio, index, lowHigh, oddEven, barMorph, morphDiv, dryDb, outGainDb };

protected:
    int dryParam() const override { return dryDb; }
    const char* variantName() const override { return "Sideband growl"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;
    void dryTick (double xl, double xr, double& dl, double& dr) noexcept override;

private:
    double lastReL = 0.0, lastReR = 0.0;  // this sample's Hilbert real branch (the dry)
    void bessel (double x) noexcept;
    double splitPm (double re, double im, double th, double wU, double wL, double wO, double wE) const noexcept;

    std::array<HilbertPair, 2> hilbert;
    std::array<double, 11> jn {};
    std::array<double, 2> dcL {};
    double f0Smooth = 55.0, envInt = 0.0, modPh = 0.0, lhSm = -0.6, oeSm = 0.0, dcA = 0.0;
    int ctlCount = 0;
};

/** Octaver Octave-up fuzz (octave_fwr_fuzz [4]; Enderby & Stables, DAFx-17): a lowpass at
    track_ratio x f0 (or fixed_hz before the first note) isolates the fundamental, a half- to
    full-wave rectifier folds it up an octave, then a tanh fuzz with antiderivative
    anti-aliasing (Parker et al., DAFx-16). The source's Mix is gone: the wet outlet is the
    fuzz only (at Output), the dry outlet the input at Dry thru. */
class OctaveFuzz final : public OctaverBlock
{
public:
    enum Param { octavePct, trackRatio, fixedHz, fuzzDb, dryDb, outputDb };

protected:
    int dryParam() const override { return dryDb; }
    const char* variantName() const override { return "Octave-up fuzz"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double channel (int ch, double x, double g, double o, double gain) noexcept;
    std::array<double, 2> ic1 {}, ic2 {}, prevU {};
    std::array<double, 4> zs {};
    double f0Sm = 0.0, gg20 = 0.0, gg10 = 0.0, f0Slew = 0.0;
};

//==============================================================================
/** PSOLA grain engine shared by the three harmonizer ports (von dem Knesebeck, Kraft &
    Zölzer, DAFx-11 §4.1-4.2): analysis marks every tuba period, each stream copies Hann
    grains forward at unity speed from the newest mark and re-spaces them every
    period / ratio, overlap-added; normalised by the window sum only where it exceeds 1
    (upward shifts), so the gaps between grains that lower a downward voice's pitch stay
    (the sources normalised always, which filled them back in). Each grain keeps the length
    it was born with. */
struct PsolaEngine
{
    static constexpr int size = 16384, mask = size - 1, grains = 12;
    struct Stream
    {
        std::array<int, grains> start {}, age {}, len {};
        int slot = 0;
        double syn = 0.0;
        void reset() noexcept;
        void maybeStart (double hop, int length, int from) noexcept;
        double read (const std::vector<float>& buf, const std::array<float, 1025>& win) noexcept;
    };

    std::array<std::vector<float>, 2> buf;  // L, R (or the mono sum in buf[0])
    std::array<float, 1025> win {};
    int wi = 0, markIdx = 0;
    double markAcc = 0.0;

    void prepare();
    void reset() noexcept;
    /** Writes the sample(s) and advances the analysis marks; call before the streams. */
    void push (double l, double r, double period) noexcept;
    void advance() noexcept { wi = (wi + 1) & mask; }
};

/** Pitch Shifter Microshift (harmonizer_minishift_doubler [5]): two PSOLA voices ±detune
    cents (one per side, breathing by `motion` on an internal 0.13 Hz drift), pre-delayed,
    spread by width, against the dry (Hoffman & Cook DAFx-08; Das DAFx-24). The grain
    length follows the tuba's pitch (fallback_hz before the first note). */
class MicroshiftPitch final : public StereoFxBlock
{
public:
    enum Param { detuneCents, preDelayMs, width, mix, motion, fallbackHz };

protected:
    const char* familyName() const override { return "Pitch Shifter"; }
    const char* variantName() const override { return "Microshift"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override { engine.prepare(); }
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    PsolaEngine engine;
    PsolaEngine::Stream a, b;
    double ratioA = 1.0, ratioB = 1.0, freePh = 0.0, ratioK = 0.01;
};

/** Pitch Shifter Interval (harmonizer_psola_interval [4]): one PSOLA harmony voice at a
    fixed interval (±12 st), its L and R streams drifting apart by ±drift cents for width;
    fades out under half a semitone (it would only beat with the dry). Grains are two
    periods long (TD-PSOLA): the source's 2 x max (period, hop) made each downward grain hold
    several periods, so a steady tone kept its pitch (changed at the human's request). */
class IntervalPitch final : public StereoFxBlock
{
public:
    enum Param { interval, mix, grainSmooth, width, driftCents, fallbackHz };

protected:
    const char* familyName() const override { return "Pitch Shifter"; }
    const char* variantName() const override { return "Interval"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override { engine.prepare(); }
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    PsolaEngine engine;
    PsolaEngine::Stream l, r;
    double ratioL = 1.0, ratioR = 1.0, freePh = 0.0, ratioK = 0.01;
};

/** Pitch Shifter Scale harmonizer (harmonizer_scale_degree [4]; Lagrange, Percival &
    Tzanetakis DAFx-07): the tuba's note snapped to the key finds its scale degree; two
    PSOLA voices sit `degree` and `degree2` scale steps above (degree2 0 = off), in just
    intonation (5-limit) or equal temperament, gliding on note changes. Key, mode (major,
    natural minor, dorian, mixolydian, harmonic minor). Both voices read the mono sum.
    Two-period grains, as Interval (voices go up here, but glides and drift pass below). */
class ScalePitch final : public StereoFxBlock
{
public:
    enum Param { key, mode, degree, degree2, mix, glideMs, driftCents, tuning };

protected:
    const char* familyName() const override { return "Pitch Shifter"; }
    const char* variantName() const override { return "Scale harmonizer"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override { engine.prepare(); }
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    PsolaEngine engine;
    PsolaEngine::Stream a, b;
    double ratioA = 1.0, ratioB = 1.0, v2mix = 0.0, freePh = 0.0, f0Hold = 82.0, v2K = 0.005;
};

/** Pitch Shifter Shifter: written for TubaRig (no rated source). A two-tap delay shifter:
    two reads sweep through a window (10-100 ms) at the rate the ratio needs, half a window
    apart, each faded by sin^2 so they sum to one; ±24 semitones + fine. Pitch-synchronous
    once the tuba has a pitch (7b): the window snaps to an even number of the input's periods,
    so a tap's jump back lands on the same phase (a plain window puts sidebands at ± the
    tap rate around every partial) and the two taps are in phase (no comb at small shifts).
    The window glides (50 ms) when the note changes. */
class DelayPitchShifter final : public StereoFxBlock
{
public:
    enum Param { semitones, fineCents, windowMs, mix };

protected:
    const char* familyName() const override { return "Pitch Shifter"; }
    const char* variantName() const override { return "Two-tap"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double read (int ch, double delay) const noexcept;
    std::array<std::vector<float>, 2> buf;
    int pos = 0, size = 1;
    double phase = 0.0, window = 1920.0, windowTarget = 1920.0, windowGlide = 0.0;
};

//==============================================================================
/** Freq Shifter Bode SSB (11_bode_ssb_freq_shifter [5]; Wardle DAFx-98): every partial
    moved by the same Hz, tapered near 0 for slow barber-pole shifts, optionally scaled with
    the tuba's pitch (f0 / 55 Hz); L up / R down or both one way; 12 Hz DC blocker. The
    `shift` mod inlet adds mod_depth Hz (before the taper). */
class BodeShifter final : public StereoFxBlock
{
public:
    enum Param { shiftHz, f0Track, upDownStereo, mix, modDepth };

protected:
    const char* familyName() const override { return "Freq Shifter"; }
    const char* variantName() const override { return "Bode SSB"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "shift"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<HilbertPair, 2> hilbert;
    std::array<double, 2> dcX {}, dcY {};
    double phase = 0.0, smoothF0 = 55.0, trackK = 0.0, dcCoeff = 0.998;
};

/** Freq Shifter Space shift (ssb_space_shift [5]; Wardle DAFx-98, Esqueda et al. DAFx-15):
    the shift is a 5-limit fraction of the tuba's pitch (f0/4 .. 3f0/4), so the fundamental
    stays in key while the partials go bell-like; up or down (as the source, up moves twice
    the fraction), glide, and tanh feedback for barber-pole sidebands. The `shift` mod inlet
    adds mod_depth Hz. */
class SpaceShifter final : public StereoFxBlock
{
public:
    enum Param { interval, direction, glide, feedback, mix, outGainDb, modDepth };

protected:
    const char* familyName() const override { return "Freq Shifter"; }
    const char* variantName() const override { return "Space shift"; }
    bool followsPitch() const override { return true; }
    const char* modInletName() const override { return "shift"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<HilbertPair, 2> hilbert;
    std::array<double, 2> dcX {}, dcY {}, fb {};
    double phase = 0.0, f0Hold = 55.0, shiftSmooth = 27.5, dcCoeff = 0.998;
};

} // namespace tubarig
