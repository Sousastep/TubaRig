// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/bindings/BindingBlock.h"

namespace tubarig
{

/** The tempo binding blocks (PLAN_TEMPO §1.5, 8c): EngineInput, TapTempo, Subdivision, Clock,
    ControlLFO, Transport. Listed by BindingRegistry::entries() after the mini-rig blocks. */
std::vector<BindingRegistry::Entry> tempoBindingEntries();

/** The Subdivision block's tables: 0 = all, then one per SubdivisionFamily. Returns the global
    subdivision index of entry `index` of that table (clamped to the table). */
int subdivisionInTable (int table, int index) noexcept;

} // namespace tubarig
