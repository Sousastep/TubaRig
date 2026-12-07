// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <string>
#include <vector>

namespace tubarig
{

/** Palette sections, in display order (PLAN_EFFECTS.md §4). A block's category names one. */
inline constexpr const char* blockCategories[] = { "Utility", "Modulators", "Dynamics", "EQ & filters", "Pitch & synth",
                                                   "Modulation", "Drive", "Time & space", "Sound design", "Performance" };

/** Creates blocks by type and variant. Non-audio threads only.

    A type's variants are listed together, the default first (palette drops and an empty
    variant pick it). Experimental variants (a port the human rated below 3, PLAN_EFFECTS
    §1) go after the others and appear in the palette's Experimental section only. */
class BlockRegistry
{
public:
    using Factory = EffectNodePtr (*)();

    struct Entry
    {
        const char* type;
        const char* variant;  // "" = the type has one variant
        Factory create;
        const char* category = blockCategories[0];
        bool experimental = false;
    };

    /** The built-in blocks, plus any registered with add() (tests use this). */
    static BlockRegistry& getInstance();

    void add (Entry entry);

    /** nullptr if unknown. An empty variant picks the type's first variant. */
    EffectNodePtr create (const std::string& type, const std::string& variant) const;

    const std::vector<Entry>& getEntries() const noexcept { return entries; }

private:
    BlockRegistry();
    std::vector<Entry> entries;
};

} // namespace tubarig
