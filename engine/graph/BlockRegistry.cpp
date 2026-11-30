// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlockRegistry.h"

#include "engine/blocks/Delay/DelayBlock.h"
#include "engine/blocks/EQ/EqBlock.h"
#include "engine/blocks/Gain/GainBlock.h"
#include "engine/blocks/IO/IOBlocks.h"
#include "engine/blocks/Overdrive/OverdriveBlock.h"
#include "engine/blocks/Reverb/ReverbBlock.h"

namespace tubarig
{

namespace
{
template <typename Block>
EffectNodePtr make()
{
    return std::make_shared<Block>();
}
} // namespace

BlockRegistry& BlockRegistry::getInstance()
{
    static BlockRegistry registry;
    return registry;
}

BlockRegistry::BlockRegistry()
{
    entries = {
        { "Input", "", &make<InputBlock> },
        { "Output", "", &make<OutputBlock> },
        { "Gain", "", &make<GainBlock> },
        { "EQ", "", &make<EqBlock> },
        { "Overdrive", "Simper", &make<SimperOverdrive> },
        { "Overdrive", "Tape", &make<TapeOverdrive> },
        { "Delay", "Digital", &make<DelayBlock> },
        { "Reverb", "Plate", &make<PlateReverb> },
        { "Reverb", "Freeverb", &make<FreeverbReverb> },
    };
}

void BlockRegistry::add (Entry entry)
{
    entries.push_back (entry);
}

EffectNodePtr BlockRegistry::create (const std::string& type, const std::string& variant) const
{
    for (const auto& e : entries)
    {
        if (type == e.type && (variant.empty() || variant == e.variant))
        {
            auto node = e.create();
            node->initialise();
            return node;
        }
    }
    return nullptr;
}

} // namespace tubarig
