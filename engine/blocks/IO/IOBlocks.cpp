// SPDX-License-Identifier: GPL-2.0-or-later
#include "IOBlocks.h"

#include <cmath>
#include <cstring>

namespace tubarig
{

//==============================================================================
void CleanupFilter::prepare (double sampleRate, float hpfHz)
{
    sr = sampleRate;
    dcR = static_cast<float> (std::exp (-2.0 * 3.141592653589793 * 5.0 / sampleRate));  // ~5 Hz DC blocker
    for (auto& f : hpf)
        f.prepare (sampleRate, 1);
    currentHz = -1.0f;
    setHighPass (hpfHz);
    reset();
}

void CleanupFilter::setHighPass (float hpfHz) noexcept
{
    if (hpfHz == currentHz)
        return;
    currentHz = hpfHz;
    if (hpfHz > 0.0f)
        for (auto& f : hpf)
            f.setParameters (yup::FilterMode::highpass, static_cast<double> (hpfHz), 0.7071, 0.0, sr);
}

void CleanupFilter::reset() noexcept
{
    for (int ch = 0; ch < maxPortChannels; ++ch)
    {
        dcX[ch] = dcY[ch] = 0.0f;
        hpf[ch].reset();
    }
}

void CleanupFilter::process (float* const* channels, int numChannels, int n) noexcept
{
    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* d = channels[ch];
        float x1 = dcX[ch], y1 = dcY[ch];
        for (int i = 0; i < n; ++i)
        {
            const float x = d[i];
            const float y = x - x1 + dcR * y1;
            x1 = x;
            y1 = y;
            d[i] = y;
        }
        dcX[ch] = x1;
        dcY[ch] = std::abs (y1) < 1.0e-20f ? 0.0f : y1;  // flush denormals

        if (currentHz > 0.0f)
            hpf[ch].processInPlace (d, n);
    }
}

//==============================================================================
BlockInfo InputBlock::info() const
{
    BlockInfo b;
    b.type = "Input";
    b.outputs = { { "out", 1 } };
    b.params = {
        { "channel", "Device input", 0.0f, 63.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, "channel" },
        { "hpf_hz", "High-pass", 0.0f, 200.0f, 20.0f, Taper::logarithmic, "Hz", SmoothMode::none, 0.0f, "hpf" },
    };
    b.tailPolicy = TailPolicy::instant;
    return b;
}

void InputBlock::prepare (double sampleRate, int)
{
    cleanup.prepare (sampleRate, getParam (hpfHz));
}

void InputBlock::reset() noexcept
{
    cleanup.reset();
}

void InputBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    auto& out = *audio.outputs[0];
    const int ch = static_cast<int> (getParam (channel));
    const auto bytes = sizeof (float) * static_cast<std::size_t> (n);

    if (audio.device != nullptr && ch < audio.device->numInputs && audio.device->inputs[ch] != nullptr)
    {
        std::memcpy (out.channel (0), audio.device->inputs[ch], bytes);
        getInputMeter().add (audio.device->inputs + ch, 1, n);
    }
    else
    {
        std::memset (out.channel (0), 0, bytes);
    }

    cleanup.setHighPass (getParam (hpfHz));
    cleanup.process (out.channels(), 1, n);
}

//==============================================================================
BlockInfo OutputBlock::info() const
{
    BlockInfo b;
    b.type = "Output";
    b.inputs = { { "in", 2 } };
    b.outputs = {};
    b.params = {
        { "first_channel", "Device outputs", 0.0f, 62.0f, 0.0f, Taper::integer, "", SmoothMode::none, 0.0f, "channel" },
        { "hpf_hz", "High-pass", 0.0f, 200.0f, 0.0f, Taper::logarithmic, "Hz", SmoothMode::none, 0.0f, "hpf" },
    };
    b.tailPolicy = TailPolicy::instant;
    return b;
}

void OutputBlock::prepare (double sampleRate, int maxBlockSize)
{
    work.allocate (2, maxBlockSize);
    cleanup.prepare (sampleRate, getParam (hpfHz));
}

void OutputBlock::reset() noexcept
{
    cleanup.reset();
}

void OutputBlock::process (AudioPorts& audio, ControlPorts&, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    const auto bytes = sizeof (float) * static_cast<std::size_t> (n);

    for (int ch = 0; ch < 2; ++ch)
        std::memcpy (work.channel (ch), in.channel (ch), bytes);

    cleanup.setHighPass (getParam (hpfHz));
    cleanup.process (work.channels(), 2, n);
    getOutputMeter().add (work.channels(), 2, n);

    if (audio.device == nullptr)
        return;

    const int first = static_cast<int> (getParam (firstChannel));
    for (int ch = 0; ch < 2; ++ch)
    {
        const int dest = first + ch;
        if (dest < audio.device->numOutputs && audio.device->outputs[dest] != nullptr)
        {
            float* o = audio.device->outputs[dest];
            const float* w = work.channel (ch);
            for (int i = 0; i < n; ++i)
                o[i] += w[i];  // the engine clears device outputs first; several Outputs may share
        }
    }
}

} // namespace tubarig
