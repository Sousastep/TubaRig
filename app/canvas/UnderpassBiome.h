// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Underpass biome (build/biome-evidence/step1-codex-study.md §1B): a patchboard seen from
// straight above. Opaque raised faces with a baked directional shadow sit over a matte wiring
// plane; cables run beneath them (shaded symmetrically as they dive under and come out), rise
// into socket collars with a bright plug sleeve, and are cased where one crosses another.
// Faces and collars are the `UnderpassFace` drawing of app/ui/yui/underpass.yui, stamped through
// YuiStampCache; a native copy paints them if YUI is unavailable. Cords, shading, sleeves,
// crossings, ticks, key caps and feedback are native.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/YuiStampCache.h"

#include <array>
#include <vector>

namespace tubarig
{

class UnderpassBiome final : public CanvasBiome
{
public:
    UnderpassBiome();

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
    struct Span { float from, to; int level; };  // px along a cord; level 0 full, 1..3 toward paper

    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    std::shared_ptr<YuiStampCache> faces;
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, runsUnder, visible, casings;
    mutable std::vector<Span> spans;
    mutable biomepaint::CordPass pass;
    mutable std::array<yup::Path, 4> levels;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
};

} // namespace tubarig
