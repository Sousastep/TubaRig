// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

namespace tubarig
{

/** Gain: one smoothed gain in dB. Mono or stereo (follows its input). */
class GainBlock final : public EffectNode
{
public:
    enum Param { gainDb };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    LinearSmoother gain;
};

} // namespace tubarig
