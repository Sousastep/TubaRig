// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/BlockRegistry.h"
#include "engine/tempo/TempoClock.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace tubarig::test
{

/** Runs one node directly (no Input/Output blocks), mono. */
class NodeRunner
{
public:
    NodeRunner (const char* type, const char* variant, std::vector<std::pair<const char*, float>> params, double sr, int maxBlock, int outChannels = 1)
        : maxBlockSize (maxBlock)
    {
        node = BlockRegistry::getInstance().create (type, variant);
        EXPECT_NE (node, nullptr);
        for (const auto& [id, value] : params)
        {
            const int index = node->findParam (id);
            EXPECT_GE (index, 0) << id;
            node->setParam (index, value);
        }
        node->prepareNode (sr, maxBlock);
        tempoClock.prepare (sr);
        inBuf.allocate (1, maxBlock);
        modBuf.allocate (1, maxBlock);
        outBuf.allocate (outChannels, maxBlock);
        monitorBuf.allocate (2, maxBlock);
        extraBufs.resize (node->getInfo().outputs.size() > 1 ? node->getInfo().outputs.size() - 1 : 0);
        for (auto& b : extraBufs)
            b.allocate (outChannels, maxBlock);
    }

    std::vector<float> run (const std::vector<float>& input)
    {
        std::vector<float> out (input.size());
        right.assign (input.size(), 0.0f);
        monitorOut.assign (input.size(), 0.0f);
        monitorRight.assign (input.size(), 0.0f);
        extra.assign (extraBufs.size(), std::vector<float> (input.size()));
        ControlPorts control;
        control.analysis = &analysis;
        for (std::size_t pos = 0; pos < input.size(); pos += static_cast<std::size_t> (maxBlockSize))
        {
            const int n = static_cast<int> (std::min<std::size_t> (static_cast<std::size_t> (maxBlockSize), input.size() - pos));
            std::copy_n (input.data() + pos, n, inBuf.channel (0));
            AudioPorts audio;
            DeviceIO device;
            monitorBuf.clear (n);
            device.monitor = &monitorBuf;
            audio.device = &device;
            audio.inputs[0] = &inBuf;
            audio.numInputs = 1;
            if (! mod.empty())
            {
                std::copy_n (mod.data() + pos, n, modBuf.channel (0));
                audio.inputs[1] = &modBuf;
                audio.numInputs = 2;
            }
            audio.outputs[0] = &outBuf;
            audio.numOutputs = 1;
            for (std::size_t p = 0; p < extraBufs.size(); ++p)
                audio.outputs[p + 1] = &extraBufs[p];
            audio.numOutputs = 1 + static_cast<int> (extraBufs.size());
            lastTempo = tempoClock.advance (n);
            control.tempo = &lastTempo;
            node->processNode (audio, control, n);
            for (std::size_t p = 0; p < extraBufs.size(); ++p)
                std::copy_n (extraBufs[p].channel (0), n, extra[p].data() + pos);
            std::copy_n (outBuf.channel (0), n, out.data() + pos);
            std::copy_n (outBuf.channel (1), n, right.data() + pos);
            std::copy_n (monitorBuf.channel (0), n, monitorOut.data() + pos);
            std::copy_n (monitorBuf.channel (1), n, monitorRight.data() + pos);
        }
        return out;
    }

    EffectNode& get() { return *node; }
    void set (const char* id, float value) { node->setParam (node->findParam (id), value); }

    std::vector<float> right;  // output channel 1 of the last run (= channel 0 if mono)
    std::vector<std::vector<float>> extra;  // channel 0 of output ports 1, 2, ... of the last run
    const std::vector<float>& modOut() const { return extra.at (0); }  // output port 1
    std::vector<float> monitorOut, monitorRight;  // the monitor bus (DeviceIO::monitor) of the last run, L and R
    std::vector<float> mod;    // if set (as long as the input): fed to input port 1 (a mod inlet)
    AnalysisContext analysis;  // every block sees this
    /** Advanced per block like the Engine's (120 BPM, 4/4, playing, from beat 0 at
        construction); set the tempo with tempoClock.setBpm() etc. before run(). It carries on
        across run() calls. */
    TempoClock tempoClock;
    TempoContext lastTempo;  // the context of the last block run

private:
    EffectNodePtr node;
    ChannelBuffer inBuf, modBuf, outBuf, monitorBuf;
    std::vector<ChannelBuffer> extraBufs;
    int maxBlockSize;
};

} // namespace tubarig::test
