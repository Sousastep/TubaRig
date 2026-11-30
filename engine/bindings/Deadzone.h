// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace tubarig
{

struct StickXY
{
    float x = 0.0f;
    float y = 0.0f;
};

/** Scaled radial deadzone (PLAN.md §4.2):
    m = |v|; out = m < dz ? 0 : (v / m) * clamp ((m - dz) / (1 - dz), 0, 1).
    Real-time safe. dz is clamped to [0, 0.99]. */
inline StickXY scaledRadialDeadzone (StickXY v, float deadzone) noexcept
{
    const float dz = std::clamp (deadzone, 0.0f, 0.99f);
    const float m = std::sqrt (v.x * v.x + v.y * v.y);

    if (m < dz || m <= 0.0f)
        return {};

    const float scaled = std::clamp ((m - dz) / (1.0f - dz), 0.0f, 1.0f);
    return { v.x / m * scaled, v.y / m * scaled };
}

/** True when the stick is inside the deadzone (the Deadzone block's inDeadzone Gate). */
inline bool isInDeadzone (StickXY v, float deadzone) noexcept
{
    const float dz = std::clamp (deadzone, 0.0f, 0.99f);
    return std::sqrt (v.x * v.x + v.y * v.y) < dz;
}

} // namespace tubarig
