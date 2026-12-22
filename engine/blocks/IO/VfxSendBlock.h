// SPDX-License-Identifier: GPL-2.0-or-later
// VFX Send (PLAN_VFX §4), written for TubaRig: a signal of the Rig for the visuals to follow.
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/VisualSource.h"

#include <atomic>
#include <vector>

namespace tubarig
{

/** VFX Send: hands one 0..1 signal to the visuals. The block's name (Cmd+R) says which.

    Two inlets, because audio and modulation cords differ: `mod` is sent as it is; the level of
    `audio` is measured: the louder channel's RMS over 55 ms, Floor..Top dB mapped to 0..1, then
    smoothed by Attack and Release (one-poles). The defaults are SousaVFX's drum envelope. All
    that is wired adds up, limited to 0..1. No outlet, no latency, nothing changes in the sound.

    The level is measured every 8 samples (counted by the block, so the block size doesn't
    matter); the smoothing runs on every sample. `active` off sends 0 (a 20 ms fade). */
class VfxSendBlock final : public EffectNode, public VisualSource
{
public:
    enum Param { active, floorDb, topDb, attackMs, releaseMs };

    static constexpr double rmsSeconds = 0.055;
    static constexpr int measureEvery = 8;

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

    float getVisualValue() const noexcept override { return value.load (std::memory_order_relaxed); }

    /** The values of the last block, one per sample (audio thread, tests). */
    const float* getBlockValues() const noexcept { return out.channel (0); }

private:
    double sr = 48000.0;
    std::vector<float> squares;     // the RMS window
    std::size_t squarePos = 0;
    double sum = 0.0, freshSum = 0.0;  // the window's sum, and the same summed anew since squarePos was 0
    int measureIn = 0;
    double level = 0.0, env = 0.0;  // measured 0..1; smoothed
    LinearSmoother activeSmooth;
    ChannelBuffer out;
    std::atomic<float> value { 0.0f };
};

} // namespace tubarig
