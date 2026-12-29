// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Clearwater (step7-codex-living-specs.md): sunlit turquoise shallows, a white waterline over a
// translucent body and two hanging drops, above a moving net of caustics. Cables are currents: a
// deep channel, a bright upper caustic and lenses of foam; a covered one shows through the water.
// Step 7B (step7b-codex-ecology-spec.md): along the lower film of every body condensation gathers into
// calm beads that only now and then neck, drip and ring the water below; a tiny sunlit koi glides
// through the open shallows and darts to boop the ripples. Faces: `ClearwaterFace` in
// app/ui/yui/clearwater.yui.

#include "app/canvas/LivingBiome.h"

namespace tubarig
{

class ClearwaterBiome final : public LivingBiome
{
public:
    ClearwaterBiome();
    static const LivingLook& lookOf() noexcept;

protected:
    void paintFloor (const living::Field&, const living::Clock&, const living::Tiers&) const override;
    void paintMotes (const BiomeFrame&, std::span<const Mote>) const override;
    void paintFallbackOrnament (const BiomeFrame&, yup::Rectangle<float> body) const override;
    void paintEdgeAccents (const BiomeFrame&, const BoxPaintState&, float h, const living::Clock&, const living::Tiers&) const override;
    void paintSocketGlint (const BiomeFrame&, yup::Point<float> centre, bool input, float h, const living::Clock&, const living::Tiers&) const override;
    void buildTrunk (const BiomeFrame&, const Trunk&, const living::Tiers&, bool over) const override;
    void buildSprouts (const BiomeFrame&, const Strand&, const living::Tiers&) const override;
    ecology::World world() const noexcept override { return ecology::World::clearwater; }
    void paintBackgroundLife (const BiomeFrame&, const CordGeometry&, const living::Field&, const living::Clock&, const living::Tiers&) const override;
    void paintBoxOrnaments (const BiomeFrame&, const BoxPaintState&, const living::Clock&, const living::Tiers&) const override;
};

} // namespace tubarig
