// SPDX-License-Identifier: GPL-2.0-or-later
#include "GainBlock.h"

namespace tubarig
{

BlockInfo GainBlock::info() const
{
    BlockInfo b;
    b.type = "Gain";
    b.inputs = { { "in", PortSpec::autoChannels } };
    b.outputs = { { "out", PortSpec::autoChannels } };
    b.params = { { "gain_db", "Gain", -60.0f, 24.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "gain" } };
    b.tailPolicy = TailPolicy::instant;
    return b;
}

void GainBlock::prepare (double sampleRate, int)
{
    gain.prepare (sampleRate, 20.0f);
    gain.reset (dbToGain (getParam (gainDb)));
}

void GainBlock::reset() noexcept
{
    gain.reset (dbToGain (getParam (gainDb)));
}

void GainBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    gain.setTarget (dbToGain (getParam (gainDb)));

    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int channels = out.getNumChannels();

    for (int i = 0; i < n; ++i)
    {
        const float g = gain.next();
        for (int ch = 0; ch < channels; ++ch)
            out.channel (ch)[i] = in.channel (ch)[i] * g;
    }
}

} // namespace tubarig
