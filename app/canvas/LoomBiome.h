// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Loom biome (build/biome-evidence/step3-codex-review-and-specs.md §5): a tensioned textile loom.
// Wires sharing an outlet leave it together as a ribbon of parallel, individually traceable
// strands, then branch off to their inlets (LoomRouter, owned here and handed to the canvas
// through routeProvider(), so painting, picking, insertion and the drag preview all use the same
// flattened polylines). Faces and eyelets are the `LoomFace` drawing of app/ui/yui/loom.yui,
// stamped through YuiStampCache, with a native copy if YUI is unavailable (or a box has more
// ports than a stamp's masks hold). Threads, crossings, ticks, key caps and feedback are native.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/LoomRouter.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

class LoomBiome final : public CanvasBiome
{
public:
    LoomBiome();

    CordRouteProvider* routeProvider() noexcept override { return &router; }
    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;

    /** The palette the drawing reads (Drafting's custom colour names). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    /** Thread widths per family in units of s (doubled: per rail), §5.7. */
    static constexpr biomepaint::Widths widths { 1.8f, 1.0f, 1.3f, 1.0f, 1.0f };
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static float crossingClearance (float zoom, bool highContrast) noexcept
    {
        return highContrast ? 1.5f : (zoom < 0.75f ? 1.0f : 1.25f);
    }
    /** At overview (z < 0.75) a thread never fills its lane: at most the projected lane pitch less
        one physical pixel, so neighbouring strands of a ribbon never fuse. */
    static float laneCap (float zoom, float px) noexcept
    {
        return zoom < 0.75f ? std::max (px, LoomRouter::lanePitch * zoom - px) : 1.0e6f;
    }

private:
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    LoomRouter router;
    std::shared_ptr<YuiStampCache> faces;
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible, casings;
    mutable biomepaint::CordPass pass;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
    mutable std::vector<yup::Point<float>> normals;  // per route vertex (mitred), for doubled rails
    // The last geometry painted: route stats for describe()
    mutable std::size_t routes = 0, segments = 0, crossings = 0;
    mutable double rebuildMs = 0.0;
};

} // namespace tubarig
