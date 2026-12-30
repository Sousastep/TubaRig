// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"

#include <yup_core/yup_core.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

/** Every Rig block's levels over a region of an offline replay (`tubarig-render --take DIR
    --blocks OUT.json`, the agent's measure_blocks): what its own meters read, callback by
    callback. The input meter reads after In trim, the output meter after Out trim (a dry/wet
    block's wet outlet; of several outlets, the first). */
namespace tubarig::capture
{

struct BlockLevels
{
    struct Meter
    {
        double peak = 0.0, sumSq = 0.0;     // linear; sumSq is the mean square times the samples
        std::uint64_t samples = 0;
        double peakAt = 0.0;                // seconds: the callback the peak is in
        double firstOver = -1.0;            // seconds: the first callback at or over 0 dBFS (-1: none)
        double rms() const;
    };

    std::string id, name, type;
    std::vector<std::string> variants;      // more than one if a graph action swapped it
    bool modulator = false;                 // its output is a 0..1 control value, not a level
    Meter in, out;                          // samples 0: that meter doesn't exist (no audio inlet, no outlet)

    bool dynamics = false;                  // it reports gain reduction
    double maxReductionDb = 0.0, reductionSum = 0.0;  // each callback's largest, times its samples
    std::uint64_t reductionSamples = 0, workingSamples = 0;  // working: at least 0.5 dB
};

/** Reads the meters after each callback. Not the audio thread (an offline Engine's caller). */
class BlockLevelMeter
{
public:
    /** Seconds; `to` < 0 is the end. A callback counts if it starts inside. */
    BlockLevelMeter (double from, double to) : regionFrom (from), regionTo (to) {}

    /** After the callback of `n` samples that began at `seconds`. */
    void read (const Engine& engine, double seconds, int n);
    /** The blocks in the order they were first seen (the rig's signal order). */
    std::vector<BlockLevels> take();

private:
    const double regionFrom, regionTo;
    std::vector<BlockLevels> blocks;
    std::map<std::string, std::size_t> index;
};

/** { "blocks": [...], "over_0_db": [...], "red_light": [...] }, levels in dB (null: silent). */
yup::var toVar (const std::vector<BlockLevels>& blocks);

} // namespace tubarig::capture
