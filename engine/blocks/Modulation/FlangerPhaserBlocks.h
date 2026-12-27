// SPDX-License-Identifier: GPL-2.0-or-later
// Flanger and Phaser (PLAN_EFFECTS 7k). Ports from sousa_fx_generator (the human's own work):
// ai_flanger_phaser/flanger_through_zero_jet [5], flanger_ssb_shift [5], phaser_allpass_feedback
// [5], phaser_harmonic_track [5]; ai_freq_mod_phase_dist/barberpole_comb_ssb_flanger [4];
// ai_FMPD_opus/barberpole_comb_phaser [5]. Each keeps its own sweep (PLAN_EFFECTS §6).
#pragma once

#include "engine/blocks/Modulation/ModulationDsp.h"
#include "engine/blocks/Pitch/PitchBlocks.h"
#include "engine/blocks/StereoFxBlock.h"
#include "engine/dsp/Svf.h"

#include <array>

namespace tubarig
{

/** Flanger Through-zero (flanger_through_zero_jet [5]): two taps swept apart from one
    centre and averaged, so at the ends of the sweep they meet (the zero crossing of a tape
    flange) and the comb sweeps through it with no dry path to fight; damped feedback (the
    default −90 % is the jet); Stereo offsets the right sweep by up to half a cycle. */
class ThroughZeroFlanger final : public StereoFxBlock
{
public:
    enum Param { sweepMs, rateHz, feedback, width, toneHz };

protected:
    const char* familyName() const override { return "Flanger"; }
    const char* variantName() const override { return "Through-zero"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<modfx::CubicRing, 2> ring;
    std::array<double, 2> damp {};
    double phase = 0.0;
};

/** Flanger SSB (flanger_ssb_shift [5]): a fixed delay whose copy is single-sideband
    frequency shifted (the IIR Hilbert pair), summed with the dispersion-matched dry, so the
    comb notches march steadily up or down at the shift rate instead of sweeping back and
    forth; feedback recirculates the shifted copy through a damping lowpass. */
class SsbFlanger final : public StereoFxBlock
{
public:
    enum Param { shiftHz, direction, delayMs, feedback, toneHz };

protected:
    const char* familyName() const override { return "Flanger"; }
    const char* variantName() const override { return "SSB"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<modfx::CubicRing, 2> ring;
    std::array<HilbertPair, 2> shifter, reference;
    std::array<double, 2> damp {};
    double theta = 0.0;
};

/** Flanger Barberpole (barberpole_comb_ssb_flanger [4]; Esqueda, Välimäki & Parker DAFx-15):
    an endlessly rising (or falling: negative rate) comb. Mode blends engine A, two sawtooth
    delays half a cycle apart crossfaded so each reset is hidden, into engine B, an SSB shift
    against a warped (allpass spectral delay) copy. The centre leans half way to the tuba's
    half period once it has a pitch. Feedback through a tanh input (ADAA here). */
class BarberpoleFlanger final : public StereoFxBlock
{
public:
    enum Param { rateHz, centerMs, feedback, mode, warp, width };

protected:
    const char* familyName() const override { return "Flanger"; }
    const char* variantName() const override { return "Barberpole"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<modfx::CubicRing, 2> ring;
    std::array<HilbertPair, 2> hilbert;
    std::array<std::array<modfx::Allpass1, 6>, 2> warpAp;
    std::array<modfx::TanhAdaa, 2> sat;
    std::array<double, 2> fbState {};
    double centerMsSm = 2.2, delaySm = 105.0, phase = 0.0, rate = 0.0;
};

//==============================================================================
/** Phaser Allpass (phaser_allpass_feedback [5]; Kiiski et al.): 2–8 notches from a chain of
    identical first-order allpasses swept ± depth/2 octaves around the centre, with feedback
    around the chain; output = (dry + chain) / 2, the deepest notches; Stereo offsets the
    right sweep up to half a cycle. */
class AllpassPhaser final : public StereoFxBlock
{
public:
    enum Param { notches, centerHz, depthOct, rateHz, feedback, width };

protected:
    const char* familyName() const override { return "Phaser"; }
    const char* variantName() const override { return "Allpass"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<std::array<modfx::Allpass1, 16>, 2> ap;
    std::array<double, 2> prevChain {};
    double phase = 0.0;
};

/** Phaser Harmonic-tracked (phaser_harmonic_track [5]): notches locked onto chosen partials
    of the tracked note (the lowest, the step between them, how many, their width relative to
    f0), gliding with the pitch; a slow wobble (quarter-cycle apart L/R) moves them a little.
    Before the first note it follows 55 Hz. */
class HarmonicPhaser final : public StereoFxBlock
{
public:
    enum Param { lowestPartial, partialStep, notches, notchWidth, glideMs, depthOct, rateHz };

protected:
    const char* familyName() const override { return "Phaser"; }
    const char* variantName() const override { return "Harmonic-tracked"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<std::array<SvfState, 6>, 2> cells;
    double f0Target = 55.0, f0 = 55.0, phase = 0.0;
};

/** Phaser Barberpole comb (barberpole_comb_phaser [5]; Esqueda, Välimäki & Parker DAFx-15):
    a comb tuned to Comb ratio x the tuba's period with an SSB shift inside its feedback
    loop, so the peaks climb (or fall: negative rate) forever, in key. The loop's own phase
    delay at f0 is subtracted so it resonates exactly on the note; tuning holds while the horn
    is silent, so the tail keeps ringing on the last note; band-limited, soft-saturating
    feedback. Rate is the shift in Hz; with Sync, one cycle per Subdivision of the engine
    tempo (8d; the source's cycles per bar), in Rate's direction. */
class BarberpolePhaser final : public StereoFxBlock
{
public:
    enum Param { rateHz, combRatio, feedback, warp, width, mix, outputDb, sync, subdiv };

protected:
    const char* familyName() const override { return "Phaser"; }
    const char* variantName() const override { return "Barberpole comb"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    TailPolicy tailPolicy() const override { return TailPolicy::ringOut; }
    float tailEstimateSeconds() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<modfx::CubicRing, 2> ring;
    std::array<HilbertPair, 2> hilbert;
    std::array<std::array<modfx::Allpass1, 2>, 2> warpAp;
    std::array<modfx::OnePole, 2> hp, lp;
    double f0Held = 55.0, f0 = 55.0, delaySm = 872.0, thL = 0.0, thR = 0.0;
};

} // namespace tubarig
