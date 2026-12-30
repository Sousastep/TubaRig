// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Underpass biome (build/biome-evidence/step1-codex-study.md §1B): a patchboard seen from
// straight above. Opaque raised faces with a baked directional shadow sit over a matte wiring
// plane; cables run beneath them (shaded symmetrically as they dive under and come out) and rise
// into socket collars with a bright plug sleeve. They run at right angles (StreetRouter): a level
// cable crosses an upright one on a small bridge, and a dot marks where the cables of an outlet part.
// Faces and collars are the `UnderpassFace` drawing of app/ui/yui/underpass.yui, stamped through
// YuiStampCache; a native copy paints them if YUI is unavailable. Cords, shading, sleeves,
// crossings, ticks, key caps and feedback are native.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/StreetRouter.h"
#include "app/canvas/YuiStampCache.h"

#include <array>
#include <vector>

namespace tubarig
{

class UnderpassBiome final : public CanvasBiome
{
public:
    UnderpassBiome();

    CordRouteProvider* routeProvider() noexcept override { return &router; }

    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;

    /** The palette the drawing reads (custom colours named as in underpass.yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    // Shared by the painter and the tests of its numbers (screen px)
    static constexpr float audioWidth = 2.25f;
    /** A bridge, in canvas units: how far the picture of the upper cable rises, and the length of
        each ramp. Clicks and drops keep to the street below it. */
    static constexpr float bridgeHeight = 3.5f, bridgeRamp = 4.0f;
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static float crossingClearance (float zoom, bool highContrast) noexcept
    {
        return highContrast ? 2.0f : (zoom < 0.75f ? 1.0f : (zoom >= 1.4f ? 2.0f : 1.5f));
    }
    static float cornerRadius (float zoom) noexcept { return std::min (3.0f * zoom, 4.0f); }
    /** Brightness of shade band j (0 = nearest the face it dives under) of three, over L px:
        0.55 + 0.45 smoothstep (0, L, d) at the band's middle. */
    static float bandBrightness (int j) noexcept
    {
        const float t = (static_cast<float> (j) + 0.5f) / 3.0f;
        return 0.55f + 0.45f * t * t * (3.0f - 2.0f * t);
    }

private:
    // Canvas units along a cord
    struct Span { float from, to; int level; };  // level 0 full, 1..3 toward paper
    struct Bridge { float from, to, height; };
    struct Cut { float d; std::size_t upper; float height, sinAngle; };  // where `upper` crosses over
    /** One cord as painted: its centre line in screen px, bridges raised. */
    struct Street
    {
        struct Node { float d; yup::Point<float> at; };
        std::vector<Node> nodes;
        std::vector<Bridge> bridges;
        std::vector<Cut> cuts;
        std::vector<float> junctions;
        /** Adds [from, to] to the path, `rail` px to one side, dashed (px) in phase with the outlet. */
        void run (yup::Path&, float from, float to, float rail, const float* pattern, int count, float zoom) const;
    };

    void layStreets (const BiomeFrame&, const CordGeometry&) const;
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    StreetRouter router;
    std::shared_ptr<YuiStampCache> faces;
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible;
    mutable std::vector<Span> spans;
    mutable biomepaint::CordPass pass;
    mutable std::array<yup::Path, 4> levels;
    mutable yup::Path strokes;
    mutable std::vector<Street> streets;
    mutable std::vector<std::size_t> order;
    mutable std::size_t segments = 0, crossings = 0;
    mutable double rebuildMs = 0.0;
};

} // namespace tubarig
