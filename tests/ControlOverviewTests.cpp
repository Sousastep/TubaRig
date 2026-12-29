// SPDX-License-Identifier: GPL-2.0-or-later
// The controller moves the Takes window draws under a take's waveform.

#include "engine/capture/ControlOverview.h"

#include <gtest/gtest.h>

using namespace tubarig;

namespace
{
capture::CallbackRecord callback (int n)
{
    capture::CallbackRecord c;
    c.n = n;
    return c;
}
} // namespace

TEST (ControlOverview, MovesHoldUntilTheNextRecordAndShortOnesStillShow)
{
    ControllerState pad;
    pad.connected = true;
    pad.axes[static_cast<std::size_t> (GamepadAxis::rightX)] = 0.04f;  // rests off centre

    capture::ControlFile control;
    control.callbacks.push_back (callback (100));  // column 0
    control.callbacks.back().pad = pad;
    pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = -0.5f;
    control.callbacks.push_back (callback (250));  // columns 1-3
    control.callbacks.back().pad = pad;
    pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = 0.8f;
    pad.buttons = 1u << static_cast<unsigned> (GamepadButton::east);
    control.callbacks.push_back (callback (10));  // a tap inside column 3
    control.callbacks.back().pad = pad;
    pad.axes[static_cast<std::size_t> (GamepadAxis::leftX)] = 0.0f;
    pad.buttons = 0;
    control.callbacks.push_back (callback (95));  // columns 3-4: the last one is short
    control.callbacks.back().pad = pad;
    control.callbacks.back().midi.push_back ({ 0, { 0xb0, 74, 3, 3 } });

    const auto o = capture::controlOverview (control, 100);
    ASSERT_EQ (o.columns.size(), 5u);
    const auto left = [&] (std::size_t i) { return o.columns[i].axes[static_cast<std::size_t> (GamepadAxis::leftX)]; };
    EXPECT_EQ (left (0).lo, 0.0f);
    EXPECT_EQ (left (0).hi, 0.0f);
    for (const std::size_t i : { 1u, 2u })
    {
        EXPECT_EQ (left (i).lo, -0.5f) << i;
        EXPECT_EQ (left (i).hi, -0.5f) << i;
        EXPECT_EQ (o.columns[i].buttons, 0u) << i;
    }
    EXPECT_EQ (left (3).lo, -0.5f);
    EXPECT_EQ (left (3).hi, 0.8f);
    EXPECT_NE (o.columns[3].buttons, 0u);
    EXPECT_TRUE (o.columns[3].midi);
    EXPECT_EQ (o.columns[4].buttons, 0u);
    EXPECT_FALSE (o.columns[4].midi);

    EXPECT_TRUE (o.leftStick && o.buttons && o.midi);
    EXPECT_FALSE (o.rightStick) << "resting off centre isn't a move";
    EXPECT_FALSE (o.triggers);
}

TEST (ControlOverview, NothingMovedOrNothingRecorded)
{
    capture::ControlFile control;
    EXPECT_TRUE (capture::controlOverview (control, 100).columns.empty());
    control.callbacks.push_back (callback (64));
    control.callbacks.back().midi.push_back ({ 0, { 0xf8, 0, 0, 1 } });  // MIDI clock
    control.callbacks.back().midi.push_back ({ 0, { 0, 0, 0, 0 } });     // a device unplugged
    EXPECT_TRUE (capture::controlOverview (control, 0).columns.empty());
    const auto o = capture::controlOverview (control, 100);
    EXPECT_EQ (o.columns.size(), 1u);
    EXPECT_FALSE (o.leftStick || o.rightStick || o.triggers || o.buttons || o.midi);
}
