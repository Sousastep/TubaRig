// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace tubarig
{

inline constexpr int maxPortChannels = 2;

/** Preallocated planar audio buffer of 1 or 2 channels. Allocates only in allocate(). */
class ChannelBuffer
{
public:
    ChannelBuffer() = default;
    ChannelBuffer (const ChannelBuffer&) = delete;  // pointers refer to own storage
    ChannelBuffer& operator= (const ChannelBuffer&) = delete;
    ChannelBuffer (ChannelBuffer&&) noexcept = default;  // heap storage moves with its pointers
    ChannelBuffer& operator= (ChannelBuffer&&) noexcept = default;

    void allocate (int channels, int maxSamples)
    {
        numChannels = std::clamp (channels, 1, maxPortChannels);
        capacity = std::max (1, maxSamples);
        storage.assign (static_cast<std::size_t> (numChannels * capacity), 0.0f);
        for (int ch = 0; ch < maxPortChannels; ++ch)
            pointers[static_cast<std::size_t> (ch)] = storage.data() + static_cast<std::ptrdiff_t> (std::min (ch, numChannels - 1) * capacity);
    }

    int getNumChannels() const noexcept { return numChannels; }
    int getCapacity() const noexcept { return capacity; }

    float* channel (int ch) noexcept { return pointers[static_cast<std::size_t> (ch)]; }
    const float* channel (int ch) const noexcept { return pointers[static_cast<std::size_t> (ch)]; }
    float* const* channels() noexcept { return pointers.data(); }

    void clear (int n) noexcept
    {
        for (int ch = 0; ch < numChannels; ++ch)
            std::memset (channel (ch), 0, sizeof (float) * static_cast<std::size_t> (n));
    }

private:
    std::vector<float> storage;
    std::array<float*, maxPortChannels> pointers {};
    int numChannels = 0;
    int capacity = 0;
};

} // namespace tubarig
