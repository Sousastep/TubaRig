// SPDX-License-Identifier: GPL-2.0-or-later
#include "GainBlock.h"

namespace tubarig
{

BlockInfo GainBlock::info() const
{
    BlockInfo b;
    b.type = "Gain";
    b.inputs = { { "in", PortSpec::autoChannels }, PortSpec::modulation ("mod") };
    b.outputs = { { "out", PortSpec::autoChannels } };
    b.params = { silentAtMin ({ "gain_db", "Gain", -60.0f, 24.0f, 0.0f, Taper::decibels, "dB", SmoothMode::linear, 20.0f, "gain" }),
                 { "mod_db", "Mod depth", -60.0f, 24.0f, 0.0f, Taper::linear, "dB", SmoothMode::linear, 20.0f, "mod_depth" } };
    b.tailPolicy = TailPolicy::instant;
    return b;
}

void GainBlock::prepare (double sampleRate, int)
{
    gain.prepare (sampleRate, 20.0f);
    modDepth.prepare (sampleRate, 20.0f);
    reset();
}

void GainBlock::reset() noexcept
{
    gain.reset (dbToGainOrOff (getParam (gainDb)));
    modDepth.reset (getParam (modDb));
}

void GainBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    gain.setTarget (dbToGainOrOff (getParam (gainDb)));
    modDepth.setTarget (getParam (modDb));

    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const int channels = out.getNumChannels();
    const float* mod = audio.numInputs > 1 ? audio.inputs[1]->channel (0) : nullptr;
    const bool modulated = mod != nullptr && (modDepth.isSmoothing() || modDepth.getCurrent() != 0.0f);

    for (int i = 0; i < n; ++i)
    {
        float g = gain.next();
        const float depthDb = modDepth.next();
        if (modulated)
            g *= std::pow (10.0f, 0.05f * depthDb * std::clamp (mod[i], 0.0f, 1.0f));
        for (int ch = 0; ch < channels; ++ch)
            out.channel (ch)[i] = in.channel (ch)[i] * g;
    }
}

} // namespace tubarig
