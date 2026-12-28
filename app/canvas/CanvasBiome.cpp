// SPDX-License-Identifier: GPL-2.0-or-later
#include "BlackTideBiome.h"
#include "CalloutBiome.h"
#include "CanvasBiome.h"
#include "ClearwaterBiome.h"
#include "CutPaperBiome.h"
#include "CyberdeckBiome.h"
#include "DraftingBiome.h"
#include "IonKilnBiome.h"
#include "JellybeanBiome.h"
#include "LoomBiome.h"
#include "MechaHudBiome.h"
#include "MossgroveBiome.h"
#include "NightGardenBiome.h"
#include "SporeglowBiome.h"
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
        case biome::Id::mechaHud: return std::make_unique<MechaHudBiome>();
        case biome::Id::cyberdeck: return std::make_unique<CyberdeckBiome>();
        case biome::Id::callout: return std::make_unique<CalloutBiome>();
        case biome::Id::blackTide: return std::make_unique<BlackTideBiome>();
        case biome::Id::jellybean: return std::make_unique<JellybeanBiome>();
        case biome::Id::ionKiln: return std::make_unique<IonKilnBiome>();
        case biome::Id::mossgrove: return std::make_unique<MossgroveBiome>();
        case biome::Id::sporeglow: return std::make_unique<SporeglowBiome>();
        case biome::Id::clearwater: return std::make_unique<ClearwaterBiome>();
        case biome::Id::pd: break;
    }
    return nullptr;  // PD
}

} // namespace tubarig
