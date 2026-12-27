// SPDX-License-Identifier: GPL-2.0-or-later
// The note a pitch cord carries (PortSpec::pitchOutput / pitchInput).
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig::pitchsignal
{

/** 0..1 spans C0 to C6 (6 octaves) evenly in octaves, like a 1 V/oct pitch voltage; 0 means no
    note yet. Into an ordinary mod inlet whose depth is 6 oct, it tracks the note exactly. */
inline constexpr float lowestHz = 16.351598f;
inline constexpr float octaves = 6.0f;

inline float fromHz (float hz) noexcept
{
    return hz > 0.0f ? std::clamp (std::log2 (hz / lowestHz) / octaves, 1.0e-6f, 1.0f) : 0.0f;
}

inline float toHz (float signal) noexcept
{
    return signal > 0.0f ? lowestHz * std::exp2 (std::min (signal, 1.0f) * octaves) : 0.0f;
}

} // namespace tubarig::pitchsignal
