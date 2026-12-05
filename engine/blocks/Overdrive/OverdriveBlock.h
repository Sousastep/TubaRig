// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/RbjBand.h"
#include "SimperCore.h"
#include "TapeCore.h"

#include <yup_dsp/yup_dsp.h>

#include <cmath>

namespace tubarig
{

/** Overdrive family (PLAN.md §5). Shared signal path around a variant's nonlinear core:

        in -> pre-emphasis (high shelf +emphasis_db) -> 4x up -> core -> tone LP -> 4x down
           -> de-emphasis (the exact inverse shelf) -> mid trim (bell) -> mix with dry

    The oversampler is yup_dsp's polyphase IIR halfband (low latency); the block reports its
    latency, so parallel paths are compensated and the dry path inside the mix and the
    common bypass are delayed to match. With no clipping, emphasis cancels exactly.

    Common params (role tags shared by the variants): drive_db, emphasis_db, mid_db, mid_hz,
    tone_hz, mix, mod_db. Level is the common trim_out.

    The `drive` mod inlet (7l) adds mod_db x mod (0..1) to the drive, at audio rate: the base
    turns it into a gain per oversampled sample (driveMod, exactly 1 with nothing patched,
    interpolated between base-rate samples) and each core applies it where its own drive_db
    acts (Simper: into the diodes with its makeup; the others: on the input gain). */
class OverdriveBlock : public EffectNode
{
public:
    enum CommonParam { driveDb, emphasisDb, midDb, midHz, toneHz, mix, modDb, numOverdriveParams };

    static constexpr int oversampling = 4;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    int latencySamples() const override { return latency; }

protected:
    virtual const char* variantName() const = 0;
    virtual ParamSpec driveSpec() const = 0;
    virtual std::vector<ParamSpec> variantParams() const = 0;
    virtual void prepareCore (double oversampledRate) = 0;
    virtual void resetCore() noexcept = 0;
    /** Reads params; called once per block on the audio thread. */
    virtual void updateCore (int numOversampled) noexcept = 0;
    virtual void processCore (float* const* channels, int numChannels, int numOversampled) noexcept = 0;
    /** The core's own delay at the base rate, added to the oversampler's in the reported latency. */
    virtual int coreLatency (double /*sampleRate*/) const { return 0; }
    /** False when the core's own lowpasses (Miller capacitance, leakage, a fixed tone) lag
        the wet path by more than a sample: group delay, not latency (BlockInfo). */
    virtual bool latencyMeasurable() const { return true; }
    /** The common Tone's default (a variant whose source has its own tone lowpass). */
    virtual float toneDefaultHz() const { return 20000.0f; }

    /** The drive mod as a gain per oversampled sample of this block (valid in processCore). */
    const float* driveMod = nullptr;

private:
    static constexpr float emphasisHz = 800.0f;

    yup::HalfbandOversampler<float, oversampling> os;
    RbjBand preEmphasis, deEmphasis, midBand;
    LinearSmoother mixSmoother;
    double toneZ[maxPortChannels] {};
    double toneG = 0.5, toneTarget = 0.5, toneK = 0.0, osRate = 192000.0;
    std::vector<float> dryRing[maxPortChannels];
    std::vector<float> modGain;
    LinearSmoother modDbSmoother;
    double lastModDb = 0.0;
    int ringPos = 0, latency = 0;
};

/** Simper: op-amp + antiparallel diodes, solved per sample (Tube Screamer topology). */
class SimperOverdrive final : public OverdriveBlock
{
public:
    enum Param { gainDb = numOverdriveParams, tightHz, asym };

protected:
    const char* variantName() const override { return "Simper"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override { core.prepare (oversampledRate); }
    void resetCore() noexcept override { core.reset(); }
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;

private:
    SimperCore core;
};

/** Tape: Airwindows ToTape9. */
class TapeOverdrive final : public OverdriveBlock
{
public:
    enum Param { tilt = numOverdriveParams, shape, flutterMs, flutterHz, biasPct, headBump, headHz, clipDb };

protected:
    const char* variantName() const override { return "Tape"; }
    ParamSpec driveSpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double oversampledRate) override { core.prepare (oversampledRate); }
    void resetCore() noexcept override { core.reset(); }
    void updateCore (int numOversampled) noexcept override;
    void processCore (float* const* ch, int numCh, int n) noexcept override;
    /** ToTape9 delays its wet path by ~0.04 ms (Dubly, TapeHack2's box averages and the
        default flutter's mean offset; all scale with the rate), measured by the block
        conformance test's cross-correlation. */
    int coreLatency (double sampleRate) const override { return static_cast<int> (std::lround (0.04e-3 * sampleRate)); }

private:
    TapeCore core;
};

} // namespace tubarig
