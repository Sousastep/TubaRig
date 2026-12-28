// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Cyberdeck biome (build/biome-evidence/step5-codex-hud-specs.md): a heavy asymmetric
// plug-in cartridge with left-weighted stepped armor, unequal corner cuts (8 u top right, 4 u
// bottom left), recessed 9 x 4 u rectangular jacks and armored
// traces on LoomRouter's paths (lanes bundled from shared outlets). Faces and jacks
// are the `CyberdeckFace` drawing of app/ui/yui/cyberdeck.yui, stamped through YuiStampCache; a
// native copy of the same artwork paints them when YUI is unavailable or a box has > 30 ports.

#include "app/canvas/BiomeCritters.h"
#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/LoomRouter.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

class CyberdeckBiome final : public CanvasBiome
{
public:
    CyberdeckBiome();
    /** The background explorer moves on the biome clock. */
    bool isAnimated() const noexcept override { return true; }

    CordRouteProvider* routeProvider() noexcept override { return &router; }
    BoxMetrics boxMetrics() const noexcept override { return { 28.0f, 14.0f, 0.0f, 2.5f, 8.0f }; }
    std::optional<BoxTypography> boxTypography() const noexcept override
    {
        return BoxTypography { "Menlo", "Bold", "PT Mono", "Regular", 12.0f, true };
    }

    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;
    std::optional<CritterSnapshot> critterSnapshot() const noexcept override { return critter.snapshot(); }
    void placeCritterAt (const CritterSnapshot& snap) override { critter.placeAt (snap); }
    bool dropCritterFood (CordGeometry::Vec2 canvasPos, double timeSeconds) override { return critter.dropFood (canvasPos, timeSeconds); }

    /** The palette the drawing reads (custom colours named as in cyberdeck.yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static float crossingClearance (float zoom, bool highContrast) noexcept
    {
        return highContrast ? 1.5f : (zoom < 0.75f ? 1.0f : (zoom >= 1.45f ? 1.75f : 1.25f));
    }

private:
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    LoomRouter router;
    std::shared_ptr<YuiStampCache> faces;
    mutable BiomeCritterLayer critter { ecology::CritterKind::cyberLadybug };  // painted first in paintCords
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible, casings;
    mutable biomepaint::CordPass pass;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
    mutable std::vector<yup::Point<float>> normals;
};

} // namespace tubarig
