// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderPlan.h"

namespace tubarig
{

void mixInto (const ChannelBuffer& src, ChannelBuffer& dest, int n) noexcept
{
    const int s = src.getNumChannels();
    const int d = dest.getNumChannels();

    if (s == 2 && d == 1)
    {
        const float* l = src.channel (0);
        const float* r = src.channel (1);
        float* o = dest.channel (0);
        for (int i = 0; i < n; ++i)
            o[i] += 0.5f * (l[i] + r[i]);
        return;
    }

    // Same width, or mono -> stereo (ChannelBuffer maps channel 1 of a mono buffer to channel 0)
    for (int ch = 0; ch < d; ++ch)
    {
        const float* in = src.channel (ch);
        float* o = dest.channel (ch);
        for (int i = 0; i < n; ++i)
            o[i] += in[i];
    }
}

void CompensationDelay::allocate (int channels, int delaySamples, int maxBlock)
{
    delay = delaySamples;
    size = delaySamples + maxBlock + 1;
    ring.allocate (channels, size);
    ring.clear (size);
    writePos = 0;
}

void CompensationDelay::process (const ChannelBuffer& src, ChannelBuffer& dest, int n) noexcept
{
    const int s = src.getNumChannels();
    const int d = dest.getNumChannels();

    for (int i = 0; i < n; ++i)
    {
        int readPos = writePos - delay;
        if (readPos < 0)
            readPos += size;

        for (int ch = 0; ch < s; ++ch)
            ring.channel (ch)[writePos] = src.channel (ch)[i];

        if (s == 2 && d == 1)
            dest.channel (0)[i] += 0.5f * (ring.channel (0)[readPos] + ring.channel (1)[readPos]);
        else
            for (int ch = 0; ch < d; ++ch)
                dest.channel (ch)[i] += ring.channel (std::min (ch, s - 1))[readPos];

        if (++writePos == size)
            writePos = 0;
    }
}

void RenderPlan::process (DeviceIO& device, int n) noexcept
{
    ControlPorts control;

    for (auto& step : steps)
    {
        AudioPorts ports;
        ports.device = &device;
        ports.numInputs = step.numInputs;
        ports.numOutputs = step.numOutputs;

        for (int p = 0; p < step.numInputs; ++p)
        {
            auto& port = inputPorts[static_cast<std::size_t> (step.firstInput + p)];
            port.mix.clear (n);

            for (int k = 0; k < port.numSources; ++k)
            {
                const auto& src = sources[static_cast<std::size_t> (port.firstSource + k)];
                const auto& buffer = outputBuffers[static_cast<std::size_t> (src.buffer)];
                if (src.delay < 0)
                    mixInto (buffer, port.mix, n);
                else
                    delays[static_cast<std::size_t> (src.delay)].process (buffer, port.mix, n);
            }

            ports.inputs[p] = &port.mix;
        }

        for (int p = 0; p < step.numOutputs; ++p)
            ports.outputs[p] = &outputBuffers[static_cast<std::size_t> (step.firstOutput + p)];

        step.node->processNode (ports, control, n);
    }
}

} // namespace tubarig
