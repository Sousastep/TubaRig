// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Mecha HUD biome (build/biome-evidence/step5-codex-hud-specs.md): four broken square sights
// floating outside a precision inner frame, clipped 9 x 4 u jack saddles, calibration vernier
// ticks at close zoom, and bundled harness routing via a per-renderer LoomRouter.
//
// Faces and jack saddles are the `MechaHudFace` drawing of app/ui/yui/mecha_hud.yui, stamped
// through YuiStampCache, with a complete native yup::Graphics fallback when YUI is unavailable or
// a box exceeds the 30-port stamp mask capacity. Harness cords, crossings, ticks, key caps and
// live overlays are painted natively.

#include "app/canvas/BiomeCritters.h"
#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/LoomRouter.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

class MechaHudBiome final : public CanvasBiome
{
public:
    MechaHudBiome();
    /** The background explorer moves on the biome clock. */
    bool isAnimated() const noexcept override { return true; }

    CordRouteProvider* routeProvider() noexcept override { return &router; }
    BoxMetrics boxMetrics() const noexcept override { return { 30.0f, 12.0f, 0.5f, 2.0f, 10.0f }; }
    std::optional<BoxTypography> boxTypography() const noexcept override
    {
        return BoxTypography { "DIN Condensed", "Bold", "DIN Alternate", "Bold", 16.0f, false };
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

    /** The palette the drawing reads (custom colour names matching mecha_hud.yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    /** Harness cord widths per family in units of s (2 u audio, 1 u control at unity). */
    static constexpr biomepaint::Widths widths { 2.0f, 1.0f, 1.3f, 1.0f, 1.15f };
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static float crossingClearance (float zoom, bool highContrast) noexcept
    {
        return highContrast ? 1.5f : (zoom < 0.75f ? 1.0f : 1.25f);
    }
    /** Cap harness strokes below the 6 u lane pitch less one physical pixel so adjacent strands
        never fuse. */
    static float laneCap (float zoom, float px) noexcept
    {
        return std::max (px, LoomRouter::lanePitch * zoom - px);
    }

private:
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    LoomRouter router;
    std::shared_ptr<YuiStampCache> faces;
    mutable BiomeCritterLayer critter { ecology::CritterKind::scoutRobot };  // painted first in paintCords
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible, casings;
    mutable biomepaint::CordPass pass;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
    mutable std::vector<yup::Point<float>> normals;
    mutable std::size_t routes = 0, segments = 0, crossings = 0;
    mutable double rebuildMs = 0.0;
};

} // namespace tubarig
