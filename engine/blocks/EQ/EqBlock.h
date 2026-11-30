// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/dsp/RbjBand.h"

namespace tubarig
{

/** Parametric EQ (PLAN.md §5): high-pass and low-pass (12/24 dB/oct Butterworth, each with
    an on/off), low shelf, three bells and a high shelf, all RBJ biquads from yup_dsp.
    Signal order: HP, low shelf, bells 1-3, high shelf, LP. Mono or stereo. */
class EqBlock final : public EffectNode
{
public:
    enum Param
    {
        hpOn, hpHz, hp24,
        lsHz, lsGain, lsQ,
        b1Hz, b1Gain, b1Q,
        b2Hz, b2Gain, b2Q,
        b3Hz, b3Gain, b3Q,
        hsHz, hsGain, hsQ,
        lpOn, lpHz, lp24,
    };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    static constexpr int numBands = 5;  // low shelf, 3 bells, high shelf

private:
    void readTargets() noexcept;

    PassFilter hp, lp;
    RbjBand bands[numBands];
};

} // namespace tubarig
