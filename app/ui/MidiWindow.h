// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "shared/io/MidiDevices.h"

#include <yup_gui_widgets/yup_gui_widgets.h>

namespace tubarig
{

/** The MIDI... window (PLAN_MIDI_OSC.md): every MIDI input and output, each with an on/off
    switch (click a row). Devices switched on but not connected stay listed, greyed. */
class MidiWindow final : public yup::DocumentWindow
{
public:
    explicit MidiWindow (MidiDevices& devices);
    ~MidiWindow() override;

    /** The device list changed: re-read it. */
    void refresh();

    void resized() override;
    void userTriedToCloseWindow() override { setVisible (false); }

private:
    class List;
    std::unique_ptr<List> list;
};

} // namespace tubarig
