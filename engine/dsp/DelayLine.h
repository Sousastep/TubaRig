// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/ChannelBuffer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace tubarig
{

/** Power-of-two circular buffer per channel with a cubic (Hermite) fractional read.
    allocate() on a non-audio thread; the rest is real-time safe. */
class DelayLine
{
public:
    void allocate (int maxDelaySamples)
    {
        int size = 16;
        while (size < maxDelaySamples + 8)
            size <<= 1;
        mask = size - 1;
        for (auto& b : buffers)
            b.assign (static_cast<std::size_t> (size), 0.0f);
        writePos = 0;
    }

    void clear() noexcept
    {
        for (auto& b : buffers)
            std::fill (b.begin(), b.end(), 0.0f);
        writePos = 0;
    }

    /** The sample written `delay` samples before position writePos + offset (delay >= 2 + offset). */
    float read (int ch, int offset, double delay) const noexcept
    {
        const double pos = static_cast<double> (writePos + offset) - delay;
        const double whole = std::floor (pos);
        const float t = static_cast<float> (pos - whole);
        const int i = static_cast<int> (whole);
        const auto& b = buffers[ch];
        const float xm1 = b[static_cast<std::size_t> ((i - 1) & mask)];
        const float x0 = b[static_cast<std::size_t> (i & mask)];
        const float x1 = b[static_cast<std::size_t> ((i + 1) & mask)];
        const float x2 = b[static_cast<std::size_t> ((i + 2) & mask)];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }

    /** A longer FIR read: taps[N/2 - 1] sits on the sample exactly `whole` before position
        writePos + offset, the later taps on newer samples (whole > N/2). */
    template <std::size_t N>
    double readTaps (int ch, int offset, int whole, const std::array<double, N>& taps) const noexcept
    {
        const auto& b = buffers[ch];
        const int first = writePos + offset - whole - (static_cast<int> (N) / 2 - 1);
        double y = 0.0;
        for (std::size_t k = 0; k < N; ++k)
            y += taps[k] * static_cast<double> (b[static_cast<std::size_t> ((first + static_cast<int> (k)) & mask)]);
        return y;
    }

    void write (int ch, int offset, float value) noexcept
    {
        buffers[ch][static_cast<std::size_t> ((writePos + offset) & mask)] = value;
    }

    void advance (int n) noexcept { writePos = (writePos + n) & mask; }

private:
    std::vector<float> buffers[maxPortChannels];
    int mask = 15, writePos = 0;
};

/** Dry/wet law shared by Delay and Reverb: dry stays at unity up to 50 %, wet reaches
    unity at 50 %. */
inline float dryGainFor (float mix) noexcept { return std::min (1.0f, 2.0f * (1.0f - mix)); }
inline float wetGainFor (float mix) noexcept { return std::min (1.0f, 2.0f * mix); }

} // namespace tubarig
