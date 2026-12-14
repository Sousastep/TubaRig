// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

namespace tubarig
{

/** The MIDI binding blocks (palette section MIDI, PLAN_MIDI_OSC.md). Listed by
    BindingRegistry::entries() after the Gamepad blocks. */
std::vector<BindingRegistry::Entry> midiBindingEntries();

} // namespace tubarig
