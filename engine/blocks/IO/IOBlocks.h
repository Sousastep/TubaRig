// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <yup_dsp/yup_dsp.h>

namespace tubarig
{

/** DC blocker + optional high-pass, per channel. Shared by Input and Output. */
class CleanupFilter
{
public:
    void prepare (double sampleRate, float hpfHz);
    void setHighPass (float hpfHz) noexcept;
    void reset() noexcept;
    void process (float* const* channels, int numChannels, int n) noexcept;

private:
    double sr = 48000.0;
    float currentHz = -1.0f;
    float dcR = 0.999f;
    float dcX[maxPortChannels] {}, dcY[maxPortChannels] {};
    yup::RbjFilter<float> hpf[maxPortChannels];
};

/** Input: reads one device input channel (the mic). Mono out, DC block, HPF. Its input
    meter shows the raw device signal, with the clip latch. */
class InputBlock final : public EffectNode
{
public:
    enum Param { channel, hpfHz };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    CleanupFilter cleanup;
};

/** Output: writes to two device output channels starting at first_channel. Stereo in
    (mono is duplicated), DC block, HPF. Its output meter shows what goes to the device;
    its input trim is the master level. */
class OutputBlock final : public EffectNode
{
public:
    enum Param { firstChannel, hpfHz };

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override;

private:
    CleanupFilter cleanup;
    ChannelBuffer work;
};

} // namespace tubarig
