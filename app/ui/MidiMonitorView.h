// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/io/MidiDevices.h"
#include "shared/io/OscOutput.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** Below the gamepad view (PLAN_MIDI_OSC.md): every open MIDI device, its name and its last
    messages as text, incoming ("in") and outgoing ("out"), then each OSC destination something
    was sent to. Hidden in Split view, like the gamepad view. Main thread. */
class MidiMonitorView final : public yup::Component
{
public:
    MidiMonitorView (const MidiDevices& devices, const OscOutput& osc);

    /** The height it needs for its devices (0 = none open). */
    float getPreferredHeight() const;

    void paint (yup::Graphics& g) override;

    static constexpr float headerHeight = 18.0f, lineHeight = 13.0f, gap = 8.0f;

private:
    std::vector<const MidiDevices::MonitorDevice*> entries() const;

    const MidiDevices& devices;
    const OscOutput& osc;
};

} // namespace tubarig
