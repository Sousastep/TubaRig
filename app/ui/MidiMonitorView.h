// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app/io/MidiDevices.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** Below the gamepad view (PLAN_MIDI_OSC.md): every open MIDI device, its name and its last
    messages as text, incoming ("in") and outgoing ("out"). Hidden in Split view, like the
    gamepad view. Reads MidiDevices on the main thread. */
class MidiMonitorView final : public yup::Component
{
public:
    explicit MidiMonitorView (const MidiDevices& devices);

    /** The height it needs for its devices (0 = none open). */
    float getPreferredHeight() const;

    void paint (yup::Graphics& g) override;

    static constexpr float headerHeight = 18.0f, lineHeight = 13.0f, gap = 8.0f;

private:
    const MidiDevices& devices;
};

} // namespace tubarig
