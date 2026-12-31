// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"
#include "engine/core/ScriptHost.h"

namespace tubarig
{

/** Script: an effect written in YDSP, compiled when the rig loads or the text changes. Its source is
    in the rig (a node's `script`), and its params are those the source declares. With no source, a
    source that doesn't compile or no compiler (the Pi player) it passes its input through. */
class ScriptBlock final : public EffectNode
{
public:
    BlockInfo info() const override;
    void prepare (double sampleRate, int maxBlockSize) override;
    void process (AudioPorts& audio, ControlPorts& control, int numSamples) noexcept override;
    void reset() noexcept override {}
    float tailEstimateSeconds() const override { return 10.0f; }  // unknown: a deleted one rings this long at most
    int latencySamples() const override { return instance != nullptr ? script->latency : 0; }

    void setScript (const std::string& source) override;
    std::string getScript() const override { return source; }
    std::string scriptProblem() const override;

private:
    std::string source, problem;
    std::shared_ptr<const ScriptInfo> script;
    std::unique_ptr<ScriptInstance> instance;  // set in prepare(), before the audio thread sees the block
    std::vector<float> values;
};

} // namespace tubarig
