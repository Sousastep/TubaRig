// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/DelayLine.h"
#include "engine/dsp/RbjBand.h"

namespace tubarig
{

/** Digital delay (PLAN.md §5). The feedback loop has a high-pass, a low-pass and a peak
    limiter, so feedback above 100 % swells into a bounded self-oscillation instead of
    exploding. Freeze mutes the input to the loop and holds what is in it (feedback 100 %,
    filters out of the loop), crossfaded over 20 ms. Delay time glides (one-pole, ~80 ms),
    which repitches like tape while it moves. Mono or stereo. */
class DelayBlock final : public EffectNode
{
public:
    enum Param { timeMs, feedback, hpHz, lpHz, limitDb, freeze, mix };

    static constexpr float maxTimeMs = 2000.0f;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;
    float tailEstimateSeconds() const override;

private:
    double sr = 48000.0, timeSamples = 1000.0, timeK = 0.0;
    DelayLine line;
    RbjBand hp, lp;
    LinearSmoother feedbackGain, freezeAmount, mixAmount;
    float limiterEnv = 0.0f, limiterRelease = 0.999f;
};

} // namespace tubarig
