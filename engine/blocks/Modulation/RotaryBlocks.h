// SPDX-License-Identifier: GPL-2.0-or-later
// Rotary / Vibe (PLAN_EFFECTS 7k). Ports from sousa_fx_generator generated_fx/ai_chorus (the
// human's own work): chorus_leslie_doppler_sdf [5], chorus_univibe_optical_throb [5],
// chorus_hammond_scanner_lc [4]. Each keeps its own rotor / lamp / scanner (PLAN_EFFECTS §6).
#pragma once

#include "engine/blocks/Modulation/ModulationDsp.h"
#include "engine/blocks/StereoFxBlock.h"

#include <array>

namespace tubarig
{

/** Rotary Leslie (chorus_leslie_doppler_sdf [5]; Smith et al. DAFx-02, Pekonen et al.
    DAFx-11): tube-amp growl (level-matched at −12 dBFS; ADAA here), an 800 Hz crossover,
    the treble horn as two opposite Doppler taps plus a 4-stage time-varying spectral delay,
    the bass drum as a 3-stage one, directional AM, cabinet cross-mix for width. Speed runs
    chorale (0.85 Hz) to tremolo (6.2 Hz); the horn spins up in ~0.8 s, the heavy drum in
    ~2.5 s, 0.1 Hz apart. */
class LeslieRotary final : public StereoFxBlock
{
public:
    enum Param { speed, depth, dispersion, amDepth, growlDb, width, mix };

protected:
    const char* familyName() const override { return "Rotary"; }
    const char* variantName() const override { return "Leslie"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void prepareCore() override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Side
    {
        modfx::TanhAdaa amp;
        modfx::OnePole x1, x2;
        modfx::CubicRing horn;
        std::array<modfx::Allpass1, 4> treble;
        std::array<modfx::Allpass1, 3> bass;
    };
    std::array<Side, 2> side;
    double hornHz = 1.8, drumHz = 1.7, hornPh = 0.0, drumPh = 0.0;
};

/** Rotary Univibe (chorus_univibe_optical_throb [5]; Darabundit, Wedelich & Bischoff,
    DAFx-19): four staggered phase-shift stages (one reaching into the sub-bass, the throb)
    each swept by the lamp/LDR's lopsided light curve (fast filament peak, slow CdS
    recovery), asymmetric emitter-follower saturation per stage (ADAA here); Chorus mixes the
    dry back in, Vibrato is the stages alone. */
class UnivibeRotary final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, throb, grit, width, vibrato };

protected:
    const char* familyName() const override { return "Rotary"; }
    const char* variantName() const override { return "Univibe"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Stage
    {
        modfx::TanhAdaa sat;
        double dcX = 0.0, dcY = 0.0, x1 = 0.0, y1 = 0.0;
    };
    std::array<std::array<Stage, 4>, 2> stages;
    double phase = 0.0;
};

/** Rotary Scanner (chorus_hammond_scanner_lc [4]; Werner, Dunkel & Germain, DAFx-16): the
    Hammond scanner vibrato. An 18-section dispersive LC line box (allpass + lowpass per
    section, with backward-wave ripple), read by the capacitive rotor sweeping there and back
    across its taps; Depth picks the V1 / V2 / V3 tap tables (continuous); Chorus (C1-C3)
    mixes the dry back in, Vibrato (V1-V3) is the scanner alone. */
class ScannerRotary final : public StereoFxBlock
{
public:
    enum Param { scanDepth, rateHz, cutoffHz, ripple, width, vibrato };

protected:
    const char* familyName() const override { return "Rotary"; }
    const char* variantName() const override { return "Scanner"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Line
    {
        std::array<modfx::Allpass1, 18> ap;
        std::array<double, 18> lp {};
        std::array<double, 19> node {};
    };
    double scan (const Line& line, double ph, double depthValue) const noexcept;
    std::array<Line, 2> lines;
    double phase = 0.0;
};

} // namespace tubarig
