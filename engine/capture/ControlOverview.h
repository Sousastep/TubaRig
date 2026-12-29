// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/capture/TakeFormat.h"

#include <array>
#include <cstdint>
#include <vector>

namespace tubarig::capture
{

/** What the controllers did over a take, small enough to draw: the Takes window shows it under
    the dry waveform, since replay plays it too. */
struct ControlOverview
{
    struct Range
    {
        float lo = 0.0f, hi = 0.0f;
    };
    struct Column
    {
        std::array<Range, static_cast<std::size_t> (ControllerState::numAxes)> axes;  // each axis' extent
        std::uint32_t buttons = 0;  // held at any time in it
        bool midi = false;          // a MIDI message came in
    };
    std::vector<Column> columns;

    // What was used at all; a stick resting a little off centre doesn't count
    bool leftStick = false, rightStick = false, triggers = false, buttons = false, midi = false;

    static constexpr float restZone = 0.1f;
};

/** One column per samplesPerColumn samples of the take, as the waveform beside it. */
ControlOverview controlOverview (const ControlFile& control, std::uint64_t samplesPerColumn);

} // namespace tubarig::capture
