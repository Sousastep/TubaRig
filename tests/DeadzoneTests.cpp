// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/bindings/Deadzone.h"

#include <gtest/gtest.h>

using tubarig::scaledRadialDeadzone;
using tubarig::isInDeadzone;
using tubarig::StickXY;

TEST (Deadzone, InsideDeadzoneIsZero)
{
    const auto out = scaledRadialDeadzone ({ 0.05f, -0.05f }, 0.2f);
    EXPECT_FLOAT_EQ (out.x, 0.0f);
    EXPECT_FLOAT_EQ (out.y, 0.0f);
    EXPECT_TRUE (isInDeadzone ({ 0.05f, -0.05f }, 0.2f));
}

TEST (Deadzone, EdgeRescalesToFullRange)
{
    const auto out = scaledRadialDeadzone ({ 1.0f, 0.0f }, 0.2f);
    EXPECT_NEAR (out.x, 1.0f, 1e-6f);
    EXPECT_NEAR (out.y, 0.0f, 1e-6f);
}

TEST (Deadzone, MidpointIsLinearAndKeepsDirection)
{
    // m = 0.6, dz = 0.2 -> scaled = 0.5, direction (0.6, 0.8)
    const auto out = scaledRadialDeadzone ({ 0.36f, 0.48f }, 0.2f);
    EXPECT_NEAR (out.x, 0.3f, 1e-5f);
    EXPECT_NEAR (out.y, 0.4f, 1e-5f);
    EXPECT_FALSE (isInDeadzone ({ 0.36f, 0.48f }, 0.2f));
}

TEST (Deadzone, BeyondUnitCircleClamps)
{
    const auto out = scaledRadialDeadzone ({ 1.0f, 1.0f }, 0.1f);
    EXPECT_NEAR (std::sqrt (out.x * out.x + out.y * out.y), 1.0f, 1e-5f);
}
