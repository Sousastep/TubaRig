// SPDX-License-Identifier: GPL-2.0-or-later
// The base of the per-sample stereo-out effects (7i pitch, 7j modulation).
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/TempoSync.h"

#include <array>
#include <vector>

namespace tubarig
{

/** What the 7i and 7j blocks share: audio in, an optional `mod` inlet, stereo out, a
    base-rate per-sample tick (a mono input feeds both sides); the tuba's pitch (7b, held
    between notes; 0 before the first note), isPlaying and envelope are read once per block.
    The engine tempo (8d) is per sample: `beat` and `barPhase` are set before each tick (the
    clock's position; running on at the tempo while the transport is stopped, BeatTracker),
    `sampleIndex` is the tick's sample within the block.
    Most aren't a filtered copy of their input, so by default their latency isn't measurable
    by correlation (BlockInfo::latencyMeasurable).
    Dry/wet blocks (dryWetOutputs(): Delay variants, Granular, Octaver) have two outlets, not
    summed: port 0 `dry` (as wide as the input; dryTick() per sample, the input by default)
    and port 1 `wet` (stereo; tick()'s output). */
class StereoFxBlock : public EffectNode
{
public:
    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

protected:
    virtual const char* familyName() const = 0;
    virtual const char* variantName() const = 0;
    virtual const char* modInletName() const { return nullptr; }
    /** True if the block follows the note: it gets a `pitch` inlet, its last one (unwired, the
        engine\'s tracker feeds it; EffectNode puts either in the analysis). */
    virtual bool followsPitch() const { return false; }
    virtual std::vector<ParamSpec> paramSpecs() const = 0;
    virtual TailPolicy tailPolicy() const { return TailPolicy::crossfade; }
    virtual bool latencyMeasurable() const { return false; }
    virtual void prepareCore() {}
    virtual void resetCore() noexcept = 0;
    virtual void beginBlock() noexcept {}
    virtual void tick (double xl, double xr, double mod, double& yl, double& yr) noexcept = 0;
    virtual bool dryWetOutputs() const { return false; }
    /** A dry/wet block's dry outlet for this sample, called after tick(). */
    virtual void dryTick (double xl, double xr, double& dl, double& dr) noexcept
    {
        dl = xl;
        dr = xr;
    }

    /** Every block param, smoothed (20 ms linear; rule 2): call next (i) once per sample for
        each param the tick uses. */
    float next (int param) noexcept { return smooth[static_cast<std::size_t> (param)].next(); }

    double sr = 48000.0, pitchHz = 0.0, envelope = 0.0, confidence = 0.0;
    bool playing = false;
    double beat = 0.0, barPhase = 0.0;  // this sample's beat position and phase in the bar (0..1)
    int sampleIndex = 0;
    tempo::BeatTracker beats;  // the block's tempo (beats.tempo(), beats.beatsPerSample())

private:
    std::array<LinearSmoother, 16> smooth;
};

} // namespace tubarig
