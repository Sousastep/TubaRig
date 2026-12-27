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

/** The Tremolo variants' tempo sync (8d): with `sync` on, the LFO's phase comes from the
    engine's beat position, one cycle per `subdiv`, its peak (full level) on the grid; a
    subdiv change keeps the phase (rate~ off). Free (the default) runs on Rate as before. */
struct TremoloSync
{
    tempo::SyncedPhase phaser;
    bool on = false;

    void reset() noexcept { phaser.reset(); on = false; }

    void begin (float syncValue, float subdivValue, const tempo::BeatTracker& beats, double beat) noexcept
    {
        on = syncValue >= 0.5f;
        if (on)
            phaser.begin (beat, subdivisionBeats (static_cast<int> (subdivValue), beats.beatsPerBar()), tempo::SyncedPhase::off,
                          beats.tempo().barSample, beats.tempo().generation);
    }

    /** The phase 0..1 at this sample: synced from the beat (sin peaks on the grid), else free. */
    double next (double& freePhase, double rate, double sampleRate, double beat) const noexcept
    {
        if (on)
            return tempo::frac (phaser.position (beat) + 0.25);
        freePhase = tempo::frac (freePhase + rate / sampleRate);
        return freePhase;
    }
};

/** Tremolo Classic: written for TubaRig. One LFO (Shape: sine → triangle → soft square)
    dips the level by up to Depth; Spread offsets the right side's phase up to half a cycle,
    which at 100 % is an autopan (the two gains sum to one). Never louder than the input. */
class ClassicTremolo final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, shape, width, sync, subdiv };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Classic"; }
    std::vector<ParamSpec> paramSpecs() const override;
    bool latencyMeasurable() const override { return true; }
    void resetCore() noexcept override { freePhase = 0.0; lfo.reset(); }
    void beginBlock() noexcept override { lfo.begin (getParam (sync), getParam (subdiv), beats, beat); }
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    double freePhase = 0.0;
    TremoloSync lfo;
};

/** Tremolo Harmonic 2-band (harmonic_two_band_tremolo [5]; Disch & Zölzer DAFx-99, Pekonen &
    Välimäki DAFx-11): the note is split at a 5-limit multiple of the tracked pitch (two
    one-poles; the high band is the exact complement) and the two bands are gain-modulated in
    antiphase, so the note pumps low ↔ high instead of ducking. Depth 0 is the input sample
    for sample. Before the first note the split follows 55 Hz. */
class HarmonicTremolo2 final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, shape, width, split, sync, subdiv };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Harmonic 2-band"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    bool latencyMeasurable() const override { return true; }
    void resetCore() noexcept override;
    void beginBlock() noexcept override { lfo.begin (getParam (sync), getParam (subdiv), beats, beat); }
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    std::array<double, 4> lo {};  // L1, L2, R1, R2
    double freePhase = 0.0, f0 = 55.0, xo = 165.0;
    TremoloSync lfo;
};

/** Tremolo Harmonic 3-band (harmonic_triband_tremolo [4]; Disch & Zölzer DAFx-99 §5): three
    bands split at two multiples of the tracked pitch (two LR4 crossovers, the low band
    allpass-matched so the bands sum flat) breathe at three LFO phases; at Rotation 100 %
    a third of a cycle apart, so the level stays constant while the colour climbs the
    harmonic series. Sub hold spares the low band (the upper two make up the difference). */
class HarmonicTremolo3 final : public StereoFxBlock
{
public:
    enum Param { rateHz, depth, rotation, lowSplit, highSplit, subHold, sync, subdiv };

protected:
    const char* familyName() const override { return "Tremolo"; }
    const char* variantName() const override { return "Harmonic 3-band"; }
    bool followsPitch() const override { return true; }
    std::vector<ParamSpec> paramSpecs() const override;
    void resetCore() noexcept override;
    void beginBlock() noexcept override { lfo.begin (getParam (sync), getParam (subdiv), beats, beat); }
    void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept override;

private:
    struct Bands
    {
        SvfState a, b, c, d, e, f, g;
        void split (double x, const SvfCoeffs& lo, const SvfCoeffs& hi, double& low, double& mid, double& high) noexcept;
    };
    std::array<Bands, 2> bands;
    SvfCoeffs loC, hiC;
    double freePhase = 0.0, f0 = 55.0, spLo = 220.0, spHi = 440.0;
    TremoloSync lfo;
};

} // namespace tubarig
