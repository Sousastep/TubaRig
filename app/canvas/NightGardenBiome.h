// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The Night Garden biome (build/biome-evidence/step3-codex-review-and-specs.md §4): a botanical
// drawing of the signal network. Faces are asymmetric specimen labels with bud sockets (seeds for
// modulation), the `NightGardenFace` drawing of app/ui/yui/night_garden.yui stamped through
// YuiStampCache (a native copy if YUI is unavailable). Stems keep the straight centreline (picking,
// insertion, crossings and drag updates are unchanged) with round caps, tapered flares where they
// really meet a socket, a faint accent on the traced stem in Dark and an optional sparse surface
// tile of two tiny ink marks. All native, as are key caps and feedback.

#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/YuiStampCache.h"

#include <vector>

namespace tubarig
{

class NightGardenBiome final : public CanvasBiome
{
public:
    NightGardenBiome();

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

    static constexpr biomepaint::Widths widths { 1.9f, 1.1f, 1.35f, 1.0f, 1.1f };
    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    static constexpr float crossingClearance = 1.5f;
    /** A flare's length along a stem len px long at zoom z: min (9z, 0.22 len). */
    static float flareLength (float zoom, float len) noexcept { return std::min (9.0f * zoom, 0.22f * len); }
    /** Its width at t (0 at the socket, 1 where it meets the core): smoothstep from base to tip. */
    static float flareWidth (float base, float tip, float t) noexcept { return base + (tip - base) * t * t * (3.0f - 2.0f * t); }
    static float cornerBig (float zoom, float h) noexcept { return std::min (4.0f * zoom, 0.5f * h); }
    static float cornerSmall (float zoom, float h) noexcept { return std::min (1.5f * zoom, 0.5f * h); }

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
    mutable yup::Path strokes, flares;
    mutable CrossingScratch clip;
};

} // namespace tubarig
