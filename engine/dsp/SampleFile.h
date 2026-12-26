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

/** At most this much of a folder is loaded: a folder's samples are all held in memory. */
constexpr int maxFolderFiles = 256;
constexpr std::size_t maxFolderBytes = 128u * 1024u * 1024u;

/** "builtin:" or "builtin:<sound>": a sound the block makes itself, not a file. */
bool isBuiltin (const std::string& path);

/** The WAV files directly inside a folder (hidden ones left out), by name, numbers in number
    order (kick2 before kick10). Empty if it isn't a folder. Non-audio thread. */
std::vector<std::string> listFolder (const std::string& folder);

/** Reads a WAV file (any rate, the first two channels). Non-audio thread. Returns false (and
    sets `error`) if it can't be read; `out` is then empty. */
bool load (const std::string& path, SampleBuffer& out, std::string& error);

/** The name shown for a path ("kick1.wav", a folder's name, "built-in kick"). */
std::string displayName (const std::string& path);
} // namespace samples

} // namespace tubarig
