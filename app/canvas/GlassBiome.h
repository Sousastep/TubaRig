// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The three floating glass biomes of build/biome-evidence/step6-codex-glass-specs.md (Black Tide,
// Jellybean, Ion Kiln) share this renderer: curved routes from a CurveRouter, translucent cables
// with dim continuations under the glass, one batched pass of feathered floor shadows under every
// face (no shadow bytes in any stamp), stamped optical bodies and native state accents, sockets,
// key caps and feedback. A world supplies its constants (GlassLook) and its shapes and details.
//
// Bodies are stamped in three YUI parts (`part` 1 left end, 2 stretchable middle, 3 right end: 18 u,
// 8 u, 18 u), so a whole zoom sweep needs three stamps per (bucket, LOD, Visuals, display scale)
// whatever the box widths, ports or state. Everything that depends on a box (rim, states, sockets,
// text) is native. High Contrast paints flat opaque faces natively; a native copy of each body
// paints when YUI is missing, broken or fails to compile.

#include "app/canvas/BiomeCritters.h"
#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/CurveRouter.h"
#include "app/canvas/YuiStampCache.h"

#include <array>
#include <functional>
#include <vector>

namespace tubarig
{

/** A glass world's constants, canvas units at zoom 1 (cable widths are audio's: others 0.62x). */
struct GlassLook
{
    const char* resource;
    const char* drawing;
    CurveRouter::Mode mode;
    BoxMetrics metrics;
    BoxTypography typography;

    struct Shadow
    {
        float dx, dy, radius, feather, alphaDark, alphaLight;
    };
    std::uint32_t shadowDark, shadowLight;
    Shadow penumbra, cast;

    float jacket, core, accent, halo, haloAlpha;  // cable layers
    std::uint32_t jacketDark, jacketLight;
    float underAlpha, underWidth;                 // the core under glass: opacity and width factor
    float glintLength;                            // the crossing highlight on the upper cable
    float keyRadius;                              // overlay port-area corner radius (px)
    float taper;                                  // solid cores: this much wider at the outlet, narrower at the inlet
    int detailLod;                                // paintCableDetail from this LOD on
    ecology::CritterKind critter;                 // the background explorer (Step 7D)
};

class GlassBiome : public CanvasBiome
{
public:
    explicit GlassBiome (const GlassLook& lookIn);

    CordRouteProvider* routeProvider() noexcept override { return &router; }
    /** The background explorer moves on the biome clock. */
    bool isAnimated() const noexcept override { return true; }
    BoxMetrics boxMetrics() const noexcept override { return look.metrics; }
    std::optional<BoxTypography> boxTypography() const noexcept override { return look.typography; }

    void paintSurface (const BiomeFrame&, const CanvasViewport&) const override;
    void paintCords (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const override;
    void paintBoxShadows (const BiomeFrame&, std::span<const CordGeometry::Box>) const override;
    void paintBox (const BiomeFrame&, const BoxPaintState&) const override;
    void paintPorts (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const override;
    void paintKeyCap (const BiomeFrame&, const KeyCapState&) const override;
    void paintOverlayFeedback (const BiomeFrame&, const OverlayState&) const override;
    yup::String describe() const override;
    void resetStats() override;
    std::optional<CritterSnapshot> critterSnapshot() const noexcept override { return critter.snapshot(); }
    void placeCritterAt (const CritterSnapshot& snap) override { critter.placeAt (snap); }
    bool dropCritterFood (CordGeometry::Vec2 canvasPos, double timeSeconds) override { return critter.dropFood (canvasPos, timeSeconds); }

    /** The palette the drawings read (custom colour names as listed in each glass .yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    static float strokeScale (float zoom) noexcept { return std::clamp (zoom, 1.0f, 1.6f); }
    /** The raster bucket of a body part: at most index 2 (sqrt 2) up to zoom 1.8, so a 0.6 - 1.6
        sweep renders at most five buckets; the full bucket above (close-ups stay sharp). */
    static int partBucket (float zoom) noexcept;
    /** Face coat over the whole text band, and the thin skirts outside it (Light / Dark). */
    static float coatAlpha (bool dark) noexcept { return dark ? 0.94f : 0.84f; }
    static float skirtAlpha (bool dark) noexcept { return dark ? 0.55f : 0.48f; }
    /** The protected text band of a body r at zoom z: y 5 .. h - 4, x 3 .. w - 3. */
    static yup::Rectangle<float> textBand (yup::Rectangle<float> r, float z) noexcept
    {
        return { r.getX() + 3.0f * z, r.getY() + 5.0f * z, std::max (0.0f, r.getWidth() - 6.0f * z), std::max (0.0f, r.getHeight() - 9.0f * z) };
    }
    /** The canvas-space light (upper left): fillets and highlights lean toward it. */
    static constexpr float lightX = -0.4472136f, lightY = -0.8944272f;

protected:
    /** The body outline of r (screen px) at zoom z, grown outward by `grow` px. */
    virtual yup::Path silhouette (yup::Rectangle<float> r, float z, float grow) const = 0;
    /** Floor motif under everything (never in Visuals or High Contrast). */
    virtual void paintFloor (const BiomeFrame&, const CanvasViewport&) const {}
    /** The native copy of the stamped optical layers over the coat (fallback only). */
    virtual void paintOpticsNative (const BiomeFrame&, yup::Rectangle<float> r, int lod) const = 0;
    /** Per-box optical detail that depends on the box width (both paths, ordinary modes). */
    virtual void paintLiveOptics (const BiomeFrame&, yup::Rectangle<float>, int) const {}
    /** Anything bonded under a box's sockets (Jellybean's ears), painted before them. */
    virtual void paintSocketBonds (const BiomeFrame&, const BoxPaintState&, const BoxPorts&) const {}
    /** One box's sockets, batched by paint: GlassBiome fills and strokes each path once, in this
        order (base, its rim, socket tone, modulation tone, glints). */
    struct SocketPaths
    {
        yup::Path base, rim, socketFill, socketLine, modFill, modLine, glint;
    };
    /** Adds one socket at its terminal centre; `limit` is the largest half-width (px) the port
        pitch allows. */
    virtual void addSocket (const BiomeFrame&, const BoxPorts::Port&, bool input, float limit, SocketPaths&) const = 0;
    virtual yup::Path keyCapShape (yup::Rectangle<float> r) const = 0;
    /** Cable detail on exposed solid audio from look.detailLod on (glow beads, winding marks, ferrules). */
    virtual void paintCableDetail (const BiomeFrame&, const CordGeometry&, int, const std::vector<CordGeometry::Interval>&,
                                   float, float, float, yup::Color) const {}
    /** Paints a repeating floor tile of `period` canvas units over the view, through the stamp cache.
        `paint` draws one tile at the scale it is given (screen px per canvas unit). */
    void paintTiles (const BiomeFrame&, const CanvasViewport&, float period, yup::Color colour,
                     const std::function<void (yup::Graphics&, float)>& paint) const;

    /** Adds a finished path to this frame's cable ops (moved out; `p` is left empty). Painting
        hooks called while the ops are built (paintCableDetail) emit instead of drawing. */
    void emit (yup::Path& p, yup::Color colour, float width, yup::StrokeCap cap, bool fill = false) const;

    /** True when a cable stretch [t0, t1] (normalized) can carry a cosmetic: away from both ends and
        from the latency ticks of an uncompensated cable. */
    static bool clearOfTicks (const CordGeometry& geo, int cord, float t, float zoom, float halfSpan);

    const GlassLook& look;
    yup::Font font;
    mutable yup::Rectangle<float> viewport;

private:
    void syncAppearance (const BiomeFrame&) const;
    bool stampBody (const BiomeFrame&, const BoxPaintState&, int lod) const;
    void paintBodyNative (const BiomeFrame&, yup::Rectangle<float> r, const yup::Path& shape, int lod) const;
    void paintStates (const BiomeFrame&, const BoxPaintState&) const;
    void buildCordOps (const BiomeFrame&, const CordGeometry&, const CordFeedback&) const;

    struct CordOp
    {
        yup::Path path;
        yup::Color colour;
        float width;
        yup::StrokeCap cap;
        bool fill;
        int clipGroup = -1;   // index into clipGroups (the crossing masks of its cable), -1 unclipped
    };

    CurveRouter router;
    std::shared_ptr<YuiStampCache> faces;
    mutable BiomeCritterLayer critter;            // painted first in paintCords, under every cable
    mutable std::int64_t nativeFaces = 0, stampedParts = 0, shadowShapes = 0;
    mutable SocketPaths socketPaths;
    mutable std::vector<CordGeometry::Interval> hidden, visible, exposed, covered;
    mutable biomepaint::CordPass pass;
    mutable std::vector<yup::Point<float>> normals, offsets, leans;
    mutable std::vector<CordOp> ops;              // the last built cable frame, replayed while unchanged
    mutable std::vector<std::vector<yup::Path>> clipGroups;  // per crossed cable: its crossing masks (screen px)
    mutable int emitGroup = -1;                   // the clip group emit() gives new ops
    mutable CrossingScratch clip;
    mutable std::vector<CordGeometry::Interval> strokeExposed, strokeCovered;
    mutable std::uint64_t opsSignature = 0;
    mutable std::int64_t cordBuilds = 0;
    mutable std::vector<yup::Path> shadowPaths;   // penumbra, cast: kept while the boxes stay put
    mutable std::uint64_t shadowSignature = 0;
    mutable std::array<int, 2> shadowCounts {};
    mutable std::size_t segments = 0, crossings = 0;
    mutable double rebuildMs = 0.0;
};

} // namespace tubarig
