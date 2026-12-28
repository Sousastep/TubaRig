// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Cut Paper biome (build/biome-evidence/step3-codex-review-and-specs.md §3): a paper collage
// in which a block's silhouette tells its role (processor, source, target, modulator, I/O; see
// biome::paperCategory). Faces and slots are the `CutPaperFace` drawing of
// app/ui/yui/cut_paper.yui, stamped through YuiStampCache; a native copy paints them if YUI is
// unavailable (or a box has more ports than a stamp's masks hold). Cables are flat straight
// paper strips with butt ends and cased crossings, painted natively, as are key caps and feedback.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

/** A canvas box's Cut Paper category, from its type label and port counts only. */
biome::PaperCategory paperCategory (const CanvasBox&);

class CutPaperBiome final : public CanvasBiome
{
public:
    CutPaperBiome();

    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;

    /** The palette the drawing reads: Drafting's names plus catSource, catTarget, catModulator, catIo. */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, theme::Mode mode);

    static constexpr biomepaint::Widths widths { 2.5f, 1.25f, 1.5f, 1.0f, 1.25f };
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static constexpr float crossingClearance = 1.5f;
    /** The clipped corners' depth, screen px, for a box h px high at zoom z. */
    static float cornerDepth (float zoom, float h) noexcept { return std::min (4.0f * zoom, 0.2f * h); }
    /** The silhouette of a category inside r (as cut_paper.yui draws it). */
    static yup::Path silhouette (biome::PaperCategory, yup::Rectangle<float> r, float zoom);

private:
    void syncAppearance (const BiomeFrame&) const;
    void paintFaceNative (const BiomeFrame&, const BoxPaintState&) const;
    void paintPortsNative (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const;

    std::shared_ptr<YuiStampCache> faces;
    yup::Font font;
    mutable bool lastStamped = false;
    mutable std::int64_t nativeFaces = 0;
    mutable std::vector<CordGeometry::Interval> hidden, visible;
    mutable biomepaint::CordPass pass;
    mutable yup::Path strokes;
    mutable CrossingScratch clip;
};

} // namespace tubarig
