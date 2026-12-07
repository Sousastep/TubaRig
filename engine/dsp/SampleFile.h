// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>
#include <vector>

namespace tubarig
{

/** A sample in memory: one or two channels at its own rate. Immutable once loaded. */
struct SampleBuffer
{
    double rate = 48000.0;
    std::vector<float> left, right;  // right empty = mono

    int length() const noexcept { return static_cast<int> (left.size()); }
    bool isStereo() const noexcept { return ! right.empty(); }
    bool empty() const noexcept { return left.empty(); }
};

namespace samples
{
/** Longest sample loaded (longer files are cut, with a 5 ms fade). */
constexpr double maxSeconds = 30.0;

/** The folder "factory:" paths are relative to (the source tree's presets/samples until packaging). */
std::string factoryRoot();

/** "factory:beat_thang/kick1.wav" → an absolute path; other paths unchanged. */
std::string resolve (const std::string& path);

/** Reads a WAV file (any rate, the first two channels). Non-audio thread. Returns false (and
    sets `error`) if it can't be read; `out` is then empty. */
bool load (const std::string& path, SampleBuffer& out, std::string& error);

/** The file name shown for a path ("kick1.wav", "built-in"). */
std::string displayName (const std::string& path);
} // namespace samples

} // namespace tubarig
