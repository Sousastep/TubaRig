// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "engine/core/EffectNode.h"

#include <string>
#include <vector>

namespace tubarig
{

/** Creates blocks by type and variant. Non-audio threads only. */
class BlockRegistry
{
public:
    using Factory = EffectNodePtr (*)();

    struct Entry
    {
        const char* type;
        const char* variant;  // "" = the default variant
        Factory create;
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
