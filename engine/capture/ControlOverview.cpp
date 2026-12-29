// SPDX-License-Identifier: GPL-2.0-or-later
#include "ControlOverview.h"

#include <algorithm>
#include <cmath>

namespace tubarig::capture
{

ControlOverview controlOverview (const ControlFile& control, std::uint64_t samplesPerColumn)
{
    ControlOverview result;
    std::uint64_t samples = 0;
    for (const auto& c : control.callbacks)
        samples += static_cast<std::uint64_t> (std::max (0, c.n));
    if (samples == 0 || samplesPerColumn == 0)
        return result;
    result.columns.resize (static_cast<std::size_t> ((samples + samplesPerColumn - 1) / samplesPerColumn));

    ControllerState pad;       // holds between the records that changed it
    std::size_t started = 0;   // columns before this one have their first pad
    std::uint64_t at = 0;
    for (const auto& c : control.callbacks)
    {
        if (c.pad.has_value())
            pad = *c.pad;
        if (c.n <= 0)
            continue;
        const auto first = static_cast<std::size_t> (at / samplesPerColumn);
        at += static_cast<std::uint64_t> (c.n);
        const auto last = static_cast<std::size_t> ((at - 1) / samplesPerColumn);
        for (std::size_t i = first; i <= last; ++i)
        {
            auto& column = result.columns[i];
            for (std::size_t a = 0; a < column.axes.size(); ++a)
            {
                auto& range = column.axes[a];
                range.lo = i >= started ? pad.axes[a] : std::min (range.lo, pad.axes[a]);
                range.hi = i >= started ? pad.axes[a] : std::max (range.hi, pad.axes[a]);
            }
            column.buttons |= pad.buttons;
        }
        started = last + 1;
        // Notes and controls, not the clock (0xf0 up) or a device going away (size 0)
        if (std::any_of (c.midi.begin(), c.midi.end(), [] (const MidiInRecord& m) { return m.event.size > 0 && m.event.status < 0xf0; }))
            result.columns[first].midi = result.midi = true;
    }

    const auto moved = [&] (GamepadAxis axis)
    {
        const auto a = static_cast<std::size_t> (axis);
        return std::any_of (result.columns.begin(), result.columns.end(), [a] (const ControlOverview::Column& c)
                            { return std::max (std::abs (c.axes[a].lo), std::abs (c.axes[a].hi)) > ControlOverview::restZone; });
    };
    result.leftStick = moved (GamepadAxis::leftX) || moved (GamepadAxis::leftY);
    result.rightStick = moved (GamepadAxis::rightX) || moved (GamepadAxis::rightY);
    result.triggers = moved (GamepadAxis::leftTrigger) || moved (GamepadAxis::rightTrigger);
    result.buttons = std::any_of (result.columns.begin(), result.columns.end(), [] (const ControlOverview::Column& c) { return c.buttons != 0; });
    return result;
}

} // namespace tubarig::capture
