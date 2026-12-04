// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <algorithm>
#include <cmath>

namespace tubarig
{

/** Gain: one smoothed gain in dB. Mono or stereo (follows its input). Its `mod` inlet
    (0..1) adds mod_db x mod to the gain in dB: a VCA for an LFO (tremolo) or an Envelope
    Follower (ducking, swell), with mod_db < 0 turning the gain down as the mod rises. */
class GainBlock final : public EffectNode
{
public:
    enum Param { gainDb, modDb };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    LinearSmoother gain, modDepth;
};

} // namespace tubarig
