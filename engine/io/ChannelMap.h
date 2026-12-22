// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <yup_core/yup_core.h>

#include <map>
#include <utility>
#include <vector>

namespace tubarig
{

/** Fits a rig's channels to another interface (the player's player.json, PLAN_PI 13d), so the rig file stays the same:

        { "outputs": { "3": 1, "4": 2 }, "inputs": { "1": 2 } }

    Channels count from 1, as printed on interfaces: the rig's outputs 3 and 4 go to the
    interface's 1 and 2, and its input 1 listens to the interface's 2. 0 = nowhere. Channels not named stay
    as they are. Outputs that meet are summed. */
class ChannelMap
{
public:
    static yup::Result parse (const yup::String& json, ChannelMap& result);

    bool isEmpty() const noexcept { return inputs.empty() && outputs.empty(); }

    /** The interface channel (from 0) of a rig channel (from 0); -1 = nowhere. */
    int outputFor (int rigChannel, int numOuts) const;
    int inputFor (int rigChannel, int numIns) const;

    /** Audio stopped: for an interface with these channels. */
    void prepare (int numIns, int numOuts, int maxBlock);

    /** Audio thread: calls process (ins, numIns, outs, numOuts) with the rig's channels (null = nowhere)
        and brings its outputs to the interface's, which it clears first. */
    template <typename Process>
    void run (const float* const* ins, float* const* outs, int n, Process&& process) noexcept
    {
        if (isEmpty())
        {
            process (ins, hardwareIns, outs, hardwareOuts);
            return;
        }
        for (std::size_t i = 0; i < inputRoutes.size(); ++i)
            rigIns[i] = inputRoutes[i] >= 0 ? ins[inputRoutes[i]] : nullptr;
        process (rigIns.data(), static_cast<int> (rigIns.size()), rigOuts.data(), static_cast<int> (rigOuts.size()));
        for (int ch = 0; ch < hardwareOuts; ++ch)
            for (int i = 0; i < n; ++i)
                outs[ch][i] = 0.0f;
        for (std::size_t c = 0; c < outputRoutes.size(); ++c)
            if (outputRoutes[c] >= 0)
                for (int i = 0; i < n; ++i)
                    outs[outputRoutes[c]][i] += rigOuts[c][i];
    }

private:
    std::map<int, int> inputs, outputs;  // rig channel -> interface channel, both from 0; -1 = nowhere

    int hardwareIns = 0, hardwareOuts = 0;
    std::vector<int> inputRoutes, outputRoutes;  // per rig channel
    std::vector<const float*> rigIns;
    std::vector<std::vector<float>> buffers;
    std::vector<float*> rigOuts;
};

} // namespace tubarig
