// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Drafting biome (build/biome-evidence/step1-codex-study.md §1A): a precise schematic with a
// quiet registration grid, square terminals and clean crossings. Faces and terminals are the
// `DraftingFace` drawing of app/ui/yui/drafting.yui, stamped through YuiStampCache; a native
// copy of the same artwork paints them if YUI is unavailable. Cords, crossings, stems, ticks,
// key caps and feedback are native.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

class DraftingBiome final : public CanvasBiome
{
public:
    DraftingBiome();

    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;

    /** The palette the drawing reads (custom colours named as in drafting.yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    // Shared by the painter and the tests of its numbers (screen px)
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static float crossingClearance (float zoom, bool highContrast) noexcept
    {
        return highContrast ? 1.5f : (zoom < 0.75f ? 1.0f : (zoom >= 1.4f ? 1.75f : 1.25f));
    }
    /** The top-left registration L (2.5s in, 3s arms, s = max (1, z)) meets the first inlet's tab
        (always at the left, 3z deep): then it is left out, so it never reads as an extra pin. A
        1 px tolerance counts a near touch. Mirrored in drafting.yui. */
    static bool topLeftMarkHitsTerminal (int numInputs, float zoom) noexcept
    {
        return numInputs > 0 && 2.5f * std::max (1.0f, zoom) < 3.0f * zoom + 1.0f;
    }

private:
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    std::shared_ptr<YuiStampCache> faces;
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible, casings;
    mutable biomepaint::CordPass pass;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
};

} // namespace tubarig
