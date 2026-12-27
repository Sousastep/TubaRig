// SPDX-License-Identifier: GPL-2.0-or-later
#include "CanvasBiome.h"
#include "CutPaperBiome.h"
#include "DraftingBiome.h"
#include "LoomBiome.h"
#include "NightGardenBiome.h"
#include "UnderpassBiome.h"

namespace tubarig
{

std::unique_ptr<CanvasBiome> createCanvasBiome (biome::Id id)
{
    switch (id)
    {
        case biome::Id::drafting: return std::make_unique<DraftingBiome>();
        case biome::Id::underpass: return std::make_unique<UnderpassBiome>();
        case biome::Id::cutPaper: return std::make_unique<CutPaperBiome>();
        case biome::Id::nightGarden: return std::make_unique<NightGardenBiome>();
        case biome::Id::loom: return std::make_unique<LoomBiome>();
        case biome::Id::pd: break;
    }
    return nullptr;  // PD
}

} // namespace tubarig
