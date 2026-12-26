// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace tubarig
{

/** Random indices without duplicates, as RNBO's `urn @norepeat 1 @autoclear 1`: every index of
    [0, size) comes once per series, in random order; an empty urn refills itself, and a series
    never starts with the index the one before ended with.

    setSize() allocates; everything else is for the audio thread. The randomness comes from the
    caller (`stir`): the same values give the same draws, so a take replays exactly. */
class Urn
{
public:
    void setSize (int size)
    {
        left.resize (static_cast<std::size_t> (size));
        reset();
    }

    /** Full again, with no last draw and the generator at its start. */
    void reset() noexcept
    {
        state = 0;
        last = -1;
        fill();
    }

    /** Mixes something unpredictable (the moment of a press) into the generator. */
    void stir (std::uint64_t value) noexcept { state = mix (state ^ value); }

    /** The next index; -1 if the size is 0. */
    int draw() noexcept
    {
        if (left.empty())
            return -1;
        if (remaining == 0)
            fill();
        // A new series leaves out the last draw (unless it is all there is)
        int among = remaining;
        if (remaining == static_cast<int> (left.size()) && last >= 0 && remaining > 1)
        {
            std::swap (left[static_cast<std::size_t> (last)], left[static_cast<std::size_t> (remaining - 1)]);  // (just filled: index i is at i)
            --among;
        }
        state += 0x9e3779b97f4a7c15ull;
        const auto k = static_cast<std::size_t> (mix (state) % static_cast<std::uint64_t> (among));
        last = left[k];
        --remaining;
        left[k] = left[static_cast<std::size_t> (remaining)];
        return last;
    }

private:
    void fill() noexcept
    {
        remaining = static_cast<int> (left.size());
        for (std::size_t i = 0; i < left.size(); ++i)
            left[i] = static_cast<int> (i);
    }

    static std::uint64_t mix (std::uint64_t z) noexcept  // splitmix64
    {
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }

    std::vector<int> left;  // the first `remaining` are still in the urn
    int remaining = 0, last = -1;
    std::uint64_t state = 0;
};

} // namespace tubarig
