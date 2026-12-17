// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/graph/Engine.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

/** tubarig-render's plain render: a rig (and bindings) over a WAV, offline, through the Engine
    the app runs live. Shared by `--rig ... --out` and `--analyse-fixtures`. */
struct RenderSettings
{
    std::string rigPath, bindingsPath, inPath;  // relative to the working directory
    int block = 64;
    double tailSeconds = 0.0, bpm = 120.0;
};

struct RenderResult
{
    std::string error;
    double sampleRate = 0.0;
    std::vector<std::vector<float>> in, out;  // in: padded with the tail's silence
    std::unique_ptr<tubarig::Engine> engine;  // as the render left it (meters)
    std::vector<std::pair<double, float>> notes;  // onset time, pitch 200 ms later
    unsigned onsets = 0;
};

RenderResult renderRig (const RenderSettings& settings);
