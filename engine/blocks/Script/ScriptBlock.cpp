// SPDX-License-Identifier: GPL-2.0-or-later
#include "ScriptBlock.h"

#include <cstring>

namespace tubarig
{

BlockInfo ScriptBlock::info() const
{
    BlockInfo i;
    i.type = "Script";
    i.inputs = { { "in" }, PortSpec::sidechainInput ("sidechain"), PortSpec::modulation ("mod"), PortSpec::pitchInput() };
    // As wide as its input, unless the script makes stereo of it
    const bool wide = script != nullptr && script->ok && script->outputs == 2;
    i.outputs = { { "out", wide ? 2 : PortSpec::autoChannels } };
    if (script != nullptr && script->ok)
        i.params = script->params;
    i.tailPolicy = TailPolicy::ringOut;
    i.latencyMeasurable = false;
    return i;
}

void ScriptBlock::setScript (const std::string& text)
{
    source = text;
    script = nullptr;
    problem.clear();
    if (! source.empty())
    {
        if (auto* host = ScriptHost::current())
        {
            script = host->describe (source);
            problem = script->firstError();
        }
        else
        {
            problem = "no scripts run here";
        }
    }
    initialise();  // the params are the script's
}

std::string ScriptBlock::scriptProblem() const
{
    if (! problem.empty() || instance == nullptr || ! instance->hasBroken())
        return problem;
    return "it put out something that is no number (a division by zero?) and was restarted";
}

void ScriptBlock::prepare (double sampleRate, int maxBlockSize)
{
    instance = nullptr;
    auto* host = ScriptHost::current();
    if (script == nullptr || ! script->ok || host == nullptr)
        return;
    values.assign (script->params.size() + 1, 0.0f);
    for (std::size_t p = 0; p < script->params.size(); ++p)
        values[p] = getParam (static_cast<int> (p));
    instance = host->make (source);
    if (instance == nullptr || ! instance->prepare (sampleRate, maxBlockSize, values.data()))
    {
        instance = nullptr;
        problem = "it can't run at this sample rate";
    }
}

void ScriptBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    if (instance == nullptr)
    {
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            std::memcpy (out.channel (ch), in.channel (ch), sizeof (float) * static_cast<std::size_t> (n));
        return;
    }

    for (std::size_t p = 0; p + 1 < values.size(); ++p)
        values[p] = getParam (static_cast<int> (p));
    const auto wired = [&audio] (int port) { return port < audio.numInputs && audio.connected[port] ? audio.inputs[port] : nullptr; };
    ScriptIO io;
    const auto* key = wired (1);
    const auto* mod = wired (2);
    for (int ch = 0; ch < 2; ++ch)
    {
        io.in[ch] = in.channel (ch);
        io.out[ch] = out.channel (ch);
        io.sidechain[ch] = key != nullptr ? key->channel (ch) : nullptr;
    }
    io.outChannels = out.getNumChannels();
    io.stereoIn = in.getNumChannels() > 1;
    io.mod = mod != nullptr ? mod->channel (0) : nullptr;
    io.values = values.data();
    io.analysis = control.analysis;
    io.tempo = control.tempo;
    io.numSamples = n;
    instance->process (io);
}

} // namespace tubarig
