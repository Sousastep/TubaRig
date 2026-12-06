// SPDX-License-Identifier: GPL-2.0-or-later
// Reverb variants (PLAN_EFFECTS 7n). Ports from sousa_fx_generator (the human's own work):
// ai_reverb/rev_spring_dispersion_tank_v2 [5], rev_fdn4_dark_hall [4]; ai_reverb_opus/
// rev_sdn_room [5], rev_velvet_grain [5], rev_kron_cloud [5], rev_coupled_rooms [4]; and
// Airwindows VerbThic [5] / VerbTiny [5] (MIT), ported from the C++.
//
// All run inside ReverbBlock: its predelay (glides) replaces the sources' own, its mix law
// replaces their 100 % wet output, and their output gains are trim_out. Params are read once
// per block (updateCore) and glided per sample where a jump would click.
#pragma once

#include "ReverbBlock.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig
{

namespace rvb
{
/** A power-of-two ring of floats, written at one shared index. */
struct Ring
{
    std::vector<float> b;
    int mask = 0;
    void allocate (int minLen);
    void clear() noexcept { std::fill (b.begin(), b.end(), 0.0f); }
    double get (int i) const noexcept { return static_cast<double> (b[static_cast<std::size_t> (i & mask)]); }
    float& at (int i) noexcept { return b[static_cast<std::size_t> (i & mask)]; }
    /** RNBO cubicinterp read `d` samples behind write index `w`. */
    double cubic (int w, double d) const noexcept;
    double linear (int w, double d) const noexcept;
};

/** One-pole glide toward a target (per sample). */
struct Glide
{
    double v = 0.0, a = 1.0;
    void setTime (double sr, double seconds) noexcept;
    double next (double target) noexcept { return v += a * (target - v); }
};

/** Two one-pole highpasses in series (the sources' low cut). */
struct LowCut2
{
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    double run (double x, double r) noexcept;
};
} // namespace rvb

/** Reverb Spring (rev_spring_dispersion_tank_v2 [5]; Parker & Bilbao DAFx-09, Gamper et al.
    DAFx-11): one tank per side whose loop holds 12 first-order allpasses, so every echo
    chirps downward like a drip. The spring has mass: moving Spring glides, overshoots and
    bends the echoes' pitch (Elastic) and rattles the tank (Whack). Loop delay compensated,
    so Spring is the true echo spacing; DC blocker and gentle tanh in the loop. */
class SpringReverb final : public ReverbBlock
{
public:
    enum Param { springMs = numReverbParams, disperse, elastic, whack };

protected:
    const char* variantName() const override { return "Spring"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    struct Chan
    {
        rvb::Ring buf;
        std::array<double, 12> apX {}, apY {};
        double lp = 0.0, dcX = 0.0, dcY = 0.0, nPrev = 0.0;
        std::uint32_t seed = 1u;
    };
    double noise (Chan& c) noexcept;
    std::array<Chan, 2> ch {};
    rvb::Glide dispSm, dampSm;
    int wIdx = 0;
    double sr = 48000.0, springPos = 0.0, springVel = 0.0, prevTgtMs = 45.0, whackEnv = 0.0, cosWc = 1.0;
    double tgtMs = 45.0, dispT = 0.6, dampT = 3500.0, decay = 2.5, el = 0.6, whackAmt = 0.35, wid = 0.7;
    bool started = false;
};

/** Reverb Room (rev_sdn_room [5]; Fontana et al. DAFx-24, Mezza et al. DAFx-25): a shoebox
    room as a scattering delay network, one node per wall at its first-reflection point, so
    early reflections land at their true times. Decay sets the walls' absorption through
    Sabine's formula for the room (the source's absorb, 0.05..0.9); Damping is the wall
    lowpass; Width the spacing of two omni receivers. One source (the inputs summed). */
class RoomReverb final : public ReverbBlock
{
public:
    enum Param { roomM = numReverbParams, sourcePos, lowcutHz };

protected:
    const char* variantName() const override { return "Room"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    float tailEstimateSeconds() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    static double absorbFor (double room, double t60) noexcept;
    void geometry() noexcept;
    double read (int line, double d) const noexcept;
    std::vector<float> lines;
    int lineLen = 0, lineMask = 0, wIdx = 0, ctr = 0;
    std::array<double, 48> del {};
    std::array<double, 6> gS {}, nx {}, ny {}, nz {}, srcIn {};
    std::array<double, 12> gR {};
    std::array<double, 30> inc {}, wallLp {};
    rvb::LowCut2 cut;
    double sr = 48000.0, roomS = 6.0, posS = 0.5, widS = 0.8, decS = 0.35, beta = 0.83;
    double roomT = 6.0, posT = 0.5, widT = 0.8, decay = 0.35, wallHz = 5000.0, lowcut = 120.0;
    bool started = false;
};

/** Reverb Velvet (rev_velvet_grain [5]; Prawda et al. DAFx-22, Fagerström et al. DAFx-22,
    Roberts et al. DAFx-23): four extended-velvet-noise branches (sparse signed clicks,
    97-140 ms) recirculating through lowpass loops, sign-mixed into decorrelated sides.
    Each click has a random width (wider = darker). Grain: low density turns the tail into
    crackle. Rebuilding the clicks when Grain moves can tick (as in the source). */
class VelvetReverb final : public ReverbBlock
{
public:
    enum Param { grainHz = numReverbParams, lowcutHz };

protected:
    const char* variantName() const override { return "Velvet"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    void build() noexcept;
    std::array<float, 256> raw {};
    std::array<rvb::Ring, 4> grp, loop;
    std::array<double, 4> grpSum {}, loopLp {};
    std::array<std::array<int, 32>, 4> tapPos {}, tapGrp {};
    std::array<std::array<double, 32>, 4> tapGain {};
    std::array<int, 4> tapCount {}, loopLen {}, grpW {};
    std::array<double, 4> grpAw {}, loopG {};
    rvb::LowCut2 cut;
    int rawIdx = 0, gIdx = 0;
    double sr = 48000.0, grain = 400.0, builtGrain = -1.0, decay = 2.0, damp = 5000.0, lowcut = 150.0, wid = 1.0;
    double lpC = 0.5, cutR = 0.98, norm = 0.5;
};

/** Reverb Cloud (rev_kron_cloud [5]; Coppola DAFx-26, Lokki & Hiipakka DAFx-01): a 16-line
    FDN whose feedback matrix is four 2x2 rotations (a Kronecker product), swung by a slow
    LFO (Swirl), so resonances keep moving without pitch wobble. Lossless at every angle:
    Freeze holds the cloud forever (input muted, no damping). Size scales the lines. */
class CloudReverb final : public ReverbBlock
{
public:
    enum Param { freeze = numReverbParams, swirlHz, swirl, lowcutHz, size };

protected:
    const char* variantName() const override { return "Cloud"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    float tailEstimateSeconds() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    std::array<rvb::Ring, 16> lines;
    std::array<double, 16> lp {}, vec {}, rd {};
    rvb::LowCut2 cutL, cutR;
    rvb::Glide sizeSm, frzSm;
    int wIdx = 0;
    double sr = 48000.0, modPh = 0.0, decay = 12.0, damp = 6000.0, lowcut = 120.0, rate = 0.3, depth = 0.5;
    double sizeT = 1.0, frzT = 0.0, wid = 1.0;
};

/** Reverb Dark hall (rev_fdn4_dark_hall [4]; Jot's reverberator after Beltrán et al. DAFx-99,
    Dahl & Jot DAFx-00; Dattorro's input diffusers): four lines (1 : 1.31 : 1.71 : 2.13 x
    Size) under a Hadamard matrix, with a per-second-calibrated lowpass and DC blocker in
    every line: at Damping and at Low cut the tail dies an extra 45 dB/s, so the hall stays
    dark and sub-free whatever its size. Motion: slow line-length wobble. */
class DarkHallReverb final : public ReverbBlock
{
public:
    enum Param { sizeMs = numReverbParams, lowcutHz, motion };

protected:
    const char* variantName() const override { return "Dark hall"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    std::array<rvb::Ring, 4> lines;
    std::array<std::array<rvb::Ring, 4>, 2> diff;
    std::array<std::array<int, 4>, 2> diffLen {};
    std::array<double, 4> lp {}, hx {}, hy {}, b {}, r {};
    std::array<std::array<double, 4>, 2> icx {}, icy {};
    rvb::Glide sizeSm;
    int wIdx = 0, dIdx = 0, ctr = 0;
    double sr = 48000.0, modPh = 0.0, sizeT = 45.0, decay = 6.0, damp = 1500.0, lowcut = 80.0, mot = 0.3, wid = 1.0;
};

/** Reverb Coupled rooms (rev_coupled_rooms [4]; Das, Schlecht, Abel et al. DAFx-20, Cassidy
    et al. DAFx-24): a grouped FDN, a tight small room (4 lines, Small decay) spilling
    through an aperture (Coupling) into a big dark hall (4 lines, Decay, Damping): the
    double-slope decay. Diffusion is the mixing angle inside each room. */
class CoupledReverb final : public ReverbBlock
{
public:
    enum Param { smallDecayS = numReverbParams, coupling, diffusion, lowcutHz };

protected:
    const char* variantName() const override { return "Coupled rooms"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    std::array<rvb::Ring, 8> lines;
    std::array<rvb::Ring, 4> ap;
    std::array<double, 8> lp {};
    rvb::LowCut2 cutL, cutR;
    rvb::Glide cpl, dif;
    int wIdx = 0, apIdx = 0;
    double sr = 48000.0, modPh = 0.0, smallT = 0.4, decay = 6.0, damp = 2000.0, lowcut = 100.0, wid = 1.0;
    double cplT = 0.35, difT = 1.0;
};

/** Reverb Thick / Tiny (Airwindows VerbThic / VerbTiny, MIT): two 4x4 cross-coupled
    Householder grids per side (a main and a dual-mono one), undersampled by a Bezier
    reconstruction (Derez: lower = darker, longer, lo-fi) and Bezier-filtered after.
    Decay sets Replace (the loop gain, solved from the grid's mean loop length; long decays
    take in less input, as in the source), Damping the output filter's step (coarse),
    Width the source's Wider (0 = its default, 50 % = dual mono, 100 % = widest). Thick
    saturates its output (purest sine saturation); Tiny is a different grid (theatre). */
class AirwindowsVerb : public ReverbBlock
{
public:
    enum Param { derez = numReverbParams };

protected:
    explicit AirwindowsVerb (bool thick);
    const char* variantName() const override { return thick ? "Thick" : "Tiny"; }
    ParamSpec decaySpec() const override;
    void adjustCommon (std::vector<ParamSpec>& common) const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override;
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    /** One side's two 4x4 grids (main a, dual-mono b), delays A..P sharing one counter each. */
    struct Side
    {
        std::array<std::vector<double>, 16> a, b;
        std::array<int, 16> c {};
        std::array<double, 4> f {}, g {};  // the last stage's mixed outputs (feedback)
    };
    void runSide (Side& s, const std::array<std::array<int, 4>, 4>& groups, double main, double dual,
                  const std::array<double, 4>& fbMain, double& outMain, double& outDual) noexcept;
    const bool thick;
    std::array<int, 16> d {};
    Side left, right;
    std::array<double, 9> bez {}, bezF {};
    double sr = 48000.0, reg4n = 0.0547, attenuate = 0.25, derezStep = 1.0, bezTrim = 0.5, freqStep = 1.0, freqTrim = 0.5, wider = 0.0;
};

class ThickReverb final : public AirwindowsVerb
{
public:
    ThickReverb() : AirwindowsVerb (true) {}
};

class TinyReverb final : public AirwindowsVerb
{
public:
    TinyReverb() : AirwindowsVerb (false) {}
};

} // namespace tubarig
