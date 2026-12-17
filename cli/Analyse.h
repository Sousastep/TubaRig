// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/mix/MixAnalysis.h"

#include <string>

/** tubarig-render --analyse (PLAN_CAPTURE §4, 12d): measures a reference file region, a take
    (its heard.wav, or replayed with --render / --rig / --bindings) or a render, and writes the
    analysis JSON and its pictures. */
struct AnalyseArgs
{
    std::string jsonPath;       // --analyse
    std::string inPath;         // --in (a reference: WAV, AIFF ...)
    std::string takePath;       // --take
    std::string rigPath, bindingsPath, presets;  // with --take: replay with these
    bool render = false;        // --render: replay the take (else its heard.wav)
    double from = 0.0, to = -1.0;  // --from / --to, seconds
    double bpm = 0.0;           // --tempo (or --bpm); 0 = the take's, else detected
    int pair = 1;               // --pair N: channels 2N-1, 2N
    std::string overlayPath;    // --overlay OTHER.json: the spectrum picture overlays it
    std::string label;          // --label: the name in pictures and comparisons
    std::string keepPath;       // --keep OUT.wav: with a replayed take, its whole output (float32,
                                // sample-aligned with heard.wav: the Takes window's A/B, 12e)
};

int runAnalyse (const AnalyseArgs& args);

/** Analyses an Input, writes JSON and pictures, prints a summary. 0 on success. */
int analyseAndWrite (tubarig::mix::Input input, const std::string& jsonPath, const std::string& overlayPath, tubarig::mix::Analysis* result = nullptr);

/** --analyse-fixtures DIR: renders every rig in tests/fixtures/rigs over a fixture recording and
    analyses it (the 12d gate). Run from the repository root. */
int runAnalyseFixtures (const std::string& outDir);
