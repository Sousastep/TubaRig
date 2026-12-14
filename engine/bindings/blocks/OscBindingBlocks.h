// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

namespace tubarig
{

/** The OSC binding blocks (palette section OSC, PLAN_MIDI_OSC.md 10c): OSC Send. Listed by
    BindingRegistry::entries() after the MIDI blocks. */
std::vector<BindingRegistry::Entry> oscBindingEntries();

} // namespace tubarig
