// SPDX-License-Identifier: GPL-2.0-or-later
#include "PluginBlock.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tubarig
{

BlockInfo PluginBlock::info() const
{
    BlockInfo i;
    i.type = "Plugin";
    i.inputs = { { "in" } };
    i.outputs = { { "out", 2 } };
    i.files = { { fileSlot, "Plugin", "" } };
    i.tailPolicy = TailPolicy::ringOut;
    i.latencyMeasurable = false;
    return i;
}

void PluginBlock::prepare (double sampleRate, int maxBlockSize)
{
    wet.allocate (2, maxBlockSize);
    mix.prepare (sampleRate, 30.0f);
    mix.reset (0.0f);

    auto* host = PluginHost::current();
    const auto ref = filePath (fileSlot);
    const bool same = slot != nullptr && slot->ref == ref && slot->getState() == state && slot->maxBlock == maxBlockSize
                   && std::abs (slot->sampleRate - sampleRate) < 0.5 && slot->getStatus() != PluginSlot::Status::failed;
    if (host == nullptr || ! PluginRef::isPlugin (ref))
    {
        slot = nullptr;
    }
    else if (same)
    {
        host->restart (slot);
    }
    else
    {
        slot = std::make_shared<PluginSlot> (*host, ref, state, sampleRate, maxBlockSize);
        host->load (slot);
    }
}

void PluginBlock::process (AudioPorts& audio, ControlPorts& control, int n) noexcept
{
    const auto& in = *audio.inputs[0];
    auto& out = *audio.outputs[0];
    const auto bytes = sizeof (float) * static_cast<std::size_t> (n);
    for (int ch = 0; ch < out.getNumChannels(); ++ch)
        std::memcpy (out.channel (ch), in.channel (ch), bytes);  // a mono input's channel(1) is its channel(0)
    if (slot == nullptr)
        return;

    if (auto* plugin = slot->enter())
    {
        for (int ch = 0; ch < 2; ++ch)
            std::memcpy (wet.channel (ch), in.channel (ch), bytes);
        plugin->process (wet.channels(), n, *control.tempo);
        mix.setTarget (1.0f);
        for (int i = 0; i < n; ++i)
        {
            const float m = mix.next();
            for (int ch = 0; ch < out.getNumChannels(); ++ch)
            {
                const float w = wet.channel (ch)[i];
                float& d = out.channel (ch)[i];
                d += ((std::isfinite (w) ? w : 0.0f) - d) * m;  // a plugin's NaN would stay in every filter after it
            }
        }
    }
    else
    {
        mix.reset (0.0f);
    }
    slot->leave();
}

bool PluginBlock::isFileMissing (int) const noexcept
{
    return ! filePath (fileSlot).empty() && (slot == nullptr || slot->getStatus() == PluginSlot::Status::failed);
}

std::string PluginBlock::fileWarning (int) const
{
    return slot != nullptr ? slot->getError() : std::string();
}

} // namespace tubarig
