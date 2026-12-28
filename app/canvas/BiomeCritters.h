// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Step 7D (build/biome-evidence/step7d-critters/step7d-codex-critters-spec.md): one small background
// explorer per canvas for the glass and HUD biomes (Black Tide's moon jellyfish, Jellybean's guinea
// pig, Ion Kiln's inchworm, Mecha HUD's scout robot, Cyberdeck's ladybug, Callout's survey drone).
//
// The animal lives in ecology::updateCritter (pure, GUI-free); this layer feeds it the frame's clock
// and view and paints it natively, behind every cable and box: shadow, then effects (particles and
// scans), then the animal. No stamp, cable cache entry or timer of its own: a renderer keeps one
// layer, records the viewport in paintSurface and calls paint() first thing in paintCords.

#include "app/canvas/CanvasBiome.h"
#include "app/canvas/LivingEcology.h"

#include <array>

namespace tubarig
{

class BiomeCritterLayer
{
public:
    explicit BiomeCritterLayer (ecology::CritterKind kindIn) noexcept : kind (kindIn) {}

    /** The visible canvas (screen px): record it in paintSurface, before any early return. */
    yup::Rectangle<float> viewport;

    /** Moves the explorer to the frame's time and paints it, clipped to the viewport, restoring the
        graphics state. Nothing in High Contrast, for an empty view or at zoom <= .55. */
    void paint (const BiomeFrame&, const CordGeometry&);

    ecology::CritterKind critterKind() const noexcept { return kind; }
    const ecology::CritterState& state() const noexcept { return st; }

    struct Palette
    {
        std::uint32_t body, secondary, contour, eye, glow, highlight, shadow, effect0, effect1;
    };
    /** The spec's colour table (opaque sRGB, Dark / Light). */
    static Palette paletteOf (ecology::CritterKind, bool dark) noexcept;

private:
    struct Ctx;

    yup::Path& scratch (std::size_t i);
    void paintShadow (const Ctx&);
    void paintEffects (const Ctx&);
    void paintJellyfish (const Ctx&);
    void paintGuineaPig (const Ctx&);
    void paintInchworm (const Ctx&);
    void paintScoutRobot (const Ctx&);
    void paintCyberLadybug (const Ctx&);
    void paintSurveyDrone (const Ctx&);

    ecology::CritterKind kind;
    ecology::CritterState st;
    std::array<yup::Path, 10> paths;  // reused every frame
};

} // namespace tubarig
