// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/DelayLine.h"
#include "PlateCore.h"

#include <yup_audio_basics/yup_audio_basics.h>

namespace tubarig
{

/** Reverb family (PLAN.md §5): mono or stereo in, stereo out.

        in -> predelay (glides, never clicks) -> variant core (100 % wet) -> mix with dry

    Common params (role-tagged): mix, decay_s (RT60), predelay_ms, damp_hz, width. */
class ReverbBlock : public EffectNode
{
public:
    enum CommonParam { mix, decayS, predelayMs, dampHz, width, numReverbParams };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override { return getParam (decayS); }

protected:
    virtual const char* variantName() const = 0;
    virtual ParamSpec decaySpec() const = 0;
    /** A variant may change the common params' ranges and defaults (indices CommonParam). */
    virtual void adjustCommon (std::vector<ParamSpec>&) const {}
    virtual std::vector<ParamSpec> variantParams() const = 0;
    virtual void prepareCore (double sampleRate) = 0;
    virtual void resetCore() noexcept = 0;
    virtual void updateCore() noexcept = 0;
    virtual void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept = 0;

private:
    static constexpr double maxPredelayMs = 200.0;
    DelayLine predelay;
    double predelaySamples = 2.0;
    ChannelBuffer delayed, wet;
    LinearSmoother mixAmount;
};

/** Freeverb from yup_audio_basics (placeholder). decay_s maps to the comb feedback (~0.6-10 s
    RT60), damp_hz to its damping. */
class FreeverbReverb final : public ReverbBlock
{
protected:
    const char* variantName() const override { return "Freeverb"; }
    ParamSpec decaySpec() const override;
    std::vector<ParamSpec> variantParams() const override { return {}; }
    void prepareCore (double sampleRate) override;
    void resetCore() noexcept override { reverb.reset(); }
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override;

private:
    yup::Reverb reverb;
    double sr = 48000.0;
};

/** Dattorro plate. */
class PlateReverb final : public ReverbBlock
{
public:
    enum Param { diffuse = numReverbParams, wobbleMs, wobbleHz };

protected:
    const char* variantName() const override { return "Plate"; }
    ParamSpec decaySpec() const override;
    std::vector<ParamSpec> variantParams() const override;
    void prepareCore (double sampleRate) override { core.prepare (sampleRate); }
    void resetCore() noexcept override { core.reset(); }
    void updateCore() noexcept override;
    void processCore (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override
    {
        core.process (inL, inR, outL, outR, n);
    }

private:
    PlateCore core;
};

} // namespace tubarig
