// SPDX-License-Identifier: GPL-2.0-or-later
// What the bell shows and when (PLAN_VFX §5): Look, Scenes, Divisions and Palette.
#pragma once

#include "engine/bindings/BindingBlock.h"

#include <array>
#include <string>
#include <vector>

namespace tubarig
{

/** Look, Scenes, Divisions, Palette, for VisualRegistry. */
std::vector<BindingRegistry::Entry> sceneEntries();

namespace scenes
{
inline constexpr int numSlots = 4, numLooks = 6;

/** Scenes' inlets, in order. */
enum Input { newSong, idle, firstSlot, firstLook = firstSlot + 2 * numSlots, idleLook = firstLook + numLooks, numInputs };

/** A slot's ticks, a bit per look: "1,3", "all" or "none" ("" = all). */
unsigned ticksFrom (const std::string& text);
std::string ticksText (unsigned ticks);

/** What a Scenes block's `showing` outlet tells the settings panel. */
struct Status
{
    int slot = 0;                             // 1..numSlots; 0 = the idle look; -1 = nothing yet
    std::array<int, numSlots> drawn {};       // each slot's look, 1..numLooks; 0 = none
};
Signal pack (const Status& status) noexcept;
Status unpack (Signal signal) noexcept;
} // namespace scenes

} // namespace tubarig
