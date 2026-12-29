// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Mossgrove (step7-codex-living-specs.md): split chestnut logs under cushion moss in a warm, uneven
// canopy of light. Cables are climbing vines: dark bark, a sunlit strand, and from close up leaves
// sized to the room around them. Step 7B (step7b-codex-ecology-spec.md): broad leaves, paired shoots
// and hanging fronds grow along both edges of every body, warm and flutter down to the bottom of the
// view; a tiny woodland squirrel explores the floor and chases them. Faces: `MossgroveFace` in
// app/ui/yui/mossgrove.yui.

#include "app/canvas/LivingBiome.h"

namespace tubarig
{

class MossgroveBiome final : public LivingBiome
{
public:
    MossgroveBiome();
    static const LivingLook& lookOf() noexcept;

protected:
    void paintFloor (const living::Field&, const living::Clock&, const living::Tiers&) const override;
    void paintMotes (const BiomeFrame&, std::span<const Mote>) const override;
    void paintFallbackOrnament (const BiomeFrame&, yup::Rectangle<float> body) const override;
    void paintEdgeAccents (const BiomeFrame&, const BoxPaintState&, float h, const living::Clock&, const living::Tiers&) const override;
    void paintSocketGlint (const BiomeFrame&, yup::Point<float> centre, bool input, float h, const living::Clock&, const living::Tiers&) const override;
    void buildTrunk (const BiomeFrame&, const Trunk&, const living::Tiers&, bool over) const override;
    void paintSprouts (const BiomeFrame&, std::span<const Strand>, const living::Clock&, const living::Tiers&) const override;
    ecology::World world() const noexcept override { return ecology::World::mossgrove; }
    void paintBackgroundLife (const BiomeFrame&, const CordGeometry&, const living::Field&, const living::Clock&, const living::Tiers&) const override;
    void paintBoxOrnaments (const BiomeFrame&, const BoxPaintState&, const living::Clock&, const living::Tiers&) const override;
};

} // namespace tubarig
