// SPDX-License-Identifier: GPL-2.0-or-later
#include "CanvasBiome.h"
#include "DraftingBiome.h"
#include "UnderpassBiome.h"

namespace tubarig
{

std::unique_ptr<CanvasBiome> createCanvasBiome (biome::Id id)
{
    switch (id)
    {
        case biome::Id::drafting: return std::make_unique<DraftingBiome>();
        case biome::Id::underpass: return std::make_unique<UnderpassBiome>();
        case biome::Id::pd:
        case biome::Id::cutPaper:
        case biome::Id::nightGarden:
        case biome::Id::loom: break;
    }
    return nullptr;  // PD, or not built yet
}

} // namespace tubarig
