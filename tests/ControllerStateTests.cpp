// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine/io/ControllerState.h"
#include "engine/io/SpscQueue.h"

#include <gtest/gtest.h>

using namespace tubarig;

namespace
{
GamepadEvent makeEvent (GamepadEvent::Kind kind, std::uint32_t id, int index = 0, float value = 0.0f)
{
    GamepadEvent e;
    e.kind = kind;
    e.deviceId = id;
    e.index = static_cast<std::uint8_t> (index);
    e.value = value;
    return e;
}
} // namespace

TEST (ControllerState, AppliesAxesAndButtonsOfActiveDeviceOnly)
{
    ControllerState s;
    s.apply (makeEvent (GamepadEvent::Kind::added, 7));
    s.apply (makeEvent (GamepadEvent::Kind::axis, 7, static_cast<int> (GamepadAxis::leftY), 0.5f));
    s.apply (makeEvent (GamepadEvent::Kind::axis, 9, static_cast<int> (GamepadAxis::leftY), -1.0f));  // other pad
    s.apply (makeEvent (GamepadEvent::Kind::buttonDown, 7, static_cast<int> (GamepadButton::south)));

    EXPECT_TRUE (s.connected);
    EXPECT_FLOAT_EQ (s.axis (GamepadAxis::leftY), 0.5f);
    EXPECT_TRUE (s.button (GamepadButton::south));

    s.apply (makeEvent (GamepadEvent::Kind::buttonUp, 7, static_cast<int> (GamepadButton::south)));
    EXPECT_FALSE (s.button (GamepadButton::south));

    s.apply (makeEvent (GamepadEvent::Kind::removed, 7));
    EXPECT_FALSE (s.connected);
    EXPECT_FLOAT_EQ (s.axis (GamepadAxis::leftY), 0.0f);
}

TEST (ControllerState, DpadEightWay)
{
    ControllerState s;
    s.apply (makeEvent (GamepadEvent::Kind::added, 1));
    EXPECT_EQ (s.dpadDirection(), 0);

    s.apply (makeEvent (GamepadEvent::Kind::buttonDown, 1, static_cast<int> (GamepadButton::dpadUp)));
    EXPECT_EQ (s.dpadDirection(), 1);
    s.apply (makeEvent (GamepadEvent::Kind::buttonDown, 1, static_cast<int> (GamepadButton::dpadRight)));
    EXPECT_EQ (s.dpadDirection(), 2);
    s.apply (makeEvent (GamepadEvent::Kind::buttonUp, 1, static_cast<int> (GamepadButton::dpadUp)));
    s.apply (makeEvent (GamepadEvent::Kind::buttonDown, 1, static_cast<int> (GamepadButton::dpadDown)));
    EXPECT_EQ (s.dpadDirection(), 4);
    s.apply (makeEvent (GamepadEvent::Kind::buttonUp, 1, static_cast<int> (GamepadButton::dpadRight)));
    s.apply (makeEvent (GamepadEvent::Kind::buttonDown, 1, static_cast<int> (GamepadButton::dpadLeft)));
    EXPECT_EQ (s.dpadDirection(), 6);
}

TEST (SpscQueue, FifoOrderAndFullDrops)
{
    SpscQueue<int, 4> q;  // holds 3
    EXPECT_TRUE (q.push (1));
    EXPECT_TRUE (q.push (2));
    EXPECT_TRUE (q.push (3));
    EXPECT_FALSE (q.push (4));

    int v = 0;
    ASSERT_TRUE (q.pop (v)); EXPECT_EQ (v, 1);
    ASSERT_TRUE (q.pop (v)); EXPECT_EQ (v, 2);
    EXPECT_TRUE (q.push (5));
    ASSERT_TRUE (q.pop (v)); EXPECT_EQ (v, 3);
    ASSERT_TRUE (q.pop (v)); EXPECT_EQ (v, 5);
    EXPECT_FALSE (q.pop (v));
}
