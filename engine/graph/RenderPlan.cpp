// SPDX-License-Identifier: GPL-2.0-or-later
#include "RenderPlan.h"

#include <chrono>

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

namespace
{
void applyGains (ChannelBuffer& b, const float* g, int n) noexcept
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
    {
        float* x = b.channel (ch);
        for (int i = 0; i < n; ++i)
            x[i] *= g[i];
    }
}

/** Multiplies b by the envelope (clears it once a fade-out is over). */
void applyEnvelope (const SwapEnvelope& env, ChannelBuffer& b, float* gains, int n) noexcept
{
    if (! env.active())
        return;
    if (env.done())
    {
        if (! env.fadesIn())
            b.clear (n);
        return;
    }
    env.fill (gains, n);
    applyGains (b, gains, n);
}
} // namespace

void RenderPlan::process (DeviceIO& device, int n, const AnalysisContext& analysis, const TempoContext& tempo, TempoCommandSink* tempoSink, const MidiInBatch* midi) noexcept
{
    ControlPorts control;
    control.analysis = &analysis;
    control.tempo = &tempo;
    float* g = gains.data();

    for (auto& step : steps)
    {
        if (step.ghost != nullptr && step.ghost->finished.load (std::memory_order_relaxed))
        {
            for (int p = 0; p < step.numOutputs; ++p)
                outputBuffers[static_cast<std::size_t> (step.firstOutput + p)].clear (n);
            continue;
        }

        AudioPorts ports;
        ports.device = &device;
        ports.numInputs = step.numInputs;
        ports.numOutputs = step.numOutputs;

        for (int p = 0; p < step.numInputs; ++p)
        {
            auto& port = inputPorts[static_cast<std::size_t> (step.firstInput + p)];
            port.mix.clear (n);
            bool connected = port.connected;

            for (int k = 0; k < port.numSources; ++k)
            {
                const auto& src = sources[static_cast<std::size_t> (port.firstSource + k)];
                const auto& buffer = outputBuffers[static_cast<std::size_t> (src.buffer)];
                connected = connected || (src.ghost != nullptr && ! src.ghost->finished.load (std::memory_order_relaxed));
                if (port.pitch)
                {
                    // The last note on any cord. Its env is the source's own fade-in: until that
                    // is over the cord has no note (the block holds its last one)
                    auto& note = scratch[0];
                    note.clear (n);
                    if (src.delay < 0)
                        mixInto (buffer, note, n);
                    else
                        delays[static_cast<std::size_t> (src.delay)]->process (buffer, note, n);
                    if (! src.env.active() || src.env.done())
                        for (int i = 0; i < n; ++i)
                            if (note.channel (0)[i] > 0.0f)
                                port.mix.channel (0)[i] = note.channel (0)[i];
                    continue;
                }
                const bool faded = src.env.active() && ! src.env.done();
                const bool silenced = src.env.active() && src.env.done() && ! src.env.fadesIn();

                // A delay keeps running even when silenced, so its history stays continuous
                auto& dest = faded || silenced ? scratch[port.mix.getNumChannels() - 1] : port.mix;
                if (&dest != &port.mix)
                    dest.clear (n);

                if (src.delay < 0)
                {
                    if (! silenced)
                        mixInto (buffer, dest, n);
                }
                else
                {
                    delays[static_cast<std::size_t> (src.delay)]->process (buffer, dest, n);
                }

                if (faded)
                {
                    src.env.fill (g, n);
                    applyGains (dest, g, n);
                    mixInto (dest, port.mix, n);
                }
            }

            if (! port.pitch)
                applyEnvelope (step.inEnv, port.mix, g, n);
            if (step.numOutputs == 0)
                applyEnvelope (step.outEnv, port.mix, g, n);

            ports.inputs[p] = &port.mix;
            ports.connected[p] = connected;
        }

        for (int p = 0; p < step.numOutputs; ++p)
            ports.outputs[p] = &outputBuffers[static_cast<std::size_t> (step.firstOutput + p)];

        const auto t0 = std::chrono::steady_clock::now();
        control.tempoSink = step.ghost == nullptr ? tempoSink : nullptr;  // an outgoing block never moves the clock
        control.midi = midi;
        control.outgoing = step.ghost != nullptr;
        step.node->processNode (ports, control, n);
        step.node->addCost (static_cast<double> (std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now() - t0).count()), n);

        for (int p = 0; p < step.numOutputs; ++p)
            applyEnvelope (step.outEnv, *ports.outputs[p], g, n);

        if (step.ghost != nullptr)
            step.ghost->afterProcess (ports.outputs, step.numOutputs, n);
    }

    clock.advance (n);
}

} // namespace tubarig
