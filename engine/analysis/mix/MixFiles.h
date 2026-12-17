// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/analysis/mix/MixJson.h"

#include <optional>
#include <string>
#include <vector>

/** Reading audio to analyse and writing an analysis with its pictures. */
namespace tubarig::mix
{

struct AudioRegion
{
    double sampleRate = 0.0;
    int fileChannels = 0;
    double fileSeconds = 0.0;
    double fromSeconds = 0.0, toSeconds = 0.0;
    std::vector<std::vector<float>> channels;  // the region: up to two channels from firstChannel
};

/** A WAV (any PCM or float), or on macOS anything CoreAudio reads (AIFF, CAF, M4A, MP3).
    `to` < 0 means the end. */
std::optional<AudioRegion> readAudioRegion (const std::string& path, double from, double to, int firstChannel, std::string& error);

/** Cuts [from, to) seconds (to < 0: the end) out of whole channels, two at most from
    firstChannel. */
AudioRegion cutRegion (const std::vector<std::vector<float>>& channels, double sampleRate, double from, double to, int firstChannel);

/** Writes the JSON and, beside it, <stem>.spectrogram.png, <stem>.spectrum.png (an overlay with
    `overlay` when given) and <stem>.envelopes.png, where <stem> is the JSON's name without
    ".json". Sets the analysis' picture paths (file names, relative to the JSON). */
bool writeAnalysis (Analysis& analysis, const std::string& jsonPath, const SpectrumSummary* overlay, std::string& error);

} // namespace tubarig::mix
