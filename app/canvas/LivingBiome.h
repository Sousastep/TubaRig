// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The three living biomes of build/biome-evidence/step7-living/step7-codex-living-specs.md
// (Mossgrove, Sporeglow, Clearwater) share this renderer: ordered bundles from a LoomRouter, stamped
// three-part YUI bodies, one batched pass of feathered shadows, native rims, states, sockets, key
// caps and feedback, and slow motion over all of it. A world supplies its constants (LivingLook),
// its floor, and what grows on its bodies, sockets and cables.
//
// Three rules keep it cheap and legible:
// - Nothing that moves is in a stamp or in the cached cable paths: a steady frame replays the
//   static cable layers and draws only the small moving marks (leaves, glints, motes) again.
// - Everything moves on one clock, BiomeFrame::timeSeconds, with periods that divide its 3600 s and
//   phases hashed from stable ids, so a frame is a pure function of the patch, the view and the time.
//   0 is the resting composition (Reduce Motion, previews).
// - Decoration emerges with the zoom (Tiers); endpoints, states, labels and cable styles never fade.
// High Contrast paints flat, opaque, still geometry only.

#include "app/canvas/BiomeCritters.h"
#include "app/canvas/BiomePaint.h"
#include "app/canvas/CanvasBiome.h"
#include "app/canvas/CrossingClip.h"
#include "app/canvas/LoomRouter.h"
#include "app/canvas/RouteCurve.h"
#include "app/canvas/LivingEcology.h"
#include "app/canvas/YuiStampCache.h"

#include <cstdint>
#include <span>
#include <unordered_map>
#include <string_view>
#include <utility>
#include <vector>

namespace tubarig
{

/** The spec's deterministic helpers and small painting tools, shared by the three worlds. */
namespace living
{
inline constexpr float tau = 6.2831853f;

/** FNV-1a of a stable id, as a fraction 0 <= h < 1 (a box's or cable's phase). */
float unitHash (std::string_view id) noexcept;
/** H (i, j, k): the position, brightness and phase noise of a floor cell or vertex, 0 <= H < 1. */
float cellHash (int i, int j, int k) noexcept;
inline int positiveMod (int a, int n) noexcept { return ((a % n) + n) % n; }
/** Smoothstep of v across [lo, hi]. */
float smoothstep (float lo, float hi, float v) noexcept;
/** E (u) = sin^2 (pi u): nothing, with no slope, where a travelling mark wraps. */
float envelope (float u) noexcept;

inline yup::Color rgb (std::uint32_t hex, float alpha = 1.0f) { return yup::Color (0xff000000u | hex).withAlpha (std::clamp (alpha, 0.0f, 1.0f)); }

/** The frame's clock. A period is in seconds and divides 3600; a phase is a fraction of a cycle.
    The Visuals canvas moves half as far and glows a quarter as much. */
struct Clock
{
    explicit Clock (const BiomeFrame& f) noexcept : t (f.timeSeconds), motion (f.visuals ? 0.5f : 1.0f), glow (f.visuals ? 0.25f : 1.0f) {}
    /** U (P, p): 0 .. 1 through the cycle. */
    float cycle (double period, float phase) const noexcept;
    /** S (P, p): -1 .. 1. */
    float wave (double period, float phase) const noexcept;
    /** S for a displacement about a rest point. */
    float sway (double period, float phase) const noexcept { return motion * wave (period, phase); }

    double t;
    float motion, glow;
};

/** How much detail shows at a zoom. f1, f2, f3: the strength of each tier's new native ornament.
    Inside an emergence band a body is `low` crossfading to `high` by `mix`, else `high` alone. */
struct Tiers
{
    float f1 = 0.0f, f2 = 0.0f, f3 = 0.0f;
    int low = 0, high = 0;
    float mix = 1.0f;
    /** High Contrast steps between tiers without a fade and has no ornament; Visuals stops at tier 1. */
    static Tiers of (const BiomeFrame&) noexcept;
};

/** Shapes of one colour grouped by opacity (in steps of 1/40), so a floor or a bank of cables with a
    different brightness for each mark still takes a few draws. */
class AlphaBatch
{
public:
    /** The path to add a shape of this opacity to; null when it wouldn't show. */
    yup::Path* at (float alpha);
    void fill (yup::Graphics&, std::uint32_t hex);
    void stroke (yup::Graphics&, std::uint32_t hex, float width);

private:
    static constexpr float steps = 40.0f;
    std::vector<std::pair<int, yup::Path>> layers;
};

/** A soft round light: `colour` at c, nothing at radius r (screen px). */
void pool (yup::Graphics&, yup::Point<float> c, float r, yup::Color colour);

/** An ellipse of half axes a, b turned to the unit direction `along`. */
void addTurnedEllipse (yup::Path&, yup::Point<float> c, float a, float b, yup::Point<float> along);

inline yup::Point<float> point (CordPoint p) noexcept { return { p.x, p.y }; }
inline CordPoint cord (yup::Point<float> p) noexcept { return { p.getX(), p.getY() }; }
/** Canvas units at `world` (and around it) to screen px. */
ecology::Affine toScreen (const BiomeFrame&, CordPoint world) noexcept;
/** A frame whose x axis is `x` and y axis `y` (screen px per unit), at `origin`. */
ecology::Affine basis (yup::Point<float> origin, yup::Point<float> x, yup::Point<float> y) noexcept;
/** Adds a parsed drawing under m (to screen px). */
void addShape (yup::Path&, const ecology::Shape&, const ecology::Affine& m);
/** Adds the unit circle under m (an ellipse once m scales it). */
void addCircle (yup::Path&, const ecology::Affine& m);

/** The visible part of the canvas-wide field a floor is drawn in: positions are canvas units, so
    motifs stay put while the view pans. */
struct Field
{
    Field (const BiomeFrame&, yup::Rectangle<float> screen) noexcept;

    yup::Point<float> at (float x, float y) const { return f.project ({ x, y }); }
    yup::Point<float> at (yup::Point<float> p) const { return at (p.getX(), p.getY()); }
    /** False when nothing within `reach` of (x, y) can show. */
    bool sees (float x, float y, float reach) const noexcept { return x + reach >= x0 && x - reach <= x1 && y + reach >= y0 && y - reach <= y1; }
    /** A stroke width in screen px, never under half a physical pixel. */
    float line (float width) const noexcept { return std::max (0.5f / std::max (0.5f, f.displayScale), width * f.zoom); }
    /** fn (i, j, x, y) for every w x h cell in view and one ring around them; x, y: its origin. */
    template <class Fn>
    void cells (float w, float h, Fn&& fn) const
    {
        const int i0 = static_cast<int> (std::floor (x0 / w)) - 1, i1 = static_cast<int> (std::floor (x1 / w)) + 1;
        const int j0 = static_cast<int> (std::floor (y0 / h)) - 1, j1 = static_cast<int> (std::floor (y1 / h)) + 1;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                fn (i, j, static_cast<float> (i) * w, static_cast<float> (j) * h);
    }

    const BiomeFrame& f;
    yup::Rectangle<float> screen;
    float x0, y0, x1, y1;
};
} // namespace living

/** A living world's constants: canvas units at zoom 1 (cable widths are audio's: others 0.62x),
    colours 0xRRGGBB. */
struct LivingLook
{
    const char* resource;
    const char* drawing;
    LoomRouter::Style bundling;
    BoxMetrics metrics;
    BoxTypography typography;
    float radius, marginY;  // the body's corners, and what a stamp may paint above and below it
    bool glass;             // Clearwater: a translucent coat, with the covered signal under it

    struct Shadow
    {
        std::uint32_t colour;
        float dx, dy, feather, alphaDark, alphaLight;
    } shadow;

    struct Cable
    {
        float casing, signal, strand, strandOffset;
        std::uint32_t casingColour, strandColour;
        float sproutFirst, sproutStep;  // ornaments at first + step * n from the outlet
        float glintLength;
        double glintPeriod;
        std::uint32_t glintColour;
        float glintWidth;  // of the signal's
    } cable;

    /** Free particles: they rise through the floor's 192 x 160 cells. */
    struct Motes
    {
        float rise;
        double period;
        float sway;
        double swayPeriod;
        float radius, radiusSpread;
        int radiusSeed;
        float alpha;
    } motes;
};

class LivingBiome : public CanvasBiome
{
public:
    explicit LivingBiome (const LivingLook& lookIn);

    CordRouteProvider* routeProvider() noexcept override { return &router; }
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
    std::optional<CritterSnapshot> critterSnapshot() const noexcept override;
    void placeCritterAt (const CritterSnapshot&) override;
    bool dropCritterFood (CordGeometry::Vec2 canvasPos, double timeSeconds) override;

    /** The palette the drawings read (custom colour names as listed in each living .yui). */
    static yup::ThemePalette paletteFor (const biome::BiomeColors& c, bool dark);

    /** Clearwater's face over the text band, and the thinner skirt outside it (Light / Dark). */
    static constexpr float coatAlpha (bool dark) noexcept { return dark ? 0.94f : 0.84f; }
    static constexpr float skirtAlpha (bool dark) noexcept { return dark ? 0.55f : 0.48f; }

protected:
    /** An ornament's seat on a cable. */
    struct Sprout
    {
        CordPoint at, tangent;  // canvas units
        float distance;         // from the outlet
        float side;             // +1 or -1: alternating along the cable
        int index;
        float clearance = 16.0f; // free room (canvas units, <= 54) from its root out into the sector it grows in
    };
    /** What a cable needs from frame to frame besides its static paths. */
    struct Strand
    {
        int cord = 0;
        float phase = 0.0f, length = 0.0f;       // h, canvas units
        float casing = 0.0f, signal = 0.0f;      // drawn widths, screen px
        float scale = 1.0f;                      // of its ornaments: 1 for audio
        float sun = 1.0f;                        // which side of the route's left normal faces the light
        yup::Color colour;
        std::vector<CordGeometry::Interval> open;  // where a mark may show, in canvas units from the outlet
        std::vector<CordGeometry::Interval> flow;  // where a glint may travel (crossings clipped, not gapped)
        std::vector<Sprout> sprouts;
        int clipGroup = -1;                        // its crossing masks (clipGroups), or -1 for none
    };
    /** The parallel run of the cables sharing an outlet. */
    struct Trunk
    {
        struct Lane
        {
            const CordRoute* route;
            CordPoint fork;  // where it leaves
            bool faded;
        };
        std::vector<Lane> lanes;   // left to right, canvas units
        float top = 0.0f;          // where they have all spread out
        std::vector<float> busy;   // the heights where other cables cross it
        yup::Color colour;
    };
    /** A free particle, on screen. */
    struct Mote
    {
        yup::Point<float> at;
        float radius, alpha, macro;  // macro: the opacity of its tier 3 companion
        bool odd;
    };

    /** The floor above its paper; nothing in High Contrast. */
    virtual void paintFloor (const living::Field&, const living::Clock&, const living::Tiers&) const = 0;
    virtual void paintMotes (const BiomeFrame&, std::span<const Mote>) const = 0;
    /** The fallback body's one ornament (a moss roll, a cap, a drop). */
    virtual void paintFallbackOrnament (const BiomeFrame&, yup::Rectangle<float> body) const = 0;
    /** Moving light on the edges of a body whose phase is h. */
    virtual void paintEdgeAccents (const BiomeFrame&, const BoxPaintState&, float h, const living::Clock&, const living::Tiers&) const = 0;
    /** The tier 2 ornament on one uncrowded socket. */
    virtual void paintSocketGlint (const BiomeFrame&, yup::Point<float> centre, bool input, float h, const living::Clock&, const living::Tiers&) const = 0;
    /** What holds a bundle together, emit()ted under every cable (over = false) or above them. Not
        in High Contrast. */
    virtual void buildTrunk (const BiomeFrame&, const Trunk&, const living::Tiers&, bool /*over*/) const {}
    /** A bed under a trunk (screen px): `margin` canvas units wider than its lanes, and running out
        along each cable that leaves. */
    yup::Path trunkBed (const BiomeFrame&, const Trunk&, float margin) const;
    /** The part of a cable's ornaments that never moves: emit() it into the cached cable paths. */
    virtual void buildSprouts (const BiomeFrame&, const Strand&, const living::Tiers&) const {}
    /** The part that does, for every cable at once. */
    virtual void paintSprouts (const BiomeFrame&, std::span<const Strand>, const living::Clock&, const living::Tiers&) const {}

    /** Which ecology grows here (seats, lifecycles, the animal). */
    virtual ecology::World world() const noexcept = 0;
    /** The animal, its food, what was shed, puffs and ripples: behind every cable and box. Called
        from paintCords() before any cable, outside High Contrast, clipped to the view. On the
        Visuals canvas a world paints its animal only (no shed pieces). */
    virtual void paintBackgroundLife (const BiomeFrame&, const CordGeometry&, const living::Field&, const living::Clock&, const living::Tiers&) const {}
    /** What grows on a body: after its face and rim, before states, sockets and labels. Called
        outside High Contrast once tier 1 shows (in Visuals too, where it rests). */
    virtual void paintBoxOrnaments (const BiomeFrame&, const BoxPaintState&, const living::Clock&, const living::Tiers&) const {}

    /** The seats of every box, synced to the same CordGeometry the cables were painted from. */
    const ecology::SiteTable& ecologySites() const noexcept { return siteTable; }
    /** A painted box's geometry and seats (null when it isn't in the geometry). */
    const ecology::SiteTable::Entry* ecologyEntry (const BoxPaintState&) const;
    /** False when a seat's ink would come within 6 u of one of the box's actual sockets. */
    bool clearOfSockets (const BiomeFrame&, const BoxPaintState&, const ecology::Site&) const;
    /** Moves this world's animal to the frame's time; its pose, or null when it isn't out. */
    const ecology::CritterPose* stepCritter (const BiomeFrame&, const CordGeometry&, const living::Field&, ecology::CritterKind, const living::Tiers&) const;
    std::span<const ecology::CritterParticle> critterParticles() const noexcept
    {
        return { critterState.particles.data(), static_cast<std::size_t> (critterState.particleCount) };
    }
    /** Step 7E: the food queued for the animal (inactive slots included). */
    std::span<const ecology::CritterState::FoodItem> critterFoods() const noexcept { return critterState.foods; }
    /** The action under way, as the painters read it (after stepCritter). */
    critterfx::Act critterAct (ecology::CritterKind kind, const living::Clock& clock) const noexcept { return critterfx::actOf (critterState, kind, clock.motion); }
    /** The queued food, behind the animal, under the zoom fade only; nothing at t = 0 or in High Contrast. */
    void paintCritterFoods (const BiomeFrame&, const living::Field&, ecology::CritterKind) const;
    /** The animal's particles in the shared glyphs (by action); alpha: the zoom fade times its own. */
    void paintCritterParticles (const BiomeFrame&, const living::Field&, ecology::CritterKind, std::uint32_t tone0, std::uint32_t tone1, float alpha) const;
    /** The animals' zoom fade, S (.55, .75, z). */
    static float critterFade (const BiomeFrame& f) noexcept { return living::smoothstep (0.55f, 0.75f, f.zoom); }

    /** Adds a finished path to the cached cable paths (moved out; `p` is left empty). */
    void emit (yup::Path& p, yup::Color colour, float width, yup::StrokeCap cap, bool fill = false) const;

    /** 0 .. 1: how freely an edge accent at (x, y) of a body (canvas units from its top left) may
        show. 0 over the protected text field and within 4.5 u of a port, the key cap or a badge. */
    float accentRoom (const BiomeFrame&, const BoxPaintState&, float x, float y, float halfW, float halfH) const;

    static bool isDark() noexcept;

    const LivingLook& look;
    yup::Font font;

private:
    struct CordOp
    {
        yup::Path path;
        yup::Color colour;
        float width;
        yup::StrokeCap cap;
        bool fill;
        int clipGroup = -1;  // replayed inside clipGroups[clipGroup]; -1 unclipped
    };

    void syncAppearance (const BiomeFrame&) const;
    void paintFreeMotes (const living::Field&, const living::Clock&, const living::Tiers&) const;
    bool stampBody (const BiomeFrame&, yup::Rectangle<float> body, int lod, float opacity) const;
    void paintBodyNative (const BiomeFrame&, yup::Rectangle<float> body, bool withOrnament) const;
    void paintStates (const BiomeFrame&, const BoxPaintState&) const;
    void buildCordOps (const BiomeFrame&, const CordGeometry&, const CordFeedback&, const living::Tiers&) const;
    void collectTrunks (const BiomeFrame&, const CordGeometry&) const;
    void growSprouts (const BiomeFrame&, const CordGeometry&, int cord, bool crowded, Strand&) const;
    void paintGlints (const BiomeFrame&, const CordGeometry&, const living::Clock&, const living::Tiers&) const;

    LoomRouter router;
    std::shared_ptr<YuiStampCache> faces;
    mutable yup::Rectangle<float> viewport;
    mutable biomepaint::CordPass pass;
    mutable std::vector<CordGeometry::Interval> hidden, visible, exposed, covered, drawn;
    mutable std::vector<yup::Point<float>> normals, offsets;
    mutable std::vector<Mote> motes;
    mutable std::vector<CordOp> ops;       // the last built static cable layers, replayed while unchanged
    mutable std::vector<std::vector<yup::Path>> clipGroups;  // built with them: each crossed cable's masks (screen px)
    mutable int emitClipGroup = -1;        // what emit() tags new ops with
    mutable CrossingScratch clip;
    mutable std::vector<CordGeometry::Interval> strokeExposed, strokeCovered;
    mutable std::vector<Strand> strands;   // built with them
    mutable std::vector<Trunk> trunks;     // scratch of the build
    mutable std::uint64_t opsSignature = 0;
    mutable yup::Path shadowPath;          // kept while the boxes and the view stay put
    mutable std::uint64_t shadowSignature = 0;
    mutable int shadowCount = 0;
    mutable ecology::SiteTable siteTable;
    mutable ecology::CritterState critterState;
    mutable critterfx::Scratch critterScratch;  // the shared food and particle painters' paths
    mutable float lastZoom = 1.0f;  // of the last paintCords (the animal's snapshot eligibility)
    mutable bool lastHC = false;
    mutable std::unordered_map<std::uint64_t, float> clearances;  // per cable and seat, kept with the geometry
    mutable std::uint64_t clearanceSignature = 0;
    mutable std::int64_t nativeFaces = 0, stampedParts = 0, shadowShapes = 0, cordBuilds = 0;
    mutable std::size_t segments = 0, crossings = 0;
    mutable double rebuildMs = 0.0;
};

} // namespace tubarig
