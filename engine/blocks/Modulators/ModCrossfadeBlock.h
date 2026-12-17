// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

namespace tubarig
{

/** Mod Crossfade (Modulators, no variant): a straight blend of two modulation signals,
    a × (1 − p) + b × p, kept within 0..1. p is Position (0 % = A, 100 % = B) plus the `pos`
    inlet when wired, clamped to 0..1, then glided: critically damped (two equal one-poles in
    series, so a move never overshoots and its slope never steps), coming within 1 % of where it
    is going in Glide and landing exactly. Bind a held button to Position (normalized) to switch
    from one modulator to the other while it's held. */
class ModCrossfadeBlock final : public EffectNode
{
public:
    enum Param { position, glideMs };
    static constexpr float minGlideMs = 5.0f, maxGlideMs = 2000.0f, defaultGlideMs = 50.0f;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    /** The glided position (0 = A, 1 = B), for tests. */
    double getPosition() const noexcept { return glideB; }

private:
    double sr = 48000.0, glideA = 0.0, glideB = 0.0;
};

} // namespace tubarig
