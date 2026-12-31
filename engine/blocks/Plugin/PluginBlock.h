// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/PluginHost.h"

#include <mutex>

namespace tubarig
{

/** Plugin: runs one AU or VST3 effect, stereo. The plugin loads on the main thread while the block
    passes its input through, then fades in; with no host (the Pi player) it stays that way.
    Its first params are its controls (PluginControls.h): each moves the plugin's parameter it stands for. */
class PluginBlock final : public EffectNode
{
public:
    static constexpr const char* fileSlot = "plugin";

    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override {}
    float tailEstimateSeconds() const override { return 10.0f; }  // unknown: a deleted one rings this long at most
    int latencySamples() const override { return slot != nullptr ? slot->getLatency() : 0; }
    int maxLatencySamples() const override { return slot != nullptr ? PluginSlot::maxLatency : 0; }
    bool isFileMissing (int) const noexcept override;
    std::string fileWarning (int) const override;

    void setPluginState (const std::string& s) override { state = s; }
    PluginSlotPtr getPlugin() const override { return slot; }
    void adoptPlugin (PluginSlotPtr s) override { slot = std::move (s); }
    void setPluginControls (const std::string& text) override;
    bool isParamUsed (int index) const override;
    std::string paramName (int index) const override;

private:
    PluginSlotPtr slot;  // set in prepare(), before the audio thread sees the block
    std::string state;
    mutable std::mutex lock;
    std::vector<PluginControl> controls;  // the block's first params, by slot
    ChannelBuffer wet;
    LinearSmoother mix;
};

} // namespace tubarig
