// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>

/** tubarig-render --bench (PLAN_PI 13a): how long each callback takes, as a share of its
    deadline (the block's own length), with the most expensive blocks and peak memory.

    It plays a take (its dry input and controller moves, its own rig unless another is given) or
    a WAV through a rig or Performance, again and again until `seconds` of audio have passed. Every
    pass starts fresh (Engine::restartFresh), so all passes do the same work on the same callback:
    the least time a callback took over the passes is its real cost, the rest is the system's
    interruptions. Other block sizes than the take's read the pad once per block, as live. */
struct BenchSettings
{
    std::string takePath, rigPath, bindingsPath, performancePath, inPath;  // relative to the working directory
    int block = 64;
    double seconds = 60.0;  // of audio
    double bpm = 0.0;       // without a take; 0 = the Performance's, else 120
    std::string swapNodes;  // block ids, comma-separated: every 5 s all go to their next variant, as Graph Actions do
    bool realtime = false;  // wait for each callback's time as an audio device would (else flat out)
};

int runBench (const BenchSettings& settings);
