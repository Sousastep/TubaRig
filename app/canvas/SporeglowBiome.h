// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Sporeglow (step7-codex-living-specs.md): toadstools leaning over a violet cushion, lit from within,
// above pools of glowing mycelium. Cables are hyphae: a dark sheath, a pearl core and, from close up,
// side branches whose fine tips brighten as light travels down them. Only sockets make connections.
// Faces: `SporeglowFace` in app/ui/yui/sporeglow.yui.

#include "app/canvas/LivingBiome.h"

namespace tubarig
{

class SporeglowBiome final : public LivingBiome
{
public:
    SporeglowBiome();
    static const LivingLook& lookOf() noexcept;

protected:
    void paintFloor (const living::Field&, const living::Clock&, const living::Tiers&) const override;
    void paintMotes (const BiomeFrame&, std::span<const Mote>) const override;
    void paintFallbackOrnament (const BiomeFrame&, yup::Rectangle<float> body) const override;
    void paintEdgeAccents (const BiomeFrame&, const BoxPaintState&, float h, const living::Clock&, const living::Tiers&) const override;
    void paintSocketGlint (const BiomeFrame&, yup::Point<float> centre, bool input, float h, const living::Clock&, const living::Tiers&) const override;
    void buildSprouts (const BiomeFrame&, const Strand&, const living::Tiers&) const override;
    void paintSprouts (const BiomeFrame&, std::span<const Strand>, const living::Clock&, const living::Tiers&) const override;
};

} // namespace tubarig
