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
    i.inputs = { { "in" }, PortSpec::sidechainInput ("sidechain") };
    i.outputs = { { "out", 2 } };
    i.files = { { fileSlot, "Plugin", "" } };
    static constexpr const char* help = "A control of the plugin, picked with Configure: moves its parameter, 0 to 100 % of its range.";
    static constexpr const char* names[plugincontrols::count] = { "Control 1", "Control 2", "Control 3", "Control 4", "Control 5", "Control 6", "Control 7", "Control 8",
                                                                  "Control 9", "Control 10", "Control 11", "Control 12", "Control 13", "Control 14", "Control 15", "Control 16" };
    for (int k = 0; k < plugincontrols::count; ++k)
        i.params.push_back ({ plugincontrols::paramId (k), names[k], 0.0f, 100.0f, 0.0f, Taper::linear, "%", SmoothMode::linear, 0.0f, "", nullptr, help });
    i.tailPolicy = TailPolicy::ringOut;
    i.latencyMeasurable = false;
    return i;
}

void PluginBlock::prepare (double sampleRate, int maxBlockSize)
{
    wet.allocate (2, maxBlockSize);
    mix.prepare (sampleRate, 30.0f);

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
        if (slot->setControls (controls))
            host->controlsChanged (slot);
        host->restart (slot);
    }
    else
    {
        slot = std::make_shared<PluginSlot> (*host, ref, state, sampleRate, maxBlockSize);
        slot->setControls (controls);
        host->load (slot);
    }
    // Live, the plugin comes later and fades in
    mix.reset (slot != nullptr && host->isOffline() && slot->getStatus() == PluginSlot::Status::ready ? 1.0f : 0.0f);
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
        PluginControlValues values;
        values.used = slot->usedControls();
        for (int k = 0; k < plugincontrols::count; ++k)
            values.value[k] = getParam (k) * 0.01f;
        const auto* side = audio.numInputs > 1 && audio.connected[1] ? audio.inputs[1] : nullptr;
        const float* key[] = { side != nullptr ? side->channel (0) : nullptr, side != nullptr ? side->channel (1) : nullptr };
        plugin->process (wet.channels(), side != nullptr ? key : nullptr, n, *control.tempo, values);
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

void PluginBlock::setPluginControls (const std::string& text)
{
    auto now = plugincontrols::parse (text);
    if (slot != nullptr && slot->setControls (now))
        if (auto* host = PluginHost::current())
            host->controlsChanged (slot);
    const std::lock_guard<std::mutex> guard (lock);
    controls = std::move (now);
}

bool PluginBlock::isParamUsed (int index) const
{
    const std::lock_guard<std::mutex> guard (lock);
    return index >= plugincontrols::count || std::any_of (controls.begin(), controls.end(), [index] (const auto& c) { return c.slot == index; });
}

std::string PluginBlock::paramName (int index) const
{
    const std::lock_guard<std::mutex> guard (lock);
    for (const auto& c : controls)
        if (c.slot == index && ! c.name.empty())
            return c.name;
    return EffectNode::paramName (index);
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
