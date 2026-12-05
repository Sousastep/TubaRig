// SPDX-License-Identifier: GPL-2.0-or-later
// Tremolo (PLAN_EFFECTS 7j). Ports from sousa_fx_generator generated_fx/ai_bass_harmonic_tremolo
// (the human's own work): harmonic_two_band_tremolo [5], harmonic_triband_tremolo [4];
// Classic / Autopan written for TubaRig. Each keeps its own LFO (PLAN_EFFECTS §6).
#pragma once

#include "engine/blocks/StereoFxBlock.h"
#include "engine/dsp/Svf.h"

#include <array>

namespace tubarig
{

/** Tremolo Classic: written for TubaRig. One LFO (Shape: sine → triangle → soft square)
    dips the level by up to Depth; Spread offsets the right side's phase up to half a cycle,
    which at 100 % is an autopan (the two gains sum to one). Never louder than the input. */
class ClassicTremolo final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, shape, width };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Classic"; }
    std::vector<ParamSpec> paramSpecs() const override;
    bool latencyMeasurable() const override { return true; }
    void resetCore() noexcept override { phase = 0.0; }
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double phase = 0.0;
};

/** Tremolo Harmonic 2-band (harmonic_two_band_tremolo [5]; Disch & Zölzer DAFx-99, Pekonen &
    Välimäki DAFx-11): the note is split at a 5-limit multiple of the tracked pitch (two
    one-poles; the high band is the exact complement) and the two bands are gain-modulated in
    antiphase, so the note pumps low ↔ high instead of ducking. Depth 0 is the input sample
    for sample. Before the first note the split follows 55 Hz. */
class HarmonicTremolo2 final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, shape, width, split };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Harmonic 2-band"; }
    std::vector<ParamSpec> paramSpecs() const override;
    bool latencyMeasurable() const override { return true; }
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<double, 4> lo {};  // L1, L2, R1, R2
    double phase = 0.0, f0 = 55.0, xo = 165.0;
};

/** Tremolo Harmonic 3-band (harmonic_triband_tremolo [4]; Disch & Zölzer DAFx-99 §5): three
    bands split at two multiples of the tracked pitch (two LR4 crossovers, the low band
    allpass-matched so the bands sum flat) breathe at three LFO phases; at Rotation 100 %
    a third of a cycle apart, so the level stays constant while the colour climbs the
    harmonic series. Sub hold spares the low band (the upper two make up the difference). */
class HarmonicTremolo3 final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, rotation, lowSplit, highSplit, subHold };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Harmonic 3-band"; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Bands
    {
        SvfState a, b, c, d, e, f, g;
        void split (double x, const SvfCoeffs& lo, const SvfCoeffs& hi, double& low, double& mid, double& high) noexcept;
    };
    std::array<Bands, 2> bands;
    SvfCoeffs loC, hiC;
    double phase = 0.0, f0 = 55.0, spLo = 220.0, spHi = 440.0;
};

} // namespace tubarig
