// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

namespace tubarig
{

/** Pitch Tracker (PLAN_EFFECTS 7b): shows the engine-wide tuba analysis (pitch, confidence,
    envelope, playing, onsets) on its box. It has no ports and no sound of its own: the
    analysis runs on the first Input block's channel whether this block exists or not. */
class PitchTrackerBlock final : public EffectNode
{
public:
    BlockInfo info() const override
    {
        BlockInfo b;
        b.type = "Pitch Tracker";
        b.tailPolicy = TailPolicy::instant;
        return b;
    }
    void prepare (double, int) override {}
    void process (AudioPorts&, ControlPorts&, int) noexcept override {}
    void reset() noexcept override {}
};

} // namespace tubarig
