// SPDX-License-Identifier: GPL-2.0-or-later
// Tuba Synth and PD Shaper (PLAN_EFFECTS 7o). Ports from sousa_fx_generator (the human's own
// work): ai_tuba_synth/reese_liquid_5limit [5]; ai_tuba_synth_opus/vps_liquid_orbit [5];
// ai_freq_mod_phase_dist/quadrature_chebyshev_shaper [5].
#pragma once

#include "engine/blocks/Pitch/PitchBlocks.h"

namespace tubarig
{

/** Tuba Synth Reese (reese_liquid_5limit [5]; Timoney DAFx-14, Weingartner DAFx-25): three
    polyBLEP saws on the tuba's pitch (7b, held between notes; 55 Hz before the first), the
    core at f0 and two voices at a 5-limit comma ratio r and r^2 (Detune snaps to unison,
    81/80, 128/125, 25/24 or 16/15), so the beating is a just comma beat. Stereo fans the two
    detuned voices apart. Motion sweeps the two-pole tone filter on a slow cycle (Motion rate,
    the source's free 0.12 Hz LFO; or with Sync, one cycle per Subdivision of the engine
    tempo, 8d). The voice breathes with the
    horn (its own 3 / 80 ms follower). Mix crossfades dry -> voice. */
class ReeseSynth final : public StereoFxBlock
{
public:
    enum Param { detune, motion, motionHz, toneHz, glideMs, stereo, mix, sync, subdiv };

protected:
    const char* familyName() const override { return "Tuba Synth"; }
    const char* variantName() const override { return "Reese"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    tempo::SyncedPhase motionPhase;
    bool synced = false;
    double ph1 = 0.0, ph2 = 0.0, ph3 = 0.0, f0 = 55.0, f0Hold = 55.0, lfoPh = 0.0, env = 0.0;
    double lp1L = 0.0, lp2L = 0.0, lp1R = 0.0, lp2R = 0.0, atk = 0.0, rel = 0.0;
};

/** Tuba Synth VPS orbit (vps_liquid_orbit [5]; Kleimola, Lazzarini, Timoney & Välimäki
    DAFx-11, Lazzarini et al. DAFx-09): vector phaseshaping of a phase ramp at the tuba's
    pitch: p = (d, v) bends the ramp, (0.5, 0.5) is the plain fundamental, v > 1 grows a
    formant near (2v - 1) f0 (non-integral v by the paper's two-oscillator crossfade). p
    orbits a Lissajous path (Orbit, Ratio) locked to the engine tempo (Orbit rate in
    cycles per bar, 8d). Low pitch confidence (7b) fades the voice
    back to the fundamental. Gated by its own follower; Mix crossfades dry -> voice. */
class VpsSynth final : public StereoFxBlock
{
public:
    enum Param { inflectX, inflectY, orbit, orbitRate, lissajous, toneHz, mix };

protected:
    const char* familyName() const override { return "Tuba Synth"; }
    const char* variantName() const override { return "VPS orbit"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double f0 = 55.0, f0Target = 55.0, ph = 0.0, conf = 1.0, confTarget = 1.0, env = 0.0;
    double lp1 = 0.0, lp2 = 0.0, atk = 0.0, rel = 0.0, f0Glide = 0.0, confGlide = 0.0;
};

/** PD Shaper Quadrature Chebyshev (quadrature_chebyshev_shaper [5]; Timoney, Lazzarini,
    Gibney & Pekonen DAFx-10): the analytic tuba (IIR Hilbert pair, after a warm 450 Hz
    pre-emphasis) normalised to the unit circle, then harmonics 2-6 from Chebyshev
    polynomials of the first (cos k theta) and second kind (sin k theta), so each harmonic's
    amplitude (Even, Odd, Tilt, Drive) and phase (Angle: phi_k = k x Angle) are set apart.
    Spin rotates the harmonics' phases (a barberpole swirl; turns per half bar of the
    engine tempo, 8d); Spread puts L/R in quadrature. The `phase` mod inlet x Mod depth (in pi)
    rotates the angle (the source's in3). Level restored from the analytic magnitude; output
    tanh. Base rate (the Hilbert pair is tuned for 44.1/48 kHz). Mix added. */
class QuadratureChebyshev final : public StereoFxBlock
{
public:
    enum Param { driveDb, evenPct, oddPct, tiltPct, angleDeg, spinPct, spreadPct, modDepth, mix };

protected:
    const char* familyName() const override { return "PD Shaper"; }
    const char* variantName() const override { return "Quadrature Chebyshev"; }
    const char* modInletName() const override { return "phase"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Chan
    {
        HilbertPair hilbert;
        double preLp = 0.0, env = 0.0, dcX = 0.0, dcY = 0.0;
    };
    double shape (Chan& c, double x, double baseAngle, double spinAngle, double spinSign, const double (&a)[5], double drive) noexcept;
    std::array<Chan, 2> ch {};
    double modSm = 0.0, spin = 0.0, aPre = 0.0, atk = 0.0, rel = 0.0, aMod = 0.0, dcPole = 0.0;
};

} // namespace tubarig
