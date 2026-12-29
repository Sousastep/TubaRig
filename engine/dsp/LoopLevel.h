// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace tubarig
{

/** The peak of what went into a delay loop over its last pass, in `parts` slices of the echo time
    (so it lets go up to one slice late). Real-time safe; one thread. */
class LoopLevel
{
public:
    void reset() noexcept
    {
        slices.fill (0.0f);
        current = 0.0f;
        count = 0;
        length = 1;
    }

    /** One sample's peak, and how long the loop is now (samples). */
    void add (double peak, double loopSamples) noexcept
    {
        if (count == 0)
            length = std::max (1, static_cast<int> (std::ceil (loopSamples / static_cast<double> (parts))));
        current = std::max (current, static_cast<float> (peak));
        if (++count < length)
            return;
        slices[pos] = current;
        pos = (pos + 1) % slices.size();
        current = 0.0f;
        count = 0;
    }

    float get() const noexcept { return std::max (current, *std::max_element (slices.begin(), slices.end())); }

private:
    static constexpr int parts = 16;
    std::array<float, parts> slices {};
    std::size_t pos = 0;
    float current = 0.0f;
    int count = 0, length = 1;
};

} // namespace tubarig
